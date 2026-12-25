//
//  RtcRemoteVideoTiming.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Common.hpp"
#include <algorithm>
#include <mutex>
#include <optional>

namespace xmax::detail {

/**
 * Tracks the selected result stream across tasks in one RTC room. All timestamps use the
 * local monotonic clock. These diagnostics never control frame delivery or startup readiness.
 */
class RtcRemoteVideoTiming {

  public:

    /**
     * Remote startup intervals in milliseconds. Missing boundaries leave the interval absent.
     */
    struct Metrics {

        /**
         * Time from the start signal to observed publication, zero for an existing stream.
         */
        std::optional<double> publication;

        /**
         * Time spent issuing the native video subscription request.
         */
        std::optional<double> subscription;

        /**
         * Whether the provider had already subscribed before the start signal.
         */
        bool reused = false;

        /**
         * Time from subscription or reuse to the first decoded video callback.
         */
        std::optional<double> decoded;

        /**
         * Time from the first decoded frame to the first frame matching the active task's SEI.
         */
        std::optional<double> confirmation;
    };

    /**
     * Starts observing a new task without discarding an existing publication or subscription.
     *
     * @param[in] sent The successful start signal timestamp.
     */
    void begin(
        Clock::time_point sent
    ) {
        std::lock_guard lock(mutex_);
        sent_ = sent;
        decoded_.reset();
        confirmed_.reset();
        pending_ = true;
    }

    /**
     * Records the first publication notification for the selected stream.
     *
     * @param[in] at The time the provider first reported the stream as available.
     */
    void published(
        Clock::time_point at
    ) {
        std::lock_guard lock(mutex_);
        if (!published_)
            published_ = at;
    }

    /**
     * Invalidates cached subscription data when the selected stream goes away.
     */
    void unpublished() {
        std::lock_guard lock(mutex_);
        published_.reset();
        subscribed_.reset();
    }

    /**
     * Records the synchronous provider call separately from subsequent network delivery.
     *
     * @param[in] start The instant before calling the provider.
     * @param[in] end The instant the provider accepted the subscription.
     */
    void subscribed(
        Clock::time_point start,
        Clock::time_point end
    ) {
        std::lock_guard lock(mutex_);
        subscribing_ = start;
        subscribed_ = end;
    }

    /**
     * Clears a detached renderer while retaining the remote publication.
     */
    void unsubscribed() {
        std::lock_guard lock(mutex_);
        subscribed_.reset();
    }

    /**
     * Avoids clock reads and locking on frames after the last required observation.
     */
    bool pending() const {
        return pending_.load(std::memory_order_relaxed);
    }

    /**
     * Records callback arrival before pixel conversion. The first matching frame can also
     * be the first decoded frame, in which case no additional frame wait was needed.
     *
     * @param[in] arrived The decoded frame's arrival time.
     * @param[in] matched Whether the SEI confirmed the task, absent for transports without SEI.
     */
    void frame(
        Clock::time_point arrived,
        std::optional<bool> matched
    ) {
        std::lock_guard lock(mutex_);
        if (!pending_ || !sent_ || arrived < *sent_)
            return;
        if (!decoded_ || arrived < *decoded_)
            decoded_ = arrived;
        if (matched.value_or(false))
            confirmed_ = arrived;
        if (!matched || *matched)
            pending_ = false;
    }

    /**
     * Ends this task's observations and retains room state for any subsequent generation.
     */
    Metrics finish() {
        std::lock_guard lock(mutex_);
        pending_ = false;
        Metrics result;
        const auto sent = std::exchange(
            sent_,
            std::nullopt
        );
        if (!sent || !published_)
            return result;

        result.publication = elapsed(
            *sent,
            *published_
        );
        if (!subscribed_)
            return result;

        result.reused = *subscribed_ <= *sent;
        if (!result.reused)
            result.subscription = elapsed(
                subscribing_,
                *subscribed_
            );
        if (decoded_)
            result.decoded = elapsed(
                std::max(*subscribed_, *sent),
                *decoded_
            );
        if (confirmed_)
            result.confirmation = elapsed(
                *decoded_,
                *confirmed_
            );
        return result;
    }

  private:

    /**
     * Returns elapsed milliseconds, clamped to zero when the two operations overlap.
     *
     * @param[in] start The observation interval's origin.
     * @param[in] end The timestamp of the observed event.
     */
    static double elapsed(
        Clock::time_point start,
        Clock::time_point end
    ) {
        return std::chrono::duration<double, std::milli>(std::max(start, end) - start).count();
    }

    /**
     * Serializes room events, lifecycle transitions and the first decoded frames.
     */
    std::mutex mutex_;

    /**
     * Whether another decoded frame might complete a measurement.
     */
    std::atomic<bool> pending_{false};

    /**
     * The current request's signal timestamp, absent between attempts.
     */
    std::optional<Clock::time_point> sent_;

    /**
     * The selected stream's first publication notification.
     */
    std::optional<Clock::time_point> published_;

    /**
     * The start of the most recent successful subscription call.
     */
    Clock::time_point subscribing_{};

    /**
     * The provider's acceptance of the currently bound subscription.
     */
    std::optional<Clock::time_point> subscribed_;

    /**
     * The first decoded callback accepted for this request.
     */
    std::optional<Clock::time_point> decoded_;

    /**
     * The arrival of the frame that first identified the active task.
     */
    std::optional<Clock::time_point> confirmed_;
};

} // namespace xmax::detail
