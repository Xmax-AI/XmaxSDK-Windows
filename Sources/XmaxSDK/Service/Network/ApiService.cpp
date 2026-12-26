//
//  ApiService.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Service/Network/ApiService.hpp"
#include "Foundation/Runtime/RuntimeInfo.hpp"
#include "Service/Network/ApiLogger.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <locale>
#include <sstream>

namespace xmax::detail {

// HTTP dates use English names and GMT regardless of the user's locale or time zone.
static std::optional<int64_t> response_time(const HttpResponse& response) {
    for (const auto& [name, value] : response.headers) {
        if (name.size() != 4 || !std::equal(name.begin(), name.end(), "date",
            [](unsigned char c, char expected) { return std::tolower(c) == expected; }))
            continue;
        if (value.size() != 29 || value.compare(25, 4, " GMT") != 0)
            return std::nullopt;
        std::tm utc{};
        std::istringstream text(value);
        text.imbue(std::locale::classic());
        if (!(text >> std::get_time(&utc, "%a, %d %b %Y %H:%M:%S GMT")) || utc.tm_year < 70)
            return std::nullopt;
        const int day = utc.tm_mday;
#ifdef _WIN32
        const auto seconds = _mkgmtime64(&utc);
#else
        const auto seconds = timegm(&utc);
#endif
        if (seconds < 0 || utc.tm_mday != day)
            return std::nullopt;
        return seconds;
    }
    return std::nullopt;
}

/**
 * Validates HTTP and service envelopes and returns the verified data payload.
 *
 * @param[in] text The UTF-8 JSON response envelope containing success and data fields.
 * @param[in] status The HTTP response status; only [200, 299] is accepted.
 */
static json decode(
    const std::string& text,
    long status
) {
    json response;
    try {
        response = json::parse(text);
    } catch (...) {
        throw Error(
            XMAX_API_ERROR,
            "Xmax API returned invalid JSON",
            0,
            int32_t(status)
        );
    }

    int32_t api_code = 0;
    if (response.is_object() && response.contains("code") && response["code"].is_number_integer()) {
        const auto value = response["code"].get<int64_t>();
        if (value >= INT32_MIN && value <= INT32_MAX)
            api_code = int32_t(value);
    }
    if (status < 200 || status >= 300 || !response.is_object() || !response.contains("success") ||
        !response["success"].is_boolean() || !response["success"].get<bool>()) {
        std::string message = "Xmax API rejected the request";
        if (response.is_object() && response.contains("message") && response["message"].is_string())
            message = XmaxLogger::redact(response["message"].get<std::string>());
        throw Error(
            XMAX_API_ERROR,
            std::move(message),
            api_code,
            int32_t(status)
        );
    }

    if (!response.contains("data"))
        throw Error(
            XMAX_API_ERROR,
            "Xmax API response has no data field",
            api_code,
            int32_t(status)
        );

    return response["data"];
}

/**
 * Validates and retains API configuration, HTTP transport, and credential-redaction protection.
 *
 * @param[in] config The copied API credentials, model, and request timeout.
 * @param[in] http The shared HTTP byte transport retained by this service.
 */
ApiService::ApiService(
    Config config,
    std::shared_ptr<Http> http
)
    : config_(std::move(config)), http_(std::move(http)), log_key_(XmaxLogger::protect_secret(config_.key)) {
    (void)config_.base_url();
    require(
        config_.timeout_ms >= 100 && config_.timeout_ms <= 120000,
        XMAX_INVALID_ARGUMENT,
        "HTTP timeout must be between 100 and 120000 ms"
    );
    require(
        bool(http_),
        XMAX_INVALID_ARGUMENT,
        "HTTP transport is required"
    );
}

/**
 * Authenticates a relative API request, validates the response envelope, and returns its data payload.
 *
 * @param[in] method The HTTP request method.
 * @param[in] path The resource path relative to the current model's API root.
 * @param[in] body An optional JSON request body; a null pointer omits it.
 * @param[in] cancelled A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] realtime Whether to use the realtime-session API endpoint.
 * @param[out] http_status Optional destination for the HTTP status received from transport.
 * @param[in] on_send Optional notification at the transport send boundary.
 * @param[out] server_time Optional UTC seconds from this response's Date header, empty if unavailable.
 *
 * @return The data payload of a successfully validated service response.
 */
json ApiService::request(
    const std::string& method,
    const std::string& path,
    const json* body,
    const Cancel& cancelled,
    bool realtime,
    int32_t* http_status,
    std::function<void()> on_send,
    std::optional<int64_t>* server_time
) const {
    const auto& config = config_;
    require(
        !config.key.empty(),
        XMAX_INVALID_API_KEY,
        "An Xmax API Key is required"
    );
    require(
        config.key.find_first_of("\r\n") == std::string::npos,
        XMAX_INVALID_ARGUMENT,
        "Invalid API Key"
    );
    require(
        (method == "GET" || method == "POST" || method == "PUT" || method == "DELETE") && !path.empty() &&
            path[0] == '/' && path.find("://") == std::string::npos && path.find("//") != 0 &&
            path.find("..") == std::string::npos && path.find_first_of("\r\n\\#") == std::string::npos,
        XMAX_INVALID_ARGUMENT,
        "Only relative API paths and supported HTTP methods are accepted"
    );
    require(
        !cancelled(),
        XMAX_CANCELLED,
        "Operation cancelled"
    );

    const auto runtime = runtime_info();
    HttpRequest request;
    request.url = config.base_url(realtime) + path;
    request.method = method;
    request.on_send = std::move(on_send);
    request.timeout_ms = config.timeout_ms;
    request.headers = {
        {"Accept", "application/json"},
        {"Content-Type", "application/json"},
        {"X-Api-Key", config.key},
        {"X-Platform", "windows"},
        {"X-SDK-Version", runtime["sdk_version"].get<std::string>()},
        {"X-OS-Version", runtime["os_version"].get<std::string>()},
        {"X-Device-Model", runtime["device_model"].get<std::string>()}
    };

    if (body)
        request.body = body->dump();

    const auto started = Clock::now();
    const auto duration = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    };
    HttpResponse response;
    bool received = false;

    try {
        response = http_->request(
            request,
            cancelled
        );
        received = true;
        if (http_status) *http_status = int32_t(response.status);

        auto result = decode(
            response.body,
            response.status
        );
        ApiLogger::response(
            method,
            path,
            response,
            duration(),
            true
        );

        if (server_time)
            *server_time = response_time(response);
        return result;
    } catch (const std::exception& error) {
        if (received)
            ApiLogger::response(
                method,
                path,
                response,
                duration(),
                false
            );
        else
            ApiLogger::failure(
                method,
                path,
                error.what(),
                duration()
            );
        throw;
    }
}
} // namespace xmax::detail
