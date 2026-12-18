//
//  RoomController.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Service/Realtime/RealtimeSessionConnection.hpp"
#include "Stream/Room/RoomEvent.hpp"
#include "Stream/Room/RoomMessageSender.hpp"
#include "Stream/Room/RoomHeartbeat.hpp"
#include "Stream/Room/RoomCommandController.hpp"

namespace xmax::detail {

/**
 * Manages RTC room membership, signaling, acknowledgments, and heartbeat.
 */
class RoomController {

  public:

    /** Configures the room keepalive interval independently of the session heartbeat. */
    explicit RoomController(
        std::chrono::milliseconds heartbeat_interval = std::chrono::seconds(10)
    );

    /**
     * Drains room callbacks and releases the native backend.
     */
    ~RoomController();

    /** Binds the transport shared with the media and encoding controllers. */
    void bind(std::shared_ptr<RtcManaging> rtc);

    /**
     * Joins the server-assigned room and enables media-thread publication only after success.
     *
     * @param[in] value The server-assigned room identity and credentials.
     * @param[in] encoding The uplink encoding configuration for this join.
     * @param[in] publish_audio Whether to publish a custom PCM track on join.
     * @param[in] callbacks The room's result-frame, statistics, and failure callbacks.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void join(
        const RtcSessionConnection& value,
        VideoEncodingConfiguration encoding,
        bool publish_audio,
        RtcEventListener callbacks,
        const Cancel& cancel
    );

    /**
     * Disables media-thread access, leaves the room, and drains callbacks; safe to repeat.
     */
    void leave() noexcept;

    /**
     * Reports whether room join has completed.
     */
    bool joined() const {
        return joined_;
    }

    /**
     * The room connection information, accessed only on the lifecycle thread.
     */
    RtcSessionConnection connection;

    /**
     * The generation task identifier, or empty when generation is inactive.
     */
    std::string task;

    /**
     * Sends room signaling using the shared send budget.
     *
     * @param[in] message The unfragmented business message.
     * @param[in] cancel The cooperative cancellation predicate.
     * @param[in] maintain The keepalive operation invoked while waiting for send budget.
     * @param[in] deadline The latest completion time for a bounded startup send.
     */
    void send(
        const json& message,
        const Cancel& cancel,
        const std::function<void()>& maintain = {},
        Clock::time_point deadline = Clock::time_point::max()
    );

    /**
     * Cancels all pending controls owned by the current task before sending stop.
     */
    void cancel_commands();

    /**
     * Installs the session-scoped HTTP copy for the next room join.
     */
    void event_relay(
        RoomCommandController::Relay relay
    );

    /**
     * Sends normalized points for the current task, rejecting empty or invalid coordinates.
     *
     * @param[in] points The coordinates in sampling order, each in [0, 1].
     * @param[in] cancel The cooperative cancellation predicate.
     * @param[in] maintain The keepalive callback invoked during send waits.
     */
    void tracks(
        const std::vector<xmax_point>& points,
        const Cancel& cancel,
        const std::function<void()>& maintain
    );

  private:

    /** Shared transport used only for room membership and signaling. */
    std::shared_ptr<RtcManaging> rtc_;

    /**
     * Whether RTC join completed, accessed only by the lifecycle thread.
     */
    bool joined_ = false;

    /**
     * The sender managing fragmentation and sliding-window budget.
     */
    RoomMessageSender sender_;

    /** The interval between room keepalives. */
    std::chrono::milliseconds heartbeat_interval_;

    /** The room-scoped keepalive scheduler. */
    RoomHeartbeat heartbeat_;

    /**
     * The current room's receipt and retry owner, invalidated before native leave.
     */
    std::shared_ptr<RoomCommandController> commands_;

    /**
     * The session-scoped independent HTTP relay used by the next room.
     */
    RoomCommandController::Relay relay_;
};
} // namespace xmax::detail
