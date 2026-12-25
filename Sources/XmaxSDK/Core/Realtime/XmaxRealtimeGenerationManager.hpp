//
//  XmaxRealtimeGenerationManager.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Stream/StreamController.hpp"
#include "Media/Interaction/InteractionController.hpp"
#include "Service/Realtime/RealtimeContext.hpp"
#include <optional>

namespace xmax::detail {

/**
 * Manages cached generation conditions, result confirmation, and task trajectory delivery.
 */
class XmaxRealtimeGenerationManager {

  public:

    /**
     * The service-layer generation-conditions type.
     */
    using Context = RealtimeContext;

    /**
     * The most recently committed generation conditions; empty before the first submission.
     */
    std::optional<Context> context;

    /**
     * Retains the media controller's interaction channel for generation boundaries.
     *
     * @param[in,out] interaction The local interaction channel, which outlives this manager.
     */
    explicit XmaxRealtimeGenerationManager(
        InteractionController& interaction
    ) : interaction_(interaction) {
    }

    /**
     * Starts generation and waits for result publication before caching the conditions.
     *
     * @param[in,out] stream The current connection's realtime transport controller.
     * @param[in] value The conditions for this generation.
     * @param[in] safety_check Whether to enable safety checks for this task.
     * @param[in] cancel The cooperative cancellation predicate.
     * @param[in] deadline The absolute deadline shared by all stages of this generation request.
     * @param[in] on_start_sent Runs after a new start succeeds and before waiting for remote frames.
     */
    void start(
        StreamController& stream,
        const Context& value,
        bool safety_check,
        const Cancel& cancel,
        Clock::time_point deadline,
        const std::function<void()>& on_start_sent = {}
    ) {
        const auto check_startup = [&] {
            require(
                !cancel(),
                XMAX_CANCELLED,
                "Generation cancelled"
            );
            require(
                Clock::now() < deadline,
                XMAX_TIMEOUT,
                "Realtime generation start timed out"
            );
        };

        interaction_.clear();
        check_startup();
        stream.start(
            value.prompt,
            value.reference,
            value.face,
            safety_check,
            cancel,
            deadline
        );
        check_startup();
        if (on_start_sent) {
            on_start_sent();
            check_startup();
        }

        stream.wait_remote(
            cancel,
            deadline
        );
        check_startup();
        context = value;
    }

    /**
     * Updates the current conditions without changing task-level safety checks.
     *
     * @param[in,out] stream The current connection's realtime transport controller.
     * @param[in] value The replacement generation conditions.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void update(
        StreamController& stream,
        const Context& value,
        const Cancel& cancel
    ) {
        stream.update(value.prompt, value.reference, value.face, cancel);
        require(!cancel(), XMAX_CANCELLED, "Generation cancelled");
        context = value;
    }

    /**
     * Sends samples only to the same connection revision and generation task.
     *
     * @param[in,out] stream The current connection's realtime transport controller.
     * @param[in] sample The sample copied at submission.
     * @param[in] epoch The current connection's cancellation revision.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void send_interaction(
        StreamController& stream,
        const InteractionController::Sample& sample,
        uint64_t epoch,
        const Cancel& cancel
    ) {
        if (sample.epoch == epoch && sample.task == stream.task() && !cancel())
            stream.tracks(
                sample.points,
                cancel
            );
    }

    /**
     * Disables trajectory delivery and optionally clears cached conditions.
     *
     * @param[in] clear_context Whether to discard generation conditions.
     */
    void reset(
        bool clear_context
    ) {
        interaction_.clear();
        if (clear_context)
            context.reset();
    }

  private:

    /**
     * The borrowed local interaction channel owned by the media controller.
     */
    InteractionController& interaction_;
};
} // namespace xmax::detail
