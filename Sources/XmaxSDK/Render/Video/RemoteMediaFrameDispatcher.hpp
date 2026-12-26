//
//  RemoteMediaFrameDispatcher.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/RemoteMediaFrame.hpp"
#include "Render/Video/RemoteAudioTimeline.hpp"
#include "Render/Playback/RealtimeMediaPlayer.hpp"
#include <atomic>
#include <string_view>

namespace xmax::detail {

/**
 * Delivers submitted input and remote media on independent bounded serial workers.
 */
class RemoteMediaFrameDispatcher {

  public:
    explicit RemoteMediaFrameDispatcher(size_t maximum_packets = 256, size_t maximum_bytes = 32 * 1024 * 1024);
    ~RemoteMediaFrameDispatcher();
    void shutdown();

    // The previous callback is released by the caller outside lifecycle locks.
    RemoteMediaListener listener(RemoteMediaListener value,
                                 xmax_media_frame_delivery mode = XMAX_MEDIA_DELIVERY_IMMEDIATE);

    /**
     * Replaces the submitted-video listener and invalidates queued and in-flight submissions.
     *
     * @param[in] value The packet receiver, or an empty function to stop local observation.
     * @return The previous listener for release outside the lifecycle lock.
     */
    RemoteMediaListener local_listener(
        RemoteMediaListener value
    );

    /**
     * Returns zero when a submitted video frame does not need an application copy.
     */
    uint64_t local_revision() const noexcept {
        return local_revision_.load();
    }

    /**
     * Queues a copy of an accepted input if its listener and generation are still current.
     *
     * @param[in] source The video frame borrowed from the publishing thread.
     * @param[in] revision The listener revision before native submission.
     * @param[in] task The signaling task ID.
     * @param[in] id The input sequence number attached to this frame.
     */
    void local_video(
        const Frame& source,
        uint64_t revision,
        std::string_view task,
        int64_t id
    );
    bool has_listener() const;
    void bind(uint64_t token);
    void unbind(uint64_t token);
    void audio(AudioFrame frame, uint64_t token);

    /**
     * Starts callback delivery and playback with the first confirmed result of the bound task.
     *
     * @param[in] frame The processed video frame, or null to signal a gap.
     * @param[in] token The connection revision that produced the frame.
     */
    void video(
        std::shared_ptr<Frame> frame,
        uint64_t token
    );

    /**
     * Requires a new confirmed result before the next task can report readiness.
     */
    void reset_first_frame();

    void wait_ready(uint64_t token, Clock::time_point deadline, const Cancel& cancel);
    RealtimeMediaPlayer& player() { return player_; }

  private:
    struct Delivery;
    std::unique_ptr<Delivery> immediate_, playback_;

    /**
     * The independent queue for successful input submissions.
     */
    std::unique_ptr<Delivery> local_;

    /**
     * Storage for local inputs without a camera pool, scoped to the active listener and stream.
     * Access is serialized by ingress_.
     */
    std::shared_ptr<FrameBufferPool> local_buffers_;

    /**
     * The observed input stream revision, distinct from its remote result timeline.
     */
    std::atomic<uint64_t> local_revision_{0};

    RealtimeMediaPlayer player_;
    std::mutex ingress_;
    std::condition_variable ready_;
    uint64_t token_ = 0, stream_ = 0;
    bool received_ = false, stopped_ = false;
    RemoteAudioTimeline audio_timeline_;
    void rebind(uint64_t token, uint64_t stream);
};
} // namespace xmax::detail
