//
//  RealtimeSessionService.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Service/Realtime/RealtimeSessionService.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include "Foundation/Text/Utf8.hpp"
#include <cctype>

namespace xmax::detail {

/**
 * Reads a required nonempty string from the service connection response.
 *
 * @param[in] j The parsed service connection object.
 * @param[in] key The field name that must exist and contain a nonempty string.
 */
static std::string field(
    const json& j,
    const char* key
) {
    auto value = j.contains(key) && j[key].is_string()
                     ? trim_utf8_whitespace(j[key].get_ref<const std::string&>())
                     : std::string_view{};
    require(
        !value.empty(),
        XMAX_SESSION_ERROR,
        "Session response is missing RTC connection fields"
    );
    return std::string(value);
}

/**
 * Resolves the RTC application for the issued credentials. Agora requires an exact match.
 * VeRTC and TRTC can rotate applications between sessions.
 *
 * @param[in] extra The service's RTC connection fields.
 * @param[in] provider The resolved transport for this session.
 */
static std::string resolve_rtc_app_id(
    const json& extra,
    RtcProvider provider
) {
    const auto built_in = default_rtc_app_id(provider);
    if (provider != RtcProvider::agora && !built_in.empty() && !extra.contains("rtc_app_id"))
        return std::string(built_in);

    const auto supplied = field(
        extra,
        "rtc_app_id"
    );
    if (built_in.empty() || supplied == built_in)
        return supplied;

    require(
        provider != RtcProvider::agora,
        XMAX_SESSION_ERROR,
        "Session RTC app does not match the SDK configuration"
    );
    XmaxLogger::write(
        LogCategory::RTC,
        XMAX_LOG_WARNING,
        [provider](auto language) {
            return XmaxLogger::localized(
                language,
                "RTC AppID 与内置值不一致，本次会话使用服务端返回值",
                "RTC app ID differs from the default. Using the session's app ID"
            ) + " (" + provider_identifier(provider) + ")";
        }
    );
    return supplied;
}

/**
 * Validates the server-session response and extracts session and RTC connection information.
 *
 * @param[in] payload The session response's data object, containing required session and RTC fields.
 * @param[in] provider The RTC provider selected for the session.
 * @param[in] explicitly_requested Whether the client explicitly requested this provider.
 *
 * @return A session record with its server identifier and validated RTC information.
 */
RealtimeSession parse_connection(
    const json& payload,
    RtcProvider provider,
    bool explicitly_requested
) {
    RealtimeSession c;
    c.id = field(
        payload,
        "sessionUid"
    );
    if (payload.contains("modelUid") && payload["modelUid"].is_string())
        c.model_id = trim_utf8_whitespace(payload["modelUid"].get_ref<const std::string&>());
    require(
        payload.contains("modelExtra"),
        XMAX_SESSION_ERROR,
        "Session response has no modelExtra"
    );

    json extra = payload["modelExtra"];

    if (extra.is_string()) {
        try {
            extra = json::parse(extra.get<std::string>());
        } catch (const json::exception&) {
            throw Error(
                XMAX_SESSION_ERROR,
                "Invalid RTC connection JSON"
            );
        }
    }

    require(
        extra.is_object(),
        XMAX_SESSION_ERROR,
        "Invalid RTC connection payload"
    );
    const auto optional = [](const json& object, const char* key) {
        const auto value = object.find(key);
        return value != object.end() && value->is_string()
                   ? std::string(trim_utf8_whitespace(value->get_ref<const std::string&>()))
                   : std::string{};
    };
    auto returned = optional(extra, "provider");
    if (explicitly_requested && !returned.empty()) {
        std::transform(returned.begin(), returned.end(), returned.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        require(returned == provider_identifier(provider), XMAX_SESSION_ERROR, "Session RTC provider mismatch");
    }
    const auto status = optional(payload, "status");
    require(status.empty() || status == "ACTIVE", XMAX_SESSION_ERROR, "Session is no longer active");
    c.room.app_id = resolve_rtc_app_id(
        extra,
        provider
    );
    c.room.room = field(extra, "room_id");
    c.room.bot = optional(extra, provider == RtcProvider::vertc ? "bot_name" : "rtc_bot_id");
    if (provider == RtcProvider::vertc) {
        c.room.user = optional(extra, "user_id");
        if (c.room.user.empty())
            c.room.user = field(payload, "userUid");
        c.room.credentials = VeRtcCredentials{field(extra, "room_token")};
    } else {
        c.room.user = field(extra, "rtc_user_id");
        if (provider == RtcProvider::trtc) {
            c.room.credentials = TrtcCredentials{field(extra, "user_sig"),
                                                  field(extra, "private_map_key_with_string_room_id")};
        } else {
            c.room.credentials = AgoraCredentials{field(extra, "room_token")};
        }
    }
    return c;
}

/**
 * Allocates a server session and validates RTC information, retaining the identifier needed for
 * rollback.
 *
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 *
 * @return A borrowed reference to the session with validated connection information.
 */
const RealtimeSession& RealtimeSessionService::create(
    const Cancel& cancel
) {
    require(
        session_.id.empty(),
        XMAX_INVALID_STATE,
        "A server session is already allocated"
    );

    const auto& config = api_->config();
    json body{{"model", config.server_model()}};
    if (config.requested_provider)
        body["provider"] = provider_identifier(*config.requested_provider);
    const auto payload = api_->request(
        "POST",
        "/session",
        &body,
        cancel,
        true
    );

    // Retain the allocated session identifier so later validation failures can release server resources.
    if (payload.contains("sessionUid") && payload["sessionUid"].is_string())
        session_.id = trim_utf8_whitespace(payload["sessionUid"].get_ref<const std::string&>());

    session_ = parse_connection(
        payload,
        config.provider(),
        config.requested_provider.has_value()
    );
    refresh_ = std::make_shared<RealtimeSessionHeartbeat::Refresh>();
    update_ = {};
    return session_;
}

/**
 * Refreshes the active server session with cooperative cancellation.
 *
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 */
void RealtimeSessionService::heartbeat(
    const Cancel& cancel,
    std::optional<int64_t> first_grace_seconds
) {
    require(
        !session_.id.empty(),
        XMAX_INVALID_STATE,
        "No server session is allocated"
    );
    const auto payload = RealtimeSessionHeartbeat::request(
        *api_,
        session_.id,
        cancel,
        first_grace_seconds,
        heartbeat_observer()
    );
    if (update_ && !cancel())
        update_(payload, false);
}

RealtimeSessionService::~RealtimeSessionService() {
    stop_heartbeat();
}

void RealtimeSessionService::start_heartbeat(
    int64_t first_grace_seconds,
    std::chrono::milliseconds interval,
    std::function<void(Error)> failure
) {
    require(
        !session_.id.empty() && first_grace_seconds >= 0 && interval.count() > 0,
        XMAX_INVALID_STATE,
        "Invalid session heartbeat configuration"
    );
    if (heartbeat_)
        return;
    heartbeat_ = std::make_unique<RealtimeSessionHeartbeat>(
        api_,
        session_.id,
        first_grace_seconds,
        interval,
        std::move(failure),
        heartbeat_observer(), refresh_, update_
    );
}

std::function<void()> RealtimeSessionService::bind_credentials(std::function<void(const RtcRoomJoinConfiguration&)> apply) {
    update_ = [apply = std::move(apply), current = session_.room](const json& payload, bool forced) mutable {
        auto extra = payload.value("modelExtra", json(nullptr));
        if (extra.is_string())
            extra = json::parse(extra.get_ref<const std::string&>(), nullptr, false);
        if (extra.is_null() && !forced)
            return;
        if (extra.is_null())
            extra = json::object();
        require(extra.is_object(), XMAX_SESSION_ERROR, "Invalid heartbeat RTC credentials");
        const bool ve = current.provider() == RtcProvider::vertc;
        const auto unchanged = [&](const char* key, const std::string& expected) {
            if (extra.contains(key))
                require(field(extra, key) == expected, XMAX_SESSION_ERROR, "Heartbeat RTC binding changed");
        };
        unchanged("rtc_app_id", current.app_id);
        unchanged("room_id", current.room);
        unchanged(ve ? "user_id" : "rtc_user_id", current.user);
        unchanged(ve ? "bot_name" : "rtc_bot_id", current.bot);
        if (current.provider() == RtcProvider::trtc)
            return;
        const auto token = extra.contains("room_token") ? field(extra, "room_token") : current.room_token();
        if (!forced && token == current.room_token())
            return;
        if (ve)
            current.credentials = VeRtcCredentials{token};
        else
            current.credentials = AgoraCredentials{token};
        apply(current);
    };
    return [weak = std::weak_ptr<RealtimeSessionHeartbeat::Refresh>(refresh_)] {
        if (auto refresh = weak.lock())
            refresh->request();
    };
}

void RealtimeSessionService::heartbeat_listener(HeartbeatListener listener) {
    std::atomic_store(&heartbeat_listener_,
                      listener ? std::make_shared<HeartbeatListener>(std::move(listener)) : nullptr);
}

std::function<void()> RealtimeSessionService::heartbeat_observer() const {
    return [this, id = session_.id] {
        if (auto listener = std::atomic_load(&heartbeat_listener_)) {
            // An observer exception must never cancel or fail the HTTP request.
            try { (*listener)(id); } catch (...) {}
        }
    };
}

void RealtimeSessionService::stop_heartbeat() {
    heartbeat_.reset();
}

/**
 * Closes the active server session and clears its local record.
 */
void RealtimeSessionService::close() {
    auto previous = std::exchange(session_, {});
    if (heartbeat_)
        heartbeat_->cancel();
    // Submit server closure before draining an active HTTP phase or local RTC cleanup.
    try {
        if (!previous.id.empty())
            api_->request(
                "DELETE",
                "/session/" + previous.id,
                nullptr,
                [] { return false; },
                true
            );
    } catch (...) {
        stop_heartbeat();
        throw;
    }
    stop_heartbeat();
}
} // namespace xmax::detail
