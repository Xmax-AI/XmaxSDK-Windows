//
//  RealtimeSessionService.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Service/Realtime/RealtimeSession.hpp"
#include "Service/Network/ApiService.hpp"
#include "Service/Realtime/RealtimeSessionHeartbeat.hpp"

namespace xmax::detail {

/**
 * Validates the server-session response and extracts session and RTC connection information.
 *
 * @param[in] payload The session response's data object, containing required session and RTC fields.
 * @param[in] provider The RTC provider selected for the session.
 * @param[in] explicitly_requested Whether the client explicitly requested this provider.
 *
 * @return A session record with its server identifier and validated RTC information.
 */
RealtimeSession parse_connection(
    const json& payload,
    RtcProvider provider = RtcProvider::agora,
    bool explicitly_requested = false
);

/**
 * Manages session creation, keepalive, and closing, retaining cleanup identifiers after partial failure.
 */
class RealtimeSessionService {

  public:

    /**
     * Retains the shared API service for session creation, keepalive, and closing.
     */
    explicit RealtimeSessionService(
        std::shared_ptr<ApiService> api
    )
        : api_(std::move(api)) {
    }

    using HeartbeatListener = std::function<void(const std::string&)>;

    /** Replaces the send observer; in-flight invocations retain their previous registration. */
    void heartbeat_listener(HeartbeatListener listener);

    /**
     * Stops and drains the heartbeat worker without making a session-close request.
     */
    ~RealtimeSessionService();

    /**
     * Allocates a server session and validates RTC information, retaining the identifier needed for
     * rollback.
     *
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     *
     * @return A borrowed reference to the session with validated connection information.
     */
    const RealtimeSession& create(
        const Cancel& cancel
    );

    /**
     * Refreshes the active server session with cooperative cancellation.
     *
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     * @param[in] first_grace_seconds The startup duration rounded up to seconds, sent only with the first
     * request.
     */
    void heartbeat(
        const Cancel& cancel,
        std::optional<int64_t> first_grace_seconds = {}
    );

    /**
     * Starts one immediate HTTP heartbeat, then periodic requests; failures are reported asynchronously.
     */
    void start_heartbeat(
        int64_t first_grace_seconds,
        std::chrono::milliseconds interval,
        std::function<void(Error)> failure
    );

    /**
     * Invalidates heartbeat results and drains its worker before returning.
     */
    void stop_heartbeat();

    /** Connects expiry and renewal to this session without retaining its transport after leave. */
    std::function<void()> bind_credentials(std::function<void(const RtcRoomJoinConfiguration&)> apply);


    /**
     * Closes the active server session and clears its local record.
     */
    void close();

    /**
     * Borrows the current session record on the lifecycle executor.
     *
     * @return A borrowed active-session reference; do not rely on its previous content after mutation or
     * closing.
     */
    const RealtimeSession& active() const {
        return session_;
    }

  private:

    /**
     * Retains the shared API service so child controllers survive destruction of the client handle.
     */
    std::shared_ptr<ApiService> api_;

    /**
     * The active session and RTC information, cleared on closing.
     */
    RealtimeSession session_;

    /** Accessed atomically by registration and the HTTP worker. */
    std::shared_ptr<HeartbeatListener> heartbeat_listener_;

    /** Binds the current session ID while allowing its observer to change between sends. */
    std::function<void()> heartbeat_observer() const;

    /**
     * The session heartbeat worker, drained before releasing its HTTP dependencies.
     */
    std::unique_ptr<RealtimeSessionHeartbeat> heartbeat_;

    /** Cancellation and expiry are scoped to one server session. */
    std::shared_ptr<RealtimeSessionHeartbeat::Refresh> refresh_;

    /** Applies token changes to the transport that joined this room. */
    std::function<void(const json&, bool)> update_;
};
} // namespace xmax::detail
