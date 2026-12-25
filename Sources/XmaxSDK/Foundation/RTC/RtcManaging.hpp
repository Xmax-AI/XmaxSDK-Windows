//
//  RtcManaging.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/RTC/RtcEventListener.hpp"
#include "Foundation/RTC/RtcVideoFrameSequence.hpp"
#include "Foundation/Media/ExternalAudioPacket.hpp"
#include "Foundation/RTC/VideoEncodingConfiguration.hpp"
#include "Foundation/RTC/RoomJoinConfiguration.hpp"
#include "Foundation/Media/VideoFrame.hpp"

namespace xmax::detail {

/**
 * The transport contract for room connection, external publication, result reception, and encoding
 * configuration.
 */
class RtcManaging {

  public:

    /**
     * Releases the RTC adapter after leaving the room and draining callbacks.
     *
     * @note Finish concurrent calls using this object before destroying it.
     */
    virtual ~RtcManaging() = default;

    /**
     * Initializes the engine, external inputs and encoder without joining a room.
     *
     * @param[in] app_id The provider application ID.
     * @param[in] encoding The initial uplink video settings.
     * @param[in] publish_audio Whether to prepare a custom PCM track for publication.
     */
    virtual void initialize_engine(
        const std::string& app_id,
        VideoEncodingConfiguration encoding,
        bool publish_audio
    ) = 0;

    /**
     * Binds callbacks and credentials, then waits for room entry and starts publication.
     *
     * @param[in] connection The current RTC room connection information.
     * @param[in] publish_audio Whether to publish a custom PCM track on join.
     * @param[in] callbacks Callbacks for result frames, RTC events, failures, and first publication; drained
     * before leave returns.
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     */
    virtual void join_room(
        const RtcRoomJoinConfiguration& connection,
        bool publish_audio,
        RtcEventListener callbacks,
        const Cancel& cancel
    ) = 0;

    /**
     * Changes custom PCM publication while connected.
     */
    virtual void publish_local_audio(
        bool enabled
    ) {
        require(!enabled, XMAX_UNSUPPORTED, "Custom PCM publication is unavailable");
    }

    /**
     * Sends an encoded room-signaling fragment and reports transport failures.
     *
     * @param[in] bytes The encoded bytes to process; they must remain valid until this synchronous call
     * returns.
     */
    virtual void send_room_message(
        const std::string& bytes
    ) = 0;

    /**
     * Resets the outgoing frame sequence at a generation boundary.
     *
     * @param[in] task The active signaling task ID, or an empty string to stop marking frames.
     */
    void set_video_task(
        const std::string& task
    ) {
        video_frames_.reset(task);
    }

    /**
     * Publishes owned input pixels; may be called on a media thread.
     *
     * A synchronous XMAX_RTC_ERROR rejects one frame. Terminal transport failures use the room
     * failure callback. Only accepted frames may trigger a submitted-frame notification.
     *
     * @param[in] frame The frame or borrowed view to deliver; its pixels must remain valid until this
     * synchronous call returns.
     */
    virtual void push_external_video_frame(
        const Frame& frame
    ) = 0;

    /**
     * Publishes a 10 ms PCM packet without local playback.
     *
     * A synchronous XMAX_RTC_ERROR rejects one packet. Terminal transport failures use the room
     * failure callback.
     *
     * @param[in] frame The 480 mono PCM16 samples and shared source timestamp.
     */
    virtual void push_external_audio_frame(
        const ExternalAudioPacket& frame
    ) {
        (void)frame;
        throw Error(XMAX_UNSUPPORTED, "This RTC backend does not support external audio");
    }

    /**
     * Selects the remote account before the first room event.
     */
    virtual void select_remote_user(
        const std::string&
    ) {
    }

    /**
     * Subscribes to the selected remote video before the caller's deadline.
     */
    virtual void subscribe_remote_video(
        const Cancel& cancel,
        Clock::time_point deadline
    ) = 0;

    /**
     * Invalidates the remote video subscription while retaining the room.
     */
    virtual void unsubscribe_remote_video() {
    }

    /**
     * Applies new token credentials without changing the room identity.
     */
    virtual void update_credentials(
        const RtcRoomJoinConfiguration&
    ) {
    }

    /**
     * Identifies the signaling protocol for this adapter.
     */
    virtual RtcProvider provider() const noexcept = 0;

    /**
     * Changes result audio subscription at a generation boundary.
     */
    virtual void subscribe_remote_audio(
        bool enabled
    ) {
        (void)enabled;
    }

    /**
     * Retains result-user playback volume and applies it when remote audio is available.
     *
     * @param[in] value A finite volume in [0, 1]; 0 mutes playback.
     *
     * @note May run concurrently with room join and leave. Native resources and the retained setting
     * must remain protected without holding a lock across connection or first-frame waits.
     */
    virtual void set_remote_audio_volume(
        float value
    ) = 0;

    /**
     * Enables result-user PCM observation without changing playback volume or audio subscription policy.
     *
     * @param[in] enabled Whether to copy remote PCM for application delivery.
     */
    virtual void observe_remote_media(
        bool enabled
    ) = 0;

    /**
     * Applies effective dimensions, frame rate, and bitrate policy.
     *
     * @param[in] value The resolved encoding dimensions, frame rate, bitrate limits, and degradation
     * preference.
     */
    virtual void configure_video_encoding(
        VideoEncodingConfiguration value
    ) = 0;

    /**
     * Leaves RTC and drains frame, event, and failure callbacks before returning.
     */
    virtual void leave_room() noexcept = 0;

  protected:

    /**
     * The task metadata for adapters that attach SEI directly to each submitted frame.
     */
    RtcVideoFrameSequence video_frames_;
};

/**
 * The shared native RTC adapter factory; must not return an empty object.
 */
using RtcFactory = std::function<std::shared_ptr<RtcManaging>()>;

/**
 * Reports whether the current build includes a native RTC backend.
 */
bool rtc_available() noexcept;

/**
 * Creates a native RTC adapter or reports unsupported capability on other platforms.
 *
 * @return A shared native RTC adapter; unsupported platforms throw a capability error.
 */
std::shared_ptr<RtcManaging> make_rtc();
} // namespace xmax::detail
