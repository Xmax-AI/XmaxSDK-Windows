//
//  RtcVideoFrameSequence.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/RtcVideoFrameSequence.hpp"
#include "Foundation/Json.hpp"
#include <limits>

namespace xmax::detail {
namespace {

/**
 * Extracts the task identity used for startup confirmation.
 *
 * @param[in] value The signaling task ID with optional query parameters.
 */
std::string_view base_task_id(
    std::string_view value
) {
    return value.substr(0, value.find('?'));
}

/**
 * Reads a signed decimal frame number only when all bytes belong to the number.
 *
 * @param[in] text The value of the frameId query parameter.
 */
std::optional<int64_t> frame_number(
    std::string_view text
) {
    if (text.empty())
        return {};
    int64_t value = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end)
        return {};
    return value;
}

/**
 * Recovers the signaling task ID and optional frame number from a video marking.
 *
 * @param[in] payload The bounded UTF-8 text carried on this decoded frame.
 */
VideoFrameMetadata decode_marking(
    std::string_view payload
) {
    const auto base = base_task_id(payload);
    if (base.size() <= 5 || payload.find('#') != std::string_view::npos ||
        base.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_", 5) !=
            std::string_view::npos)
        return {};

    VideoFrameMetadata metadata;
    metadata.task_id = base;
    if (base.size() == payload.size())
        return metadata;
    auto query = payload.substr(base.size() + 1);
    bool found_frame = false;
    while (!query.empty()) {
        const auto separator = query.find('&');
        const auto field = query.substr(0, separator);
        if (field == "frameId" || field.substr(0, 8) == "frameId=") {
            if (!found_frame && field.size() > 8)
                metadata.frame_id = frame_number(field.substr(8));
            found_frame = true;
        } else if (!field.empty() && field != "ai_generated=true" && field != "provider=xmax") {
            metadata.task_id += metadata.task_id.size() == base.size() ? '?' : '&';
            metadata.task_id += field;
        }
        if (separator == std::string_view::npos)
            break;
        query.remove_prefix(separator + 1);
    }
    return metadata;
}

/**
 * Copies only this frame's task and input ID from the decoder's borrowed SEI.
 *
 * @param[in] payload The bounded video marking or legacy JSON object.
 */
VideoFrameMetadata decode_metadata(
    std::string_view payload
) {
    if (payload.find('\0') != std::string_view::npos)
        return {};
    if (payload.substr(0, 5) == "task-")
        return decode_marking(payload);

    const auto start = payload.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos || payload[start] != '{')
        return {};
    const auto object = json::parse(payload, nullptr, false);
    const auto task = object.find("taskId");
    if (task == object.end() || !task->is_string())
        return {};
    VideoFrameMetadata metadata;
    metadata.task_id = task->get_ref<const std::string&>();
    if (metadata.task_id.find_first_not_of(" \t\r\n") == std::string::npos ||
        metadata.task_id.find('\0') != std::string::npos)
        return {};
    const auto id = object.find("frameId");
    if (id != object.end() && id->is_number_integer() &&
        (!id->is_number_unsigned() || id->get<uint64_t>() <= uint64_t(std::numeric_limits<int64_t>::max())))
        metadata.frame_id = id->get<int64_t>();
    return metadata;
}

} // namespace

void RtcVideoFrameSequence::read_result(
    Frame& frame,
    const uint8_t* data,
    int size
) {
    frame.metadata = data && size > 0 && size <= max_size
        ? decode_metadata({reinterpret_cast<const char*>(data), static_cast<size_t>(size)})
        : VideoFrameMetadata{};

    std::lock_guard lock(mutex_);
    if (!confirmed_ && !prefix_.empty() && base_task_id(frame.metadata.task_id) == base_task_id(prefix_))
        confirmed_ = true;
    frame.generation_confirmed = confirmed_;
}

} // namespace xmax::detail
