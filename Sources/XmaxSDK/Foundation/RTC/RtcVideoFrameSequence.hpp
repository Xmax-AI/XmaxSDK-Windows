//
//  RtcVideoFrameSequence.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

namespace xmax::detail {

/**
 * Numbers outgoing frames and confirms the first decoded result for one generation task.
 */
class RtcVideoFrameSequence {

  public:

    /**
     * The maximum encoded SEI payload size in bytes.
     */
    static constexpr int max_size = 128;

    /**
     * The metadata owned by one synchronous video submission.
     */
    struct Payload {

        /**
         * The UTF-8 task identifier, content marking, and decimal frame ID.
         */
        std::array<uint8_t, max_size> bytes{};

        /**
         * The encoded byte count, or zero when the frame has no metadata.
         */
        int size = 0;

        /**
         * The signaling task ID length before the SDK appends the content marking.
         */
        size_t task_size = 0;

        /**
         * The number reserved for this submission.
         */
        int64_t frame_id = 0;

        /**
         * Returns the original task ID while this payload remains alive.
         */
        std::string_view task_id() const {
            return {reinterpret_cast<const char*>(bytes.data()), task_size};
        }
    };

    /**
     * Resets both frame numbering and result confirmation at a task boundary.
     *
     * @param[in] task The signaling task ID with its platform query, or an empty string to stop.
     */
    void reset(
        std::string task
    ) {
        const auto task_size = task.size();
        if (!task.empty()) {
            task += task.find('?') == std::string::npos ? '?' : '&';
            task += "ai_generated=true&provider=xmax&frameId=";
        }
        std::lock_guard lock(mutex_);
        prefix_.swap(task);
        task_size_ = task_size;
        next_id_ = 0;
        confirmed_ = false;
    }

    /**
     * Reserves an ID before native submission, including attempts the transport rejects.
     *
     * @return An empty payload outside generation or when the complete marking exceeds the limit.
     */
    Payload next() {
        Payload payload;
        std::lock_guard lock(mutex_);
        if (prefix_.empty())
            return payload;
        payload.frame_id = static_cast<int64_t>(next_id_++);
        if (prefix_.size() >= payload.bytes.size())
            return payload;

        auto* begin = reinterpret_cast<char*>(payload.bytes.data());
        std::memcpy(begin, prefix_.data(), prefix_.size());
        const auto result = std::to_chars(begin + prefix_.size(), begin + payload.bytes.size(), payload.frame_id);
        if (result.ec == std::errc{}) {
            payload.size = static_cast<int>(result.ptr - begin);
            payload.task_size = task_size_;
        }
        return payload;
    }

    /**
     * Reads each frame's metadata and confirms startup once the active task ID matches.
     *
     * @param[in,out] frame The decoded result whose metadata and startup status are populated.
     * @param[in] data The frame's borrowed SEI payload, or null when absent.
     * @param[in] size The payload size in bytes.
     */
    void read_result(
        Frame& frame,
        const uint8_t* data,
        int size
    );

  private:

    /**
     * Serializes task changes with media-thread submissions and decoded results.
     */
    std::mutex mutex_;

    /**
     * The task's encoded fields up to the frame ID value, empty between tasks.
     */
    std::string prefix_;

    /**
     * The number of bytes in the original signaling task ID.
     */
    size_t task_size_ = 0;

    /**
     * The next input frame ID in the active task.
     */
    uint64_t next_id_ = 0;

    /**
     * Whether a decoded frame has identified the active generation task.
     */
    bool confirmed_ = false;
};

} // namespace xmax::detail
