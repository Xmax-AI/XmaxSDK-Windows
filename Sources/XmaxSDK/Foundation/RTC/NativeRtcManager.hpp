//
//  NativeRtcManager.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once

#include "Foundation/RTC/RtcManaging.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace xmax::detail {

/**
 * Shared external-track lifecycle for native engines with explicit stream subscriptions.
 */
class NativeRtcManager : public RtcManaging {
  public:
    /**
     * Reserves a process-wide vendor instance until shutdown completes.
     */
    explicit NativeRtcManager(
        std::atomic<bool>& lease
    );

    /**
     * Selects a publishing account before joining. An empty ID accepts the first remote publisher.
     */
    void select_remote_user(
        const std::string& user
    ) final;

    /**
     * Initializes external tracks, waits for room entry and starts publication.
     */
    void join_room(
        const RtcRoomJoinConfiguration&,
        VideoEncodingConfiguration,
        bool,
        RtcEventListener,
        const Cancel&
    ) final;

    /**
     * Waits for the selected stream until cancellation or the shared startup deadline.
     */
    void subscribe_remote_video(
        const Cancel&,
        Clock::time_point
    ) final;

    /**
     * Detaches the active renderer without leaving the room.
     */
    void unsubscribe_remote_video() final;

    /**
     * Updates playback when the selected account publishes an audio stream.
     */
    void subscribe_remote_audio(
        bool enabled
    ) final;

    /**
     * Retains a normalized playback level across room entry.
     */
    void set_remote_audio_volume(
        float value
    ) final;

    /**
     * Gates delivery of owned PCM without changing playback.
     */
    void observe_remote_media(
        bool enabled
    ) final;

    /**
     * Stops subscriptions and drains vendor callbacks before releasing the engine lease.
     */
    void leave_room() noexcept final;

  protected:

    /**
     * Serializes engine operations against detachment. Callbacks never acquire this lock.
     */
    std::mutex engine_mutex_;

    /**
     * Immutable between opening the engine and draining its callbacks.
     */
    RtcEventListener listener_;

    /**
     * Rejects late frames after a generation stops.
     */
    std::atomic<bool> rendering_{false};

    /**
     * True before native callback registration and after shutdown starts.
     */
    std::atomic<bool> stopped_{true};

    /**
     * Rejects work after the engine has been detached.
     */
    void check_active() const;

    /**
     * Converts vendor errors without logging tokens or native payloads.
     */
    static void check(
        int result,
        const char* operation
    );

    /**
     * Reports the first confirmed video transmission once per connection.
     */
    void published();

    /**
     * Releases a pending room join.
     */
    void joined();

    /**
     * Fails pending waits and notifies the session owner once.
     */
    void failed(
        const char* operation,
        int code
    ) noexcept;

    /**
     * Tracks asynchronous publications even when they arrive before start signaling.
     */
    void publication(
        const char* user,
        const char* stream,
        bool video,
        bool available
    );

    /**
     * Filters callbacks against the server-selected user or first publisher.
     */
    bool selected(
        const char* user
    );

    /**
     * Copies an I420 view before the native decoder recycles its planes.
     *
     * @param[in] frame The decoded video with borrowed plane storage.
     * @param[in] sei The metadata attached to this frame, or null when absent.
     * @param[in] size The metadata size in bytes.
     */
    void video(
        xmax_video_frame frame,
        const uint8_t* sei = nullptr,
        int size = 0
    ) noexcept;

    /**
     * Copies subscribed PCM only when the application is observing remote audio.
     */
    void audio(
        const void* data,
        size_t bytes,
        uint32_t rate,
        uint32_t channels,
        int64_t time_ms
    ) noexcept;

    /**
     * Emits direction-specific quality samples for adaptation.
     */
    void quality(
        int up,
        int down
    );

    /**
     * Initializes unavailable counters for the given direction.
     */
    static xmax_video_statistics counters(
        const char* remote = nullptr
    );

    /**
     * Updates public media counters and the adaptive controller.
     */
    void statistics(
        xmax_video_statistics value
    );

  private:

    /**
     * Initializes native external inputs without joining a room.
     */
    virtual void initialize(
        const RtcRoomJoinConfiguration&,
        VideoEncodingConfiguration
    ) = 0;

    /**
     * Starts asynchronous room entry once the controller is still current.
     */
    virtual void enter_room(
        const RtcRoomJoinConfiguration&
    ) = 0;

    /**
     * Starts publication after the room entry callback.
     */
    virtual void publish(
        bool audio
    ) = 0;

    /**
     * Subscribes the specified native stream or removes its renderer.
     */
    virtual void receive_video(
        const std::string& stream,
        bool enabled
    ) = 0;

    /**
     * Applies audio subscriptions independently of video publication order.
     */
    virtual void receive_audio(
        const std::string& stream,
        bool enabled
    ) = 0;

    /**
     * Applies the retained playback level to a joined engine.
     */
    virtual void set_playback_volume(
        int percent
    ) = 0;

    /**
     * Detaches observers and drains the native engine.
     */
    virtual void close() noexcept = 0;

    /**
     * Waits on a native signal while observing SDK cancellation and the shared deadline.
     */
    void wait(
        std::unique_lock<std::mutex>& lock,
        const Cancel&,
        Clock::time_point,
        bool remote
    );

    /**
     * Handles delayed publication on a separate thread to avoid re-entering a vendor callback.
     */
    void audio_loop() noexcept;

    /**
     * Vendor singleton reservation, released after all callbacks drain.
     */
    std::atomic<bool>& lease_;

    /**
     * Prevents duplicate leave calls from releasing another controller's reservation.
     */
    std::atomic<bool> released_{false};

    /**
     * Guards room membership and publication IDs.
     */
    std::mutex mutex_;

    /**
     * Wakes join, remote publication and audio subscription waits.
     */
    std::condition_variable changed_;

    /**
     * Current selected remote account.
     */
    std::string user_;

    /**
     * Published camera stream ID.
     */
    std::string video_id_;

    /**
     * Published microphone stream ID.
     */
    std::string audio_id_;

    /**
     * Requested playback percentage, retained even before room entry.
     */
    int volume_ = 0;

    /**
     * Engine is ready for live volume changes.
     */
    bool playback_ready_ = false;

    /**
     * Native renderer binding under the engine mutex.
     */
    std::string bound_video_;

    /**
     * First terminal room failure.
     */
    std::string error_;

    /**
     * Successful room entry signal.
     */
    bool joined_ = false;

    /**
     * Suppresses repeated publication notifications.
     */
    std::atomic<bool> published_{false};

    /**
     * Gates result playback independently of PCM observation.
     */
    std::atomic<bool> playing_{false};

    /**
     * Gates PCM callbacks independently of playback volume.
     */
    std::atomic<bool> observing_{false};

    /**
     * Reconciles audio publication and result activation in either order.
     */
    std::thread audio_worker_;
};
} // namespace xmax::detail
