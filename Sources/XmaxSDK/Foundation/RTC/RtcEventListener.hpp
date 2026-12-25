//
//  RtcEventListener.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"
#include "Foundation/Media/AudioFrame.hpp"
#include "Foundation/RTC/RtcRemoteVideoTiming.hpp"
#include "Foundation/RTC/RtcVideoFrameSequence.hpp"

namespace xmax::detail {

/**
 * Delivers RTC frames, events, failures, and first-publication notifications to realtime control.
 */
struct RtcEventListener {

    /**
     * Requests an immediate credential refresh when a token is expiring.
     */
    std::function<void()> credentials_required;

    /**
     * The owned-frame callback, invoked on the native media thread.
     */
    std::function<void(Frame)> frame;

    /**
     * Invalidates the result binding when the selected remote user stops publishing video.
     */
    std::function<void()> video_unpublished;

    /**
     * The receiver for RTC state, statistics, and network-quality events.
     */
    std::function<void(xmax_event)> event;

    /**
     * The native RTC failure callback, invoked on a native RTC thread.
     */
    std::function<void(Error)> failure;

    /**
     * Starts local publication timing once the provider has confirmed room entry.
     */
    std::function<void()> publishing;

    /**
     * The connection's performance measurements shared with the lifecycle thread.
     */
    std::shared_ptr<RtcRemoteVideoTiming> remote_timing;

    /**
     * The first-actual-publication notification, distinct from successful frame submission.
     */
    std::function<void()> published;

    /**
     * The copied result-user PCM callback, invoked before remote-user mixing on the native media thread.
     */
    std::function<void(AudioFrame)> audio;

    /**
     * The full directional video statistics, including each native processing-stage frame rate.
     */
    std::function<void(xmax_video_statistics)> statistics;

    /**
     * The copied room-signaling sender account and UTF-8 payload, delivered on a native RTC thread.
     */
    std::function<void(std::string, std::string)> message;

    /**
     * Returns the active local listener revision before submission, or zero when disabled.
     */
    std::function<uint64_t()> local_revision;

    /**
     * Queues an owned copy of a submitted frame while the caller still owns its pixels.
     */
    std::function<void(const Frame&, uint64_t, std::string_view, int64_t)> local_video;

    /**
     * Reports an accepted input using the exact identity attached to the native frame.
     *
     * @param[in] source The borrowed frame submitted to RTC.
     * @param[in] revision The local observation revision captured before submission.
     * @param[in] metadata The marking used by the successful submission.
     */
    void submitted(
        const Frame& source,
        uint64_t revision,
        const RtcVideoFrameSequence::Payload& metadata
    ) const noexcept {
        if (!revision || !metadata.size || !local_video)
            return;
        try {
            local_video(source, revision, metadata.task_id(), metadata.frame_id);
        } catch (...) {
            // A recording failure cannot undo an accepted RTC submission.
        }
    }
};
} // namespace xmax::detail
