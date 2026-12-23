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

namespace xmax::detail {

/**
 * Delivers bounded, owned remote audio and video on independent serial workers for immediate and scheduled delivery.
 */
class RemoteMediaFrameDispatcher {

  public:
    explicit RemoteMediaFrameDispatcher(size_t maximum_packets = 256, size_t maximum_bytes = 32 * 1024 * 1024);
    ~RemoteMediaFrameDispatcher();
    void shutdown();

    // The previous callback is released by the caller outside lifecycle locks.
    RemoteMediaListener listener(RemoteMediaListener value,
                                 xmax_media_frame_delivery mode = XMAX_MEDIA_DELIVERY_IMMEDIATE);
    bool has_listener() const;
    void bind(uint64_t token);
    void unbind(uint64_t token);
    void audio(AudioFrame frame, uint64_t token);
    void video(std::shared_ptr<Frame> frame, uint64_t token);
    void wait_ready(uint64_t token, Clock::time_point deadline, const Cancel& cancel);
    RealtimeMediaPlayer& player() { return player_; }

  private:
    struct Delivery;
    std::unique_ptr<Delivery> immediate_, playback_;
    RealtimeMediaPlayer player_;
    std::mutex ingress_;
    std::condition_variable ready_;
    uint64_t token_ = 0, stream_ = 0;
    bool received_ = false, stopped_ = false;
    RemoteAudioTimeline audio_timeline_;
    void rebind(uint64_t token, uint64_t stream);
};
} // namespace xmax::detail
