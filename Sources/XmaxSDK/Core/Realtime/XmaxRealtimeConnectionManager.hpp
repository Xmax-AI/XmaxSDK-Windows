//
//  XmaxRealtimeConnectionManager.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Service/Realtime/RealtimeSessionService.hpp"
#include "Service/Realtime/RealtimeTiming.hpp"
#include "Stream/StreamController.hpp"
#include "Service/Realtime/RealtimeEventRelayService.hpp"
#include <optional>

namespace xmax::detail {

/**
 * Coordinates allocation, keepalive, and release of the server session and RTC connection.
 */
class XmaxRealtimeConnectionManager {

  public:

    /**
     * Retains the shared API service for session requests.
     *
     * @param[in] api The API service for the realtime model and environment.
     */
    explicit XmaxRealtimeConnectionManager(
        std::shared_ptr<ApiService> api
    );

    /**
     * Creates the server session in parallel with native engine initialization.
     * Both operations finish before room entry or rollback.
     *
     * @param[in,out] stream The allocated transport, initialized on the lifecycle thread.
     * @param[in] encoding The uplink settings resolved during local preparation.
     * @param[in] publish_audio Whether to prepare a custom audio track.
     * @param[in,out] timing The startup measurements owned by the lifecycle thread.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void create(
        StreamController& stream,
        VideoEncodingConfiguration encoding,
        bool publish_audio,
        RealtimeTiming& timing,
        const Cancel& cancel
    );

    /**
     * Returns the current session; its identifier is empty before allocation.
     */
    const RealtimeSession& active() const {
        return service_.active();
    }

    /**
     * Joins the RTC room assigned by the server session.
     *
     * @param[in,out] stream The current realtime transport controller.
     * @param[in] publish_audio Whether to publish a custom PCM track on join.
     * @param[in] callbacks The RTC frame and lifecycle callbacks.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void join(
        StreamController& stream,
        bool publish_audio,
        RtcEventListener callbacks,
        const Cancel& cancel
    );

    /** Observes HTTP heartbeat sends independently of room keepalives. */
    void heartbeat_listener(RealtimeSessionService::HeartbeatListener listener) {
        service_.heartbeat_listener(std::move(listener));
    }

    /**
     * Starts session billing heartbeats once after this session's generating state is committed.
     */
    void start_heartbeat(
        const std::string& session_id,
        std::chrono::milliseconds interval,
        std::function<void(Error)> failure
    );

    /**
     * Submits server closure concurrently with local RTC cleanup and drains session heartbeats.
     *
     * @param[in,out] stream The current realtime transport controller.
     */
    void close(
        StreamController& stream
    );

  private:

    /**
     * The server-session resource for the current model.
     */
    RealtimeSessionService service_;

    /**
     * The authenticated independent command-relay service.
     */
    RealtimeEventRelayService relay_;

    /**
     * The session-creation start used for the first billing grace duration.
     */
    std::optional<Clock::time_point> started_at_;

    /**
     * Whether this session has already started its HTTP heartbeat.
     */
    bool heartbeat_started_ = false;
};
} // namespace xmax::detail
