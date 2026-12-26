//
//  StorageService.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Service/Storage/StorageService.hpp"
#include "Foundation/Crypto/Sha1.hpp"
#include "Foundation/Media/UploadImage.hpp"
#include "Foundation/Runtime/RuntimeInfo.hpp"
#include "Foundation/Text/Utf8.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
namespace xmax::detail {
namespace {

constexpr size_t media_header_size = 4096;

// Read a bounded EBML variable-length integer. Element IDs retain the leading marker.
bool read_ebml(std::string_view& bytes, uint64_t& value, bool id) {
    if (bytes.empty()) return false;
    const auto first = static_cast<unsigned char>(bytes.front());
    unsigned marker = 0x80, length = 1;
    while (marker && !(first & marker)) { marker >>= 1; ++length; }
    if (!marker || length > bytes.size() || (id && length > 4)) return false;
    value = id ? first : first & (marker - 1);
    for (unsigned i = 1; i < length; ++i)
        value = (value << 8) | static_cast<unsigned char>(bytes[i]);
    bytes.remove_prefix(length);
    return true;
}

std::string ebml_video_type(std::string_view bytes) {
    uint64_t size, id;
    if (!read_ebml(bytes, size, false)) return {};
    bytes = bytes.substr(0, size);
    while (read_ebml(bytes, id, true) && read_ebml(bytes, size, false) && size <= bytes.size()) {
        if (id == 0x4282) {
            const auto type = bytes.substr(0, size);
            if (type == "webm") return "video/webm";
            if (type == "matroska") return "video/x-matroska";
            return {};
        }
        bytes.remove_prefix(size);
    }
    return {};
}

std::string iso_video_type(std::string_view bytes) {
    while (bytes.size() >= 8) {
        size_t size = 0;
        for (size_t i = 0; i < 4; ++i) size = (size << 8) | static_cast<unsigned char>(bytes[i]);
        if (size < 8) break;
        const auto box = bytes.substr(4, 4);
        if (box == "moov" && size >= 16 && bytes.size() >= 16) return "video/quicktime";
        if (box == "wide" && size == 8 && bytes.size() >= 16 && bytes.substr(12, 4) == "mdat")
            return "video/quicktime";
        if (box == "ftyp") {
            if (size < 16 || size % 4 || bytes.size() < 16) return {};
            std::string type;
            for (size_t i = 8; i + 4 <= std::min(size, bytes.size()); i += 4) {
                if (i == 12) continue; // Minor version.
                const auto brand = bytes.substr(i, 4);
                if (brand == "avif" || brand == "avis" || brand == "heic" || brand == "heix" ||
                    brand == "hevc" || brand == "hevx" || brand == "mif1" || brand == "msf1") return {};
                if (i == 8 && (brand == "M4A " || brand == "M4B " || brand == "M4P ")) return {};
                if (!type.empty()) continue;
                if (brand == "qt  ") type = "video/quicktime";
                else if (brand == "M4V " || brand == "M4VH" || brand == "M4VP") type = "video/x-m4v";
                else if (brand.substr(0, 3) == "3g2") type = "video/3gpp2";
                else if (brand.substr(0, 2) == "3g" && std::string_view("prseg").find(brand[2]) != std::string_view::npos)
                    type = "video/3gpp";
                else if (brand == "isom" || (brand.substr(0, 3) == "iso" && brand[3] >= '2' && brand[3] <= '9') ||
                         brand == "mp41" || brand == "mp42" || brand == "avc1" || brand == "hvc1" || brand == "hev1" ||
                         brand == "dash" || brand == "msnv" || brand == "MSNV" || brand == "cmfc" || brand == "cmfs")
                    type = "video/mp4";
            }
            return type;
        }
        if ((box != "free" && box != "skip") || size > bytes.size()) break;
        bytes.remove_prefix(size);
    }
    return {};
}

std::string video_content_type(std::string_view header) {
    const auto transport = [&](size_t stride, size_t offset) {
        for (size_t i = 0; i < 3; ++i, offset += stride)
            if (offset + 3 >= header.size() || header[offset] != 'G' || !(header[offset + 3] & 0x30)) return false;
        return true;
    };
    if (header.size() >= 12 && header.substr(0, 4) == "RIFF" && header.substr(8, 4) == "AVI ")
        return "video/x-msvideo";
    if (transport(188, 0) || transport(192, 4) || transport(204, 0)) return "video/mp2t";
    auto type = header.substr(0, 4) == "\x1a\x45\xdf\xa3" ? ebml_video_type(header.substr(4)) : iso_video_type(header);
    require(!type.empty(), XMAX_MEDIA_ERROR, "Unrecognized video container");
    return type;
}

// Inspect the same bounded prefix for streamed files and memory uploads. No decoder is
// required for pass-through uploads, including formats with optional system codecs.
std::string image_content_type(std::string_view header) {
    using namespace std::string_view_literals;
    const auto starts = [&](std::string_view magic) { return header.substr(0, magic.size()) == magic; };
    if (starts("\xff\xd8\xff"sv)) return "image/jpeg";
    if (starts("\x89PNG\r\n\x1a\n"sv)) return "image/png";
    if (starts("GIF87a") || starts("GIF89a")) return "image/gif";
    if (starts("BM") && header.size() >= 26) return "image/bmp";
    if (starts("II*\0"sv) || starts("MM\0*"sv)) return "image/tiff";
    if (header.size() >= 16 && starts("RIFF") && header.substr(8, 4) == "WEBP") return "image/webp";

    // ISO BMFF stores the major brand first, followed by a minor version and compatible brands.
    if (header.size() >= 16 && header.substr(4, 4) == "ftyp") {
        size_t box_size = 0;
        for (unsigned i = 0; i < 4; ++i)
            box_size = (box_size << 8) | static_cast<unsigned char>(header[i]);
        bool heif = false, heic = false;
        for (size_t i = 8; i + 4 <= std::min(box_size, header.size()); i += 4) {
            if (i == 12) continue;
            const auto brand = header.substr(i, 4);
            if (brand == "avif" || brand == "avis") return "image/avif";
            if (brand == "heic" || brand == "heix" || brand == "hevc" || brand == "hevx") heic = true;
            if (brand == "mif1" || brand == "msf1") heif = true;
        }
        if (heic) return "image/heic";
        if (heif) return "image/heif";
    }

    if (starts("\xef\xbb\xbf"sv)) header.remove_prefix(3);
    while (!header.empty()) {
        const auto offset = header.find_first_not_of(" \t\r\n");
        if (offset == std::string_view::npos) break;
        header.remove_prefix(offset);
        if (starts("<svg") && header.size() > 4 && " \t\r\n/>"sv.find(header[4]) != std::string_view::npos)
            return "image/svg+xml";
        const auto end = starts("<?xml") ? "?>"sv : starts("<!--") ? "-->"sv :
                         starts("<!DOCTYPE svg") ? ">"sv : ""sv;
        if (end.empty()) break;
        const auto pos = header.find(end);
        if (pos == std::string_view::npos) break;
        header.remove_prefix(pos + end.size());
    }
    throw Error(XMAX_MEDIA_ERROR, "Unrecognized image format");
}

std::string storage_uuid() {
    auto hex = random_id();
    // Set the UUIDv4 version and variant bits on the 16 random bytes.
    hex[12] = '4';
    constexpr std::string_view digits = "0123456789abcdef";
    hex[16] = "89ab"[digits.find(hex[16]) & 3];
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" +
           hex.substr(16, 4) + "-" + hex.substr(20);
}

/**
 * Executes storage byte requests and redacts transport errors while credential protection is active.
 *
 * @param[in] transport The shared HTTP byte transport.
 * @param[in] request The HTTP request with response limits; callbacks remain valid until return.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 *
 * @return The completed byte response; transport failures are redacted and rethrown.
 */
HttpResponse storage_request(
    Http& transport,
    const HttpRequest& request,
    const Cancel& cancel
) {
    const auto started = Clock::now();
    try {
        auto response = transport.request(
            request,
            cancel
        );

        XmaxLogger::write(
            LogCategory::Storage,
            response.status >= 200 && response.status < 300 ? XMAX_LOG_DEBUG : XMAX_LOG_ERROR,
            [&](auto language) {
                return XmaxLogger::localized(
                    language,
                    "存储请求 (Storage Request)",
                    "Storage Request"
                ) +
                       "\n├─ " + request.method + ", HTTP " + std::to_string(response.status) + "\n└─ " +
                       XmaxLogger::localized(
                           language,
                           "耗时：",
                           "Duration: "
                       ) +
                       std::to_string(
                           std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started)
                               .count()
                       ) +
                       " ms";
            }
        );
        return response;
    } catch (const Error& error) {
        // Retain credential guards while redacting exceptions so upload secrets remain registered.
        const auto safe = XmaxLogger::redact(error.what());

        XmaxLogger::write(
            LogCategory::Storage,
            XMAX_LOG_ERROR,
            [&](auto language) {
                return XmaxLogger::localized(
                    language,
                    "存储请求失败 (Storage Request Failed)",
                    "Storage Request Failed"
                ) +
                       "\n└─ " + safe;
            }
        );

        throw Error(
            error.code,
            safe
        );
    }
}

/** The maximum size of a legacy download. */
constexpr uint64_t transfer_limit = 256 * 1024 * 1024;

/**
 * Lowercases ASCII metadata for case-insensitive MIME and host matching.
 *
 * @param[in] value The ASCII metadata to lowercase.
 */
std::string lower(
    std::string value
) {
    for (auto& c : value)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

/**
 * Percent-encodes signature or object-key bytes, optionally preserving path slashes.
 *
 * @param[in] value The raw text bytes used for signing or object identification.
 * @param[in] slash Whether to preserve path-separator slashes without percent encoding.
 */
std::string encoded(
    const std::string& value,
    bool slash = false
) {
    const char* hex = "0123456789ABCDEF";
    std::string result;

    for (const unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~' || (slash && c == '/'))
            result += char(c);
        else {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }

    return result;
}

/**
 * Validates web hosts and rejects user information and unsafe URL characters.
 *
 * @param[in] url The absolute URL without user information.
 * @param[in] allow_http Whether to allow plain HTTP for unauthenticated downloads.
 */
std::string authority(
    const std::string& url,
    bool allow_http = false
) {
    const auto scheme = lower(url.substr(0, 8));
    const size_t prefix = scheme == "https://" ? 8 : allow_http && scheme.rfind("http://", 0) == 0 ? 7 : 0;
    require(
        prefix != 0 &&
            url.find_first_of("\r\n\\#") == std::string::npos,
        XMAX_INVALID_ARGUMENT,
        allow_http ? "A valid HTTP or HTTPS URL is required" : "A valid HTTPS URL is required"
    );

    const auto end = url.find_first_of(
        "/?",
        prefix
    );
    const auto host = url.substr(
        prefix,
        end == std::string::npos ? end : end - prefix
    );
    require(
        !host.empty() && host.find('@') == std::string::npos,
        XMAX_INVALID_ARGUMENT,
        "Invalid HTTPS authority"
    );

    return lower(host);
}

/**
 * Reads a required storage credential field and rejects HTTP-header injection characters.
 *
 * @param[in] value The JSON object containing temporary storage credentials.
 * @param[in] field The required credential field name.
 */
std::string required(
    const json& value,
    const char* field
) {
    require(
        value.contains(field) && value[field].is_string() &&
            !value[field].get_ref<const std::string&>().empty(),
        XMAX_API_ERROR,
        "Storage credential response is incomplete"
    );

    const auto text = value[field].get<std::string>();
    require(
        text.find_first_of("\r\n") == std::string::npos,
        XMAX_API_ERROR,
        "Invalid storage credential value"
    );

    return text;
}

} // namespace

/**
 * Infers a supported image or video MIME type from the filename extension.
 *
 * @param[in] name The source filename used for MIME type inference.
 *
 * @return A supported MIME type; unsupported extensions throw an SDK error.
 */
std::string StorageService::content_type(
    const std::string& name
) {
    static const std::map<std::string, std::string> types{
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"jpe", "image/jpeg"},
        {"png", "image/png"},
        {"gif", "image/gif"},
        {"webp", "image/webp"},
        {"heic", "image/heic"},
        {"heif", "image/heif"},
        {"bmp", "image/bmp"},
        {"svg", "image/svg+xml"},
        {"tif", "image/tiff"},
        {"tiff", "image/tiff"},
        {"avif", "image/avif"},
        {"mp4", "video/mp4"},
        {"mov", "video/quicktime"},
        {"m4v", "video/x-m4v"},
        {"webm", "video/webm"},
        {"avi", "video/x-msvideo"},
        {"mkv", "video/x-matroska"},
        {"3gp", "video/3gpp"},
        {"3g2", "video/3gpp2"},
        {"ts", "video/mp2t"}
    };
    const auto dot = name.find_last_of('.');
    const auto found = types.find(dot == std::string::npos ? "" : lower(name.substr(dot + 1)));
    require(
        found != types.end(),
        XMAX_INVALID_ARGUMENT,
        "Cannot infer the media content type"
    );

    return found->second;
}

/**
 * Uploads encoded bytes with temporary storage credentials and an optional image safety check.
 *
 * @param[in] data The encoded bytes to process; they must remain valid until this synchronous call returns.
 * @param[in] name The source filename used for MIME type inference.
 * @param[in] type An optional MIME type; empty infers the type from the filename.
 * @param[in] safety Whether to perform a safety check when uploading an image.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] progress The byte-progress callback, receiving completed bytes followed by total bytes.
 *
 * @return An owned upload result containing the URL, object key, and optional ETag.
 */
StoredFile StorageService::upload(
    std::string data,
    std::string name,
    std::string type,
    bool safety,
    const Cancel& cancel,
    const TransferProgress& progress
) {
    require(!name.empty(), XMAX_INVALID_ARGUMENT, "Media filename must be nonempty");
    if (type.empty())
        type = content_type(name);
    HttpRequest request;
    request.body = std::move(data);
    return upload_source(std::move(request), std::move(type), safety, cancel, progress);
}

StoredFile StorageService::upload_video(
    const char* path, const uint8_t* data, size_t length, const Cancel& cancel, const TransferProgress& progress
) {
    require(!cancel(), XMAX_CANCELLED, "Upload cancelled");
    if (path) return upload_stream(path, {}, false, cancel, progress, true);
    const auto* bytes = reinterpret_cast<const char*>(data);
    const auto type = video_content_type({bytes, std::min(length, media_header_size)});
    HttpRequest request;
    request.body.assign(bytes, length);
    return upload_source(std::move(request), type, false, cancel, progress);
}

StoredFile StorageService::upload_image(
    const char* path, const uint8_t* data, size_t length, bool safety, bool compression,
    const Cancel& cancel, const TransferProgress& progress
) {
    require(!cancel(), XMAX_CANCELLED, "Upload cancelled");
    if (!compression && path)
        return upload_stream(path, {}, safety, cancel, progress);

    HttpRequest request;
    std::string type;
    if (compression) {
        request.body = encode_upload_jpeg(path, data, length, cancel);
        type = "image/jpeg";
    } else {
        const auto* bytes = reinterpret_cast<const char*>(data);
        type = image_content_type({bytes, std::min(length, media_header_size)});
        request.body.assign(bytes, length);
    }
    return upload_source(std::move(request), std::move(type), safety, cancel, progress);
}

StoredFile StorageService::upload_source(
    HttpRequest request,
    std::string type,
    bool safety,
    const Cancel& cancel,
    const TransferProgress& progress
) {
    require(
        !cancel(),
        XMAX_CANCELLED,
        "Upload cancelled"
    );

    type = lower(std::string(trim_utf8_whitespace(type)));

    const bool image = type.rfind(
        "image/",
        0
    ) == 0,
               video = type.rfind(
                   "video/",
                   0
               ) == 0;
    require(
        (image || video) && type.find_first_of("\r\n") == std::string::npos,
        XMAX_INVALID_ARGUMENT,
        "Expected an image or video content type"
    );
    require(
        !safety || image,
        XMAX_INVALID_ARGUMENT,
        "Image safety checks require an image"
    );
    const auto size = request.upload ? request.upload->size : request.body.size();
    require(
        size != 0,
        XMAX_INVALID_ARGUMENT,
        "Media content must be nonempty"
    );

    // Keep the time paired with this upload's credentials, including during concurrent uploads.
    std::optional<int64_t> server_time;
    const auto sts = api_->request("GET", "/cos/sts", nullptr, cancel, false, nullptr, {}, &server_time);
    const auto bucket = required(
        sts,
        "bucket"
    ),
               region = required(
                   sts,
                   "region"
               );
    require(
        bucket.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos &&
            region.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos,
        XMAX_API_ERROR,
        "Invalid COS bucket or region"
    );
    require(
        sts.contains("credentials") && sts["credentials"].is_object(),
        XMAX_API_ERROR,
        "Missing storage credentials"
    );

    const auto& credentials = sts["credentials"];
    const auto key = required(
        credentials,
        "accessKeyId"
    ),
               secret = required(
                   credentials,
                   "secretAccessKey"
               ),
               token = required(
                   credentials,
                   "sessionToken"
               );
    const auto log_key = XmaxLogger::protect_secret(key);
    const auto log_secret = XmaxLogger::protect_secret(secret);
    const auto log_token = XmaxLogger::protect_secret(token);
    XmaxLogger::write(
        LogCategory::Storage,
        XMAX_LOG_INFO,
        [&](auto language) {
            return XmaxLogger::localized(
                language,
                "开始上传 (Upload Started)",
                "Upload Started"
            ) +
                   "\n└─ bytes=" + std::to_string(size);
        }
    );
    require(
        sts.contains("prefix") && sts["prefix"].is_string(),
        XMAX_API_ERROR,
        "Missing storage prefix"
    );

    auto prefix = sts["prefix"].get<std::string>();
    require(
        prefix.find("..") == std::string::npos && prefix.find_first_of("\r\n\\?#") == std::string::npos &&
            (prefix.empty() || prefix.front() != '/'),
        XMAX_API_ERROR,
        "Invalid storage prefix"
    );

    if (!prefix.empty() && prefix.back() != '/')
        prefix += '/';

    auto endpoint = sts.value(
        "endpoint",
        std::string{}
    );

    if (endpoint.empty())
        endpoint = "https://" + bucket + ".cos." + region + ".myqcloud.com";

    if (endpoint.find("://") == std::string::npos)
        endpoint = "https://" + endpoint;

    auto host = authority(endpoint);
    require(
        endpoint.find_first_of(
            "/?",
            8
        ) == std::string::npos ||
            endpoint.substr(endpoint.find_first_of(
                "/?",
                8
            )) == "/",
        XMAX_API_ERROR,
        "COS endpoint must not include a path or query"
    );

    if (host.rfind(
        bucket + ".",
        0
    ) != 0)
        host = bucket + "." + host;

    const auto now = std::chrono::system_clock::now().time_since_epoch();
    // Preserve the legacy local clock fallback if an intermediary omits the Date header.
    const auto seconds = server_time.value_or(std::chrono::duration_cast<std::chrono::seconds>(now).count());
    const auto object = prefix +
                        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) +
                        "_" + storage_uuid();
    const auto path = "/" + encoded(
        object,
        true
    );
    const auto time = std::to_string(seconds - 60) + ";" + std::to_string(seconds + 900);
    const auto canonical = "put\n" + path + "\n\nhost=" + encoded(host) + "\n";
    const auto sign =
        hmac_sha1_hex(
            hmac_sha1_hex(
                secret,
                time
            ),
            "sha1\n" + time + "\n" + sha1_hex(canonical) + "\n"
        );
    request.method = "PUT";
    request.url = "https://" + host + path;
    request.timeout_ms = 60000;
    request.progress = progress;
    request.headers = {
        {"Content-Type", type},
        {"x-cos-security-token", token},
        {"Authorization",
         "q-sign-algorithm=sha1&q-ak=" + encoded(key) + "&q-sign-time=" + time + "&q-key-time=" + time +
             "&q-header-list=host&q-url-param-list=&q-signature=" + sign}
    };

    const auto response = storage_request(
        *api_->transport(),
        request,
        cancel
    );
    require(
        !cancel(),
        XMAX_CANCELLED,
        "Upload cancelled"
    );
    if (response.status < 200 || response.status >= 300)
        throw Error(
            XMAX_UPLOAD_ERROR,
            "COS upload was rejected",
            0,
            int32_t(response.status)
        );

    StoredFile result{request.url, object, {}};

    for (const auto& header : response.headers)
        if (lower(header.first) == "etag")
            result.etag = header.second;

    if (safety) {
        const json body{{"url", result.url}};
        const auto checked = api_->request(
            "POST",
            "/cos/image/check",
            &body,
            cancel
        );
        require(
            checked.contains("safe") && checked["safe"].is_boolean(),
            XMAX_API_ERROR,
            "Invalid image safety result"
        );
        require(
            checked["safe"].get<bool>(),
            XMAX_UNSAFE_IMAGE,
            "The image did not pass the safety check"
        );
        result.url = required(
            checked,
            "url"
        );
        authority(result.url, true);
    }

    if (progress)
        progress(size, size);
    XmaxLogger::write(
        LogCategory::Storage,
        XMAX_LOG_INFO,
        [&](auto language) {
            return XmaxLogger::localized(
                language,
                "上传完成 (Upload Completed)",
                "Upload Completed"
            ) +
                   "\n└─ bytes=" + std::to_string(size);
        }
    );

    return result;
}

/**
 * Reads a local encoded image or video and uploads it using the supplied metadata.
 *
 * @param[in] path The UTF-8 path to an encoded local image or video file.
 * @param[in] name The source filename used for MIME type inference.
 * @param[in] type An optional MIME type; empty infers the type from the filename.
 * @param[in] safety Whether to perform a safety check when uploading an image.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] progress The byte-progress callback, receiving completed bytes followed by total bytes.
 *
 * @return An owned upload result containing the URL, object key, and optional ETag.
 */
StoredFile StorageService::upload_file(
    const std::string& path,
    std::string name,
    std::string type,
    bool safety,
    const Cancel& cancel,
    const TransferProgress& progress
) {
    const auto file = std::filesystem::u8path(path);

    if (name.empty())
        name = file.filename().u8string();

    if (type.empty())
        type = content_type(name);

    return upload_stream(path, std::move(type), safety, cancel, progress);
}

StoredFile StorageService::upload_stream(
    const std::string& path, std::string type, bool safety, const Cancel& cancel, const TransferProgress& progress,
    bool video
) {
    const auto file = std::filesystem::u8path(path);
    std::error_code error;
    const auto size = std::filesystem::file_size(
        file,
        error
    );
    require(!error && size > 0, XMAX_IO_ERROR, "Cannot read a nonempty media file");

    std::ifstream stream(file, std::ios::binary);
    require(bool(stream), XMAX_IO_ERROR, "Cannot open media file");
    if (type.empty()) {
        std::array<char, media_header_size> header;
        const auto count = static_cast<std::streamsize>(std::min<uintmax_t>(size, header.size()));
        stream.read(header.data(), count);
        require(stream.gcount() == count, XMAX_IO_ERROR, "Cannot read media header");
        const std::string_view prefix(header.data(), static_cast<size_t>(count));
        type = video ? video_content_type(prefix) : image_content_type(prefix);
        stream.seekg(0);
        require(bool(stream), XMAX_IO_ERROR, "Cannot rewind upload file");
    }
    HttpRequest request;
    request.upload = HttpRequest::Upload{size, [&stream, &cancel](char* buffer, size_t count) {
        require(!cancel(), XMAX_CANCELLED, "Upload cancelled");
        stream.read(buffer, static_cast<std::streamsize>(count));
        require(stream.gcount() == static_cast<std::streamsize>(count), XMAX_IO_ERROR,
                "Media file changed while reading");
    }};
    return upload_source(std::move(request), std::move(type), safety, cancel, progress);
}

/**
 * Downloads HTTPS content to a temporary file and publishes it to the destination on success.
 *
 * @param[in] url An absolute HTTPS URL allowed by the transport's URL policy.
 * @param[in] path The UTF-8 destination path; must not name a directory.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] progress The byte-progress callback, receiving completed bytes followed by total bytes.
 * @param[in] replace_existing Whether a successful download can replace an existing file.
 *
 * @return The size of the completed destination file, in bytes.
 */
uint64_t StorageService::download(
    const std::string& url,
    const std::string& path,
    const Cancel& cancel,
    const TransferProgress& progress,
    bool replace_existing
) {
    authority(url, replace_existing);
    require(
        !path.empty(),
        XMAX_INVALID_ARGUMENT,
        "A download destination is required"
    );

    const auto destination = std::filesystem::u8path(path);
    require(
        replace_existing ? !std::filesystem::is_directory(destination) : !std::filesystem::exists(destination),
        XMAX_IO_ERROR,
        replace_existing ? "Download destination is a directory" : "Download destination already exists"
    );

    const auto temporary = std::filesystem::u8path(path + ".part-" + random_id());
    uint64_t bytes = 0;

    try {
        std::ofstream stream(
            temporary,
            std::ios::binary | std::ios::trunc
        );
        require(
            bool(stream),
            XMAX_IO_ERROR,
            "Cannot create download temporary file"
        );

        HttpRequest request;
        request.method = "GET";
        request.url = url;
        request.follow_download_redirects = true;
        request.timeout_ms = 120000;
        request.response_limit = replace_existing ? std::numeric_limits<uint64_t>::max() : transfer_limit;
        request.progress = progress;
        request.receive = [&](const char* data, size_t count) {
            require(
                count <= request.response_limit - bytes,
                XMAX_IO_ERROR,
                "Download exceeds the byte limit"
            );
            stream.write(
                data,
                std::streamsize(count)
            );
            require(
                bool(stream),
                XMAX_IO_ERROR,
                "Download file write failed"
            );
            bytes += count;
        };

        const auto response = storage_request(
            *api_->transport(),
            request,
            cancel
        );
        require(
            !cancel(),
            XMAX_CANCELLED,
            "Download cancelled"
        );
        if (response.status < 200 || response.status >= 300)
            throw Error(
                XMAX_DOWNLOAD_ERROR,
                "Download was rejected",
                0,
                int32_t(response.status)
            );
        stream.flush();
        require(
            bool(stream),
            XMAX_IO_ERROR,
            "Download file flush failed"
        );
        stream.close();
        require(
            bool(stream),
            XMAX_IO_ERROR,
            "Download file close failed"
        );
        require(
            !cancel(),
            XMAX_CANCELLED,
            "Download cancelled"
        );

#ifdef _WIN32
        const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace_existing ? MOVEFILE_REPLACE_EXISTING : 0);
        require(
            MoveFileExW(
                temporary.c_str(),
                destination.c_str(),
                flags
            ),
            XMAX_IO_ERROR,
            "Cannot publish download"
        );
#else
        if (replace_existing) {
            std::error_code error;
            std::filesystem::rename(
                temporary,
                destination,
                error
            );
            require(
                !error,
                XMAX_IO_ERROR,
                "Cannot publish download"
            );
        } else {
            require(
                ::link(
                    temporary.c_str(),
                    destination.c_str()
                ) == 0,
                XMAX_IO_ERROR,
                "Cannot publish download; destination may exist"
            );
            std::filesystem::remove(temporary);
        }
#endif
        progress(bytes, bytes);
        XmaxLogger::write(
            LogCategory::Storage,
            XMAX_LOG_INFO,
            [&](auto language) {
                return XmaxLogger::localized(
                    language,
                    "下载完成 (Download Completed)",
                    "Download Completed"
                ) +
                       "\n└─ bytes=" + std::to_string(bytes);
            }
        );

        return bytes;
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(
            temporary,
            ignored
        );
        throw;
    }
}
} // namespace xmax::detail
