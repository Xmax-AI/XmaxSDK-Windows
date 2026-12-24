//
//  NativeRtcManager.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/NativeRtcManager.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace xmax::detail {

NativeRtcManager::NativeRtcManager(
    std::atomic<bool>& lease
)
    : lease_(lease) {
    if (lease_.exchange(true))
        throw Error(XMAX_INVALID_STATE, "RTC engine is already in use");
}

void NativeRtcManager::select_remote_user(
    const std::string& user
) {
    std::lock_guard lock(mutex_);
    user_ = user;
}

void NativeRtcManager::check_active() const {
    require(!stopped_, XMAX_CANCELLED, "RTC room closed");
}

void NativeRtcManager::check(
    int result,
    const char* operation
) {
    if (result < 0)
        throw Error(XMAX_RTC_ERROR, std::string(operation) + " failed (" + std::to_string(result) + ")");
}

void NativeRtcManager::join_room(
    const RtcRoomJoinConfiguration& room,
    VideoEncodingConfiguration encoding,
    bool audio,
    RtcEventListener listener,
    const Cancel& cancel
) {
    require(!cancel || !cancel(), XMAX_CANCELLED, "RTC join cancelled");
    require(room.provider() == provider() && stopped_ && !released_, XMAX_INVALID_STATE, "Invalid RTC room");
    listener_ = std::move(listener);
    stopped_ = false;
    try {
        initialize(room, encoding);
        require(!cancel || !cancel(), XMAX_CANCELLED, "RTC join cancelled");
        enter_room(room);
        std::unique_lock lock(mutex_);
        wait(lock, cancel, Clock::now() + std::chrono::seconds(15), false);
        lock.unlock();
        {
            std::lock_guard engine(engine_mutex_);
            set_playback_volume(volume_);
            playback_ready_ = true;
        }
        publish(audio);
        audio_worker_ = std::thread([this] { audio_loop(); });
    } catch (...) {
        leave_room();
        throw;
    }
}

void NativeRtcManager::wait(
    std::unique_lock<std::mutex>& lock,
    const Cancel& cancel,
    Clock::time_point deadline,
    bool remote
) {
    for (;;) {
        check_active();
        require(!cancel || !cancel(), XMAX_CANCELLED, "RTC operation cancelled");
        require(error_.empty(), XMAX_RTC_ERROR, error_);
        if (remote ? !video_id_.empty() : joined_)
            return;
        require(
            Clock::now() < deadline, XMAX_TIMEOUT,
            remote ? "Result publication timed out" : "RTC join timed out"
        );
        changed_.wait_until(lock, std::min(deadline, Clock::now() + std::chrono::milliseconds(20)));
    }
}

void NativeRtcManager::joined() {
    std::lock_guard lock(mutex_);
    joined_ = true;
    changed_.notify_all();
}

void NativeRtcManager::published() {
    if (!stopped_ && !published_.exchange(true) && listener_.published)
        listener_.published();
}

void NativeRtcManager::failed(
    const char* operation,
    int code
) noexcept {
    try {
        std::unique_lock lock(mutex_);
        if (stopped_ || !error_.empty())
            return;
        error_ = std::string(operation) + " failed (" + std::to_string(code) + ")";
        changed_.notify_all();
        bool notify = joined_;
        lock.unlock();
        if (notify && listener_.failure)
            listener_.failure(Error(XMAX_RTC_ERROR, error_));
    } catch (...) {
        // Never unwind into a native callback.
    }
}

bool NativeRtcManager::selected(
    const char* user
) {
    std::lock_guard lock(mutex_);
    return !stopped_ && user && *user && user_ == user;
}

void NativeRtcManager::publication(
    const char* user,
    const char* stream,
    bool video,
    bool available
) {
    if (!user || !*user || !stream || !*stream || stopped_)
        return;
    std::unique_lock lock(mutex_);
    if (user_.empty() && available)
        user_ = user;
    if (user_ != user)
        return;
    auto& id = video ? video_id_ : audio_id_;
    if (!available && id != stream)
        return;
    const bool lost = video && !available && rendering_.exchange(false);
    id = available ? stream : "";
    changed_.notify_all();
    lock.unlock();
    if (lost && listener_.video_unpublished)
        listener_.video_unpublished();
}

void NativeRtcManager::subscribe_remote_video(
    const Cancel& cancel,
    Clock::time_point deadline
) {
    std::unique_lock lock(mutex_);
    wait(lock, cancel, deadline, true);
    const auto id = video_id_;
    rendering_ = true;
    lock.unlock();
    std::lock_guard engine(engine_mutex_);
    check_active();
    bound_video_ = id;
    receive_video(id, true);
    require(rendering_, XMAX_CANCELLED, "Result video was unpublished");
}

void NativeRtcManager::unsubscribe_remote_video() {
    rendering_ = false;
    std::lock_guard engine(engine_mutex_);
    if (!stopped_ && !bound_video_.empty()) {
        receive_video(std::exchange(bound_video_, {}), false);
        if (listener_.statistics) {
            xmax_video_statistics empty{};
            empty.struct_size = sizeof(empty);
            empty.direction = 1;
            listener_.statistics(empty);
        }
    }
}

void NativeRtcManager::subscribe_remote_audio(
    bool enabled
) {
    std::lock_guard lock(mutex_);
    playing_ = enabled;
    changed_.notify_all();
}

void NativeRtcManager::set_remote_audio_volume(
    float value
) {
    std::lock_guard lock(engine_mutex_);
    volume_ = int(std::lround(value * 100));
    if (playback_ready_ && !stopped_)
        set_playback_volume(volume_);
}

void NativeRtcManager::observe_remote_media(
    bool enabled
) {
    observing_ = enabled;
}

void NativeRtcManager::audio_loop() noexcept {
    try {
        std::string active;
        std::unique_lock lock(mutex_);
        while (!stopped_) {
            std::string desired = playing_ ? audio_id_ : "";
            if (desired == active) {
                changed_.wait(lock);
                continue;
            }
            lock.unlock();
            {
                std::lock_guard engine(engine_mutex_);
                if (stopped_)
                    break;
                if (!active.empty())
                    receive_audio(active, false);
                if (!desired.empty())
                    receive_audio(desired, true);
                active = std::move(desired);
            }
            lock.lock();
        }
    } catch (...) {
        failed("RTC audio subscription", -1);
    }
}

void NativeRtcManager::leave_room() noexcept {
    if (released_.exchange(true))
        return;
    {
        std::lock_guard lock(mutex_);
        stopped_ = true;
        rendering_ = playing_ = false;
        changed_.notify_all();
    }
    if (audio_worker_.joinable())
        audio_worker_.join();
    std::lock_guard engine(engine_mutex_);
    close();
    lease_ = false;
}

void NativeRtcManager::video(
    xmax_video_frame frame,
    const uint8_t* sei,
    int size
) noexcept {
    if (stopped_ || !rendering_ || !listener_.frame)
        return;
    try {
        frame.struct_size = sizeof(frame);
        frame.pixel_format = XMAX_I420;
        for (int i = 0; i < 3; ++i)
            frame.plane_sizes[i] = frame.strides[i] * (i ? frame.height / 2 : frame.height);
        auto result = Frame::copy(frame);
        if (provider() == RtcProvider::vertc)
            video_frames_.read_result(result, sei, size);
        listener_.frame(std::move(result));
    } catch (...) {
        failed("RTC video callback", -1);
    }
}

void NativeRtcManager::audio(
    const void* data,
    size_t bytes,
    uint32_t rate,
    uint32_t channels,
    int64_t time_ms
) noexcept {
    if (stopped_ || !observing_ || !playing_ || !listener_.audio || !data || !bytes || !rate ||
        (channels != 1 && channels != 2) || bytes % (channels * 2) || bytes > rate * 4ULL)
        return;
    try {
        AudioFrame frame;
        frame.sample_rate = rate;
        frame.channels = channels;
        frame.samples_per_channel = uint32_t(bytes / (channels * 2));
        frame.render_time_ms = time_ms;
        const auto* start = static_cast<const uint8_t*>(data);
        frame.data.assign(start, start + bytes);
        listener_.audio(std::move(frame));
    } catch (...) {
        failed("RTC audio callback", -1);
    }
}

void NativeRtcManager::quality(
    int up,
    int down
) {
    if (stopped_ || !listener_.event)
        return;
    xmax_event event{};
    event.type = XMAX_EVENT_NETWORK_QUALITY;
    event.quality = up;
    event.code = down;
    listener_.event(event);
    event.type = XMAX_EVENT_STATISTICS;
    event.code = 0;
    event.width = event.height = event.fps = event.bitrate_kbps = event.packet_loss_percent = event.e2e_ms =
        -1;
    for (int direction : {0, 1}) {
        event.direction = direction;
        event.quality = direction ? down : up;
        listener_.event(event);
    }
}

xmax_video_statistics NativeRtcManager::counters(
    const char* remote
) {
    xmax_video_statistics value{};
    value.struct_size = sizeof(value);
    value.available = 1;
    value.direction = remote ? 1 : 0;
    if (remote)
        std::memcpy(value.user_id, remote, std::min(std::strlen(remote), sizeof(value.user_id) - 1));
    value.capture_fps = value.encode_fps = value.send_fps = value.decode_fps = value.render_fps = -1;
    value.packet_loss_percent = value.e2e_ms = -1;
    return value;
}

void NativeRtcManager::statistics(
    xmax_video_statistics value
) {
    if (stopped_ || (value.direction && !rendering_))
        return;
    if (listener_.statistics)
        listener_.statistics(value);
    if (listener_.event) {
        xmax_event event{};
        event.type = XMAX_EVENT_STATISTICS;
        event.quality = -1;
        event.direction = value.direction;
        event.width = value.width;
        event.height = value.height;
        event.fps = value.direction ? value.decode_fps : value.send_fps;
        event.bitrate_kbps = value.bitrate_kbps;
        event.packet_loss_percent = value.packet_loss_percent;
        event.e2e_ms = value.e2e_ms;
        listener_.event(event);
    }
}
} // namespace xmax::detail
