//
//  RealtimeTiming.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Common.hpp"
#include "Foundation/RTC/RtcRemoteVideoTiming.hpp"
#include <optional>
#include <vector>

namespace xmax::detail {

/**
 * Measures generation startup on the lifecycle thread. Session creation can overlap
 * engine initialization. Total time is measured directly from request to readiness.
 */
class RealtimeTiming {

  public:

    /**
     * A duration field and its localized performance log labels.
     */
    struct Stage {

        /**
         * The public metric updated when this stage ends.
         */
        double xmax_realtime_timing::*field;

        /**
         * The Chinese performance log label.
         */
        const char* chinese;

        /**
         * The English performance log label.
         */
        const char* english;
    };

    /**
     * Creates the server session and obtains room credentials.
     */
    static constexpr Stage session{&xmax_realtime_timing::session_ms, "创建会话", "Session Creation"};

    /**
     * Loads the RTC adapter and initializes the native engine.
     */
    static constexpr Stage initialization{
        &xmax_realtime_timing::rtc_initialization_ms, "初始化 RTC", "RTC Initialization"
    };

    /**
     * Prepares local tracks, encoding and generation settings.
     */
    static constexpr Stage preparation{
        &xmax_realtime_timing::local_stream_preparation_ms, "准备本地流", "Local Stream Preparation"
    };

    /**
     * Waits for the RTC provider to confirm room entry.
     */
    static constexpr Stage join{&xmax_realtime_timing::rtc_join_ms, "RTC 入房", "RTC Room Join"};

    /**
     * Publishes the prepared tracks and enables local delivery.
     */
    static constexpr Stage publication{&xmax_realtime_timing::publish_ms, "发布本地流", "Local Stream Publication"};

    /**
     * Submits the generation command through the first successful send.
     */
    static constexpr Stage submission{
        &xmax_realtime_timing::start_signal_submission_ms, "提交开始信令", "Start Signal Submission"
    };

    /**
     * Waits for the result publisher and binds its video subscription.
     */
    static constexpr Stage subscription{
        &xmax_realtime_timing::remote_stream_wait_ms, "订阅远端流", "Remote Stream Subscription"
    };

    /**
     * Waits for the first displayable result of the requested task.
     */
    static constexpr Stage first_frame{
        &xmax_realtime_timing::first_frame_ms, "首帧到达", "First Frame Arrival"
    };

    /**
     * Retains a monotonic clock and an optional receiver for immutable snapshot copies.
     *
     * @param[in] now The clock shared by all stages.
     * @param[in] listener Receives each new snapshot on the lifecycle thread.
     */
    explicit RealtimeTiming(
        std::function<Clock::time_point()> now = Clock::now,
        std::function<void(const xmax_realtime_timing&, const Error*)> listener = {}
    );

    /**
     * Begins a new request in local preparation.
     *
     * @param[in] requested_at Request entry time, defaulting to the current clock.
     */
    void begin(
        std::optional<Clock::time_point> requested_at = std::nullopt
    );

    /**
     * Clears measurements from a replaced local source and notifies observers if needed.
     */
    void reset();

    /**
     * Starts the next stage. Completed stages cannot be entered again.
     *
     * @param[in] next The stage about to run.
     */
    void record(
        Stage next
    );

    /**
     * Ends engine initialization without counting the subsequent wait for credentials.
     */
    void finish_initialization();

    /**
     * Publishes the independent duration measured by the session request on the worker.
     *
     * @param[in] elapsed Time from request startup through response validation or failure.
     * @param[in] failed Whether session creation is the cause of startup failure.
     */
    void record_session(
        Clock::duration elapsed,
        bool failed
    );

    /**
     * Creates a room-specific observer so callbacks from a released room cannot affect a new one.
     */
    std::shared_ptr<RtcRemoteVideoTiming> bind_remote() {
        remote_ = std::make_shared<RtcRemoteVideoTiming>();
        return remote_;
    }

    /**
     * Freezes the readiness timestamp before state callbacks and audio setup.
     */
    void ready();

    /**
     * Publishes the final snapshot once generation has been committed.
     */
    void finish();

    /**
     * Reports the elapsed time and active stage on failure. Cancellation retains partial results.
     *
     * @param[in] error The error that interrupted startup.
     */
    void failure(
        const Error& error
    );

    /**
     * Discards a cancelled attempt without reporting a startup failure.
     */
    void cancel();

    /**
     * Returns a copy of the measured stages. Negative durations indicate unavailable values.
     */
    xmax_realtime_timing snapshot() const {
        return snapshot_;
    }

  private:

    /**
     * Initializes all measurements to unavailable and clears the log order.
     */
    void clear();

    /**
     * Stores a stage once and optionally publishes the updated snapshot.
     *
     * @param[in] stage The completed stage.
     * @param[in] elapsed The duration measured for the stage.
     * @param[in] notify Whether to emit an intermediate snapshot.
     */
    void measure(
        Stage stage,
        Clock::duration elapsed,
        bool notify
    );

    /**
     * Completes the timeline and emits one localized performance summary.
     */
    void complete(
        Clock::time_point end,
        const Error* error = nullptr
    );

    /**
     * The monotonic clock used to timestamp every transition.
     */
    std::function<Clock::time_point()> now_;

    /**
     * The lifecycle event sink, if configured.
     */
    std::function<void(const xmax_realtime_timing&, const Error*)> listener_;

    /**
     * Remote diagnostics shared only with the current room, independent of the public stages.
     */
    std::shared_ptr<RtcRemoteVideoTiming> remote_;

    /**
     * The latest snapshot for this request.
     */
    xmax_realtime_timing snapshot_{};

    /**
     * Completed stages in the order shown in the performance log.
     */
    std::vector<Stage> measured_;

    /**
     * The current stage, absent outside a generation startup.
     */
    std::optional<Stage> active_;

    /**
     * The beginning of this request.
     */
    Clock::time_point started_;

    /**
     * The start of the current uninterrupted interval.
     */
    Clock::time_point entered_;

    /**
     * The instant at which the result became displayable.
     */
    std::optional<Clock::time_point> ready_;
};
} // namespace xmax::detail
