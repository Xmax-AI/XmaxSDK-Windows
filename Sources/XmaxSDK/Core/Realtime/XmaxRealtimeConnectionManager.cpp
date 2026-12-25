//
//  XmaxRealtimeConnectionManager.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeConnectionManager.hpp"
#include <cmath>
#include <future>

namespace xmax::detail {

XmaxRealtimeConnectionManager::XmaxRealtimeConnectionManager(
    std::shared_ptr<ApiService> api
)
    : service_(api), relay_(std::move(api)) {
}

void XmaxRealtimeConnectionManager::create(
    StreamController& stream,
    VideoEncodingConfiguration encoding,
    bool publish_audio,
    RealtimeTiming& timing,
    const Cancel& cancel
) {
    heartbeat_started_ = false;
    std::exception_ptr session_error;
    auto session = std::async(
        std::launch::async,
        [this, &cancel, &session_error] {
            started_at_ = Clock::now();
            try {
                service_.create(cancel);
            } catch (...) {
                session_error = std::current_exception();
            }
            return Clock::now() - *started_at_;
        }
    );

    // Drain the request before rollback, keeping each branch's own completion time.
    std::exception_ptr engine_error;
    try {
        stream.initialize_engine(
            encoding,
            publish_audio
        );
    } catch (...) {
        engine_error = std::current_exception();
    }
    timing.finish_initialization();
    const auto duration = session.get();
    timing.record_session(
        duration,
        !engine_error && session_error
    );
    if (engine_error)
        std::rethrow_exception(engine_error);
    if (session_error)
        std::rethrow_exception(session_error);
}

void XmaxRealtimeConnectionManager::join(
    StreamController& stream,
    bool publish_audio,
    RtcEventListener callbacks,
    const Cancel& cancel
) {
    stream.event_relay(
        [relay = relay_, session = service_.active()](const json& message, const Cancel& cancelled) {
            relay.relay(
                session.id,
                session.model_id,
                message,
                cancelled
            );
        }
    );
    callbacks.credentials_required = service_.bind_credentials(stream.credential_updater());
    stream.join(
        service_.active().room,
        publish_audio,
        std::move(callbacks),
        cancel
    );
}

void XmaxRealtimeConnectionManager::start_heartbeat(
    const std::string& session_id,
    std::chrono::milliseconds interval,
    std::function<void(Error)> failure
) {
    if (heartbeat_started_ || !started_at_ || session_id.empty() || session_id != service_.active().id)
        return;

    const auto seconds = std::chrono::duration<double>(Clock::now() - *started_at_).count();
    const auto grace = static_cast<int64_t>(std::ceil(std::max(0.0, seconds)));
    service_.start_heartbeat(
        grace,
        interval,
        std::move(failure)
    );
    heartbeat_started_ = true;
}

void XmaxRealtimeConnectionManager::close(
    StreamController& stream
) {
    started_at_.reset();
    heartbeat_started_ = false;
    auto closing = std::async(
        std::launch::async,
        [this] { service_.close(); }
    );
    stream.stop();
    closing.get();
}
} // namespace xmax::detail
