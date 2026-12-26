//
//  RealtimeTiming.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Service/Realtime/RealtimeTiming.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include <iomanip>
#include <locale>
#include <sstream>

namespace xmax::detail {
namespace {

/**
 * The primary startup stages measured by the lifecycle thread.
 */
constexpr RealtimeTiming::Stage stages[]{
    RealtimeTiming::session,
    RealtimeTiming::initialization,
    RealtimeTiming::preparation,
    RealtimeTiming::join,
    RealtimeTiming::publication,
    RealtimeTiming::submission,
    RealtimeTiming::subscription,
    RealtimeTiming::first_frame
};

/**
 * Appends a diagnostic breakdown of the remote path. These intervals may overlap public stages.
 *
 * @param[in,out] out The localized performance log with millisecond precision already configured.
 * @param[in] metrics The observed milestones of one startup with a known remote publication.
 * @param[in] language The current diagnostic language.
 * @param[in] separator The localized separator between labels and values.
 */
void append_remote_timing(
    std::ostringstream& out,
    const RtcRemoteVideoTiming::Metrics& metrics,
    xmax_log_language language,
    const std::string& separator
) {
    const auto label = [language](
        const char* chinese,
        const char* english
    ) {
        return XmaxLogger::localized(
            language,
            chinese,
            english
        );
    };
    const auto branch = [](bool last) { return last ? "\n   └─ " : "\n   ├─ "; };
    out << "\n└─ " << label(
        "远端视频明细",
        "Remote Video Details"
    );
    out << branch(!metrics.subscription && !metrics.reused) << label(
        "等待远端发布",
        "Remote Publication Wait"
    ) << separator << *metrics.publication << " ms";
    if (metrics.subscription || metrics.reused) {
        out << branch(!metrics.decoded) << label(
            "发起远端订阅",
            "Remote Subscription Request"
        ) << separator;
        if (metrics.reused)
            out << label(
                "已订阅",
                "Already Subscribed"
            );
        else
            out << *metrics.subscription << " ms";
    }
    if (metrics.decoded)
        out << branch(!metrics.confirmation) << label(
            "首个解码帧到达",
            "First Decoded Frame Arrival"
        ) << separator << *metrics.decoded << " ms";
    if (metrics.confirmation)
        out << branch(true) << label(
            "当前任务首帧确认",
            "Current Task First Frame Confirmation"
        ) << separator << *metrics.confirmation << " ms";
}
} // namespace

RealtimeTiming::RealtimeTiming(
    std::function<Clock::time_point()> now,
    std::function<void(const xmax_realtime_timing&, const Error*)> listener
)
    : now_(std::move(now)), listener_(std::move(listener)) {
    clear();
}

void RealtimeTiming::clear() {
    measured_.clear();
    snapshot_.total_ms = -1;
    snapshot_.remote_publication_wait_ms = -1;
    snapshot_.remote_subscription_request_ms = -1;
    snapshot_.first_decoded_frame_ms = -1;
    snapshot_.task_first_frame_confirmation_ms = -1;
    snapshot_.remote_subscription_reused = -1;
    for (const auto& stage : stages)
        snapshot_.*stage.field = -1;
}

void RealtimeTiming::reset() {
    cancel();
    if (measured_.empty())
        return;

    clear();
    if (listener_)
        listener_(
            snapshot_,
            nullptr
        );
}

void RealtimeTiming::begin(
    std::optional<Clock::time_point> requested_at
) {
    started_ = entered_ = requested_at ? *requested_at : now_();
    active_ = preparation;
    ready_.reset();
    clear();
    if (listener_)
        listener_(
            snapshot_,
            nullptr
        );
}

void RealtimeTiming::record(
    Stage next
) {
    if (!active_ || active_->field == next.field || snapshot_.*next.field >= 0)
        return;

    const auto now = now_();
    measure(
        *active_,
        now - entered_,
        true
    );
    entered_ = now;
    active_ = next;
    if (remote_ && next.field == subscription.field)
        remote_->begin(now);
}

void RealtimeTiming::finish_initialization() {
    if (active_ && active_->field == initialization.field)
        measure(
            initialization,
            now_() - entered_,
            true
        );
}

void RealtimeTiming::record_session(
    Clock::duration elapsed,
    bool failed
) {
    if (!active_)
        return;
    if (failed)
        active_ = session;
    measure(
        session,
        elapsed,
        true
    );
}

void RealtimeTiming::measure(
    Stage stage,
    Clock::duration elapsed,
    bool notify
) {
    auto& duration = snapshot_.*stage.field;
    if (duration >= 0)
        return;

    measured_.push_back(stage);
    duration = std::chrono::duration<double, std::milli>(elapsed).count();
    if (notify && listener_)
        listener_(
            snapshot_,
            nullptr
        );
}

void RealtimeTiming::ready() {
    if (active_)
        ready_ = now_();
}

void RealtimeTiming::finish() {
    if (active_)
        complete(ready_ ? *ready_ : now_());
}

void RealtimeTiming::failure(
    const Error& error
) {
    if (!active_)
        return;
    if (error.code == XMAX_CANCELLED) {
        cancel();
        return;
    }

    complete(
        now_(),
        &error
    );
}

void RealtimeTiming::cancel() {
    if (remote_ && active_)
        remote_->finish();
    active_.reset();
    ready_.reset();
}

void RealtimeTiming::complete(
    Clock::time_point end,
    const Error* error
) {
    measure(
        *active_,
        end - entered_,
        false
    );
    snapshot_.total_ms = std::chrono::duration<double, std::milli>(end - started_).count();
    const auto last = *active_;
    active_.reset();
    const auto remote = remote_ ? remote_->finish() : RtcRemoteVideoTiming::Metrics{};
    snapshot_.remote_publication_wait_ms = remote.publication.value_or(-1);
    snapshot_.remote_subscription_request_ms = remote.subscription.value_or(-1);
    snapshot_.first_decoded_frame_ms = remote.decoded.value_or(-1);
    snapshot_.task_first_frame_confirmation_ms = remote.confirmation.value_or(-1);
    if (remote.reused || remote.subscription)
        snapshot_.remote_subscription_reused = remote.reused ? 1 : 0;

    XmaxLogger::write(
        LogCategory::Timing,
        XMAX_LOG_INFO,
        [&](auto language) {
            const bool failed = error != nullptr;
            const auto label = [&](const Stage& stage) {
                return XmaxLogger::localized(
                    language,
                    stage.chinese,
                    stage.english
                );
            };
            const auto separator = XmaxLogger::localized(
                language,
                "：",
                ": "
            );
            std::ostringstream out;
            out.imbue(std::locale::classic());
            out << XmaxLogger::localized(
                language,
                failed ? "实时生成启动未完成耗时" : "实时生成启动耗时",
                failed ? "Incomplete Realtime Generation Startup Timing"
                       : "Realtime Generation Startup Timing"
            );
            out << std::fixed << std::setprecision(1);
            out << "\n├─ " << XmaxLogger::localized(
                language,
                failed ? "已耗时" : "总耗时",
                failed ? "Elapsed" : "Total"
            ) << separator << snapshot_.total_ms << " ms";
            if (failed)
                out << "\n├─ " << XmaxLogger::localized(
                    language,
                    "停留阶段",
                    "Pending Stage"
                ) << separator << label(last);

            for (const auto& stage : measured_) {
                const double value = snapshot_.*stage.field;
                const bool final_row =
                    !failed && !remote.publication && stage.field == measured_.back().field;
                out << (final_row ? "\n└─ " : "\n├─ ")
                    << label(stage) << separator << value << " ms";
            }
            if (failed)
                out << (remote.publication ? "\n├─ " : "\n└─ ") << XmaxLogger::localized(
                    language,
                    "失败原因",
                    "Failure Reason"
                ) << separator << error->code << " " << XmaxLogger::redact(error->what());
            if (remote.publication)
                append_remote_timing(
                    out,
                    remote,
                    language,
                    separator
                );
            return out.str();
        },
        XMAX_LOG_PERFORMANCE
    );
    if (listener_)
        listener_(
            snapshot_,
            error
        );
}
} // namespace xmax::detail
