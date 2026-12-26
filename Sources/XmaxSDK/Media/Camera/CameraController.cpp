//
//  CameraController.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Media/Camera/CameraController.hpp"
#include "Media/Video/VideoFrameScaler.hpp"
#include "Foundation/Media/FrameConverter.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"

namespace xmax::detail {
namespace {

/**
 * Aggregates camera validation and synchronous delivery costs by time window rather than logging each frame.
 */
struct CameraMetrics {

    /**
     * The mutex protecting the sampling window and accumulated frame metrics.
     */
    std::mutex mutex;

    /**
     * The configuration revision used to discard records from earlier configurations.
     */
    uint64_t generation = 0;

    /**
     * The recorded frame count in the current sampling window.
     */
    uint64_t count = 0;

    /**
     * The sampling window's monotonic start time.
     */
    Clock::time_point since{};

    /**
     * The window's accumulated frame-validation time, in milliseconds.
     */
    double validation_ms = 0;

    /**
     * The window's accumulated synchronous delivery time, in milliseconds.
     */
    double delivery_ms = 0;

    /**
     * The maximum per-frame validation time in the window, in milliseconds.
     */
    double validation_max_ms = 0;

    /**
     * The maximum per-frame synchronous delivery time in the window, in milliseconds.
     */
    double delivery_max_ms = 0;

    /**
     * Aggregates actual frame rate, validation time, and synchronous delivery time over two-second windows.
     *
     * @param[in] begin The monotonic time when frame validation started.
     * @param[in] validated The monotonic time when frame validation finished.
     * @param[in] delivered The monotonic time when synchronous delivery finished.
     * @param[in] width The input width, in pixels.
     * @param[in] height The input height, in pixels.
     */
    void record(
        Clock::time_point begin,
        Clock::time_point validated,
        Clock::time_point delivered,
        uint32_t width,
        uint32_t height
    ) noexcept {
        try {
            const auto config = XmaxLogger::configuration();
            std::lock_guard<std::mutex> lock(mutex);

            if (since == Clock::time_point{} || generation != config.generation) {
                generation = config.generation;
                since = begin;
                count = 0;
                validation_ms = delivery_ms = validation_max_ms = delivery_max_ms = 0;
            }

            ++count;

            const auto validation = std::chrono::duration<double, std::milli>(validated - begin).count();
            const auto delivery = std::chrono::duration<double, std::milli>(delivered - validated).count();
            validation_ms += validation;
            delivery_ms += delivery;
            validation_max_ms = std::max(validation_max_ms, validation);
            delivery_max_ms = std::max(delivery_max_ms, delivery);

            const auto seconds = std::chrono::duration<double>(delivered - since).count();

            if (seconds < 2)
                return;

            XmaxLogger::write(
                LogCategory::Media,
                XMAX_LOG_DEBUG,
                [&](auto language) {
                    return XmaxLogger::localized(
                               language,
                               "摄像头处理性能 (Camera Pipeline Performance)",
                               "Camera Pipeline Performance"
                           ) +
                           "\n├─ input=" + std::to_string(width) + "x" + std::to_string(height) +
                           ", output_fps=" + std::to_string(count / seconds) +
                           "\n├─ validation_avg_ms=" + std::to_string(validation_ms / count) +
                           ", validation_max_ms=" + std::to_string(validation_max_ms) +
                           "\n└─ delivery_avg_ms=" + std::to_string(delivery_ms / count) +
                           ", delivery_max_ms=" + std::to_string(delivery_max_ms);
                },
                XMAX_LOG_PERFORMANCE
            );
            since = {};
        } catch (...) {
            // Keep diagnostic failures from interrupting capture and publication.
        }
    }
};
} // namespace

CameraController::~CameraController() {
    stop();
    {
        std::lock_guard<std::mutex> lock(capture_mutex_);
        capture_exiting_ = true;
    }
    capture_changed_.notify_one();
    if (capture_worker_.joinable())
        capture_worker_.join();
}

std::future<void> CameraController::queue_capture(
    std::packaged_task<void()> work,
    bool start_worker
) {
    auto result = work.get_future();
    {
        std::lock_guard<std::mutex> lock(capture_mutex_);
        if (!capture_worker_.joinable()) {
            if (!start_worker)
                return {};
            capture_worker_ = std::thread([this] { capture_loop(); });
        }
        capture_work_.push_back(std::move(work));
    }
    capture_changed_.notify_one();
    return result;
}

void CameraController::capture_loop() {
    for (;;) {
        std::packaged_task<void()> work;
        {
            std::unique_lock<std::mutex> lock(capture_mutex_);
            const auto has_work = [this] { return capture_exiting_ || !capture_work_.empty(); };
            if (first_frame_deadline_) {
                if (!capture_changed_.wait_until(lock, *first_frame_deadline_, has_work)) {
                    first_frame_deadline_.reset();
                    lock.unlock();
                    check_first_frame_deadline();
                    continue;
                }
            } else {
                capture_changed_.wait(lock, has_work);
            }
            if (capture_work_.empty())
                return;
            work = std::move(capture_work_.front());
            capture_work_.pop_front();
        }
        work();
    }
}

void CameraController::check_first_frame_deadline() {
    std::shared_ptr<Recovery> binding;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        binding = recovery_;
    }
    if (binding && !binding->cancelled)
        report_failure(Error(XMAX_TIMEOUT, "Camera did not deliver a video frame"), binding->failure, true);
}

/**
 * Starts native capture and optionally waits for its first usable frame.
 *
 * @param[in] device The UTF-8 camera identifier; an empty string selects the default camera.
 * @param[in] format The requested pixel dimensions and frame rate, subject to the interface's format
 * limits.
 * @param[in] output The synchronous native-thread callbacks for capture frames and errors.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 */
void CameraController::start(
    const std::string& device,
    xmax_video_format format,
    CaptureCallbacks output,
    const Cancel& cancel,
    bool wait_for_first_frame,
    CameraProcessingOptions processing
) {
    validate_camera_processing(processing);
    auto before_rotation = format;
    if (processing.rotation == 90 || processing.rotation == 270)
        std::swap(before_rotation.width, before_rotation.height);
    stop();
    XmaxLogger::write(
        LogCategory::Media,
        XMAX_LOG_INFO,
        [&](auto language) {
            return XmaxLogger::localized(
                       language,
                       "准备摄像头 (Prepare Camera)",
                       "Prepare Camera"
                   ) +
                   "\n└─ " +
                   std::to_string(format.width) + " × " + std::to_string(format.height) + " @ " +
                   std::to_string(format.fps) + " fps";
        }
    );
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_ = false;
        running_ = false;
        failure_.reset();
        last_timestamp_ = -1;
        next_output_timestamp_us_ = -1;
    }

    auto binding = std::make_shared<Recovery>();
    binding->device = device;
    binding->format = before_rotation;
    binding->failure = output.failure;
    binding->check_orientation = processing.rotation == 0 && format.width != format.height;
    const auto metrics = std::make_shared<CameraMetrics>();
    CaptureCallbacks callbacks;
    callbacks.frame = [this, output, metrics, before_rotation, processing, format,
                       weak = std::weak_ptr<Recovery>(binding)](Frame frame) {
        try {
            const bool profiling = XmaxLogger::is_enabled(XMAX_LOG_PERFORMANCE);
            const auto begin = profiling ? Clock::now() : Clock::time_point{};
            const auto width = frame.width, height = frame.height;
            validate_frame(frame.view());
            const auto current = weak.lock();
            if (!current)
                return;
            bool retry_orientation = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (failure_ || current->cancelled || recovery_ != current || current->orientation_retrying)
                    return;
                if (current->check_orientation) {
                    current->check_orientation = false;
                    // Match Web: reopen once with transposed capture preferences when the first
                    // frame has the opposite orientation. Explicit opposite-orientation capture
                    // and manual rotation keep their requested capture mode.
                    if (width != height && (width > height) != (current->format.width > current->format.height)) {
                        current->orientation_retrying = true;
                        std::swap(current->format.width, current->format.height);
                        retry_orientation = true;
                    }
                }
            }
            if (retry_orientation) {
                queue_capture(std::packaged_task<void()>([this, current] { retry_capture_orientation(current); }), false);
                return;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (failure_ || current->cancelled)
                    return;
                // Advance an output schedule instead of imposing a full interval after every
                // accepted arrival. Half-frame scheduling tolerance absorbs capture jitter;
                // a long stall resets the schedule without releasing a burst of old frames.
                if (processing.limit_output_rate) {
                    const double interval = 1000000.0 / format.fps;
                    const double timestamp = double(frame.timestamp_us);
                    if (last_timestamp_ >= 0 && frame.timestamp_us > last_timestamp_ &&
                        timestamp + interval / 2 < next_output_timestamp_us_)
                        return;
                    if (next_output_timestamp_us_ < 0 || frame.timestamp_us <= last_timestamp_ ||
                        timestamp - next_output_timestamp_us_ > interval)
                        next_output_timestamp_us_ = timestamp + interval;
                    else
                        next_output_timestamp_us_ += interval;
                }
                frame.timestamp_us = std::max(last_timestamp_ + 1, frame.timestamp_us);
                last_timestamp_ = frame.timestamp_us;
            }
            if (frame.width == before_rotation.width && frame.height == before_rotation.height) {
                validate_frame(frame.view());
            } else {
                auto scaled = copy_scaled_video_frame(
                    frame.view(),
                    before_rotation,
                    false,
                    true,
                    frame.buffers
                );
                scaled.presentation_mirrored = frame.presentation_mirrored;
                scaled.color_primaries = frame.color_primaries;
                scaled.color_transfer = frame.color_transfer;
                // Release the captured planes through their original frame after scaling.
                std::swap(
                    frame,
                    scaled
                );
            }
            if (processing.rotation) {
                if (frame.format == XMAX_I420)
                    frame = bgra_frame(frame);
                frame = rotate_camera_frame(std::move(frame), processing.rotation);
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (failure_)
                    return;
            }

            const auto validated = profiling ? Clock::now() : Clock::time_point{};
            output.frame(std::move(frame));

            if (profiling)
                metrics->record(
                    begin,
                    validated,
                    Clock::now(),
                    width,
                    height
                );

            {
                std::lock_guard<std::mutex> lock(mutex_);
                ready_ = true;
            }
            changed_.notify_all();
        } catch (const std::exception&) {
            report_failure(
                Error(
                    XMAX_MEDIA_ERROR,
                    "Camera frame processing failed"
                ),
                output.failure
            );
        }
    };
    callbacks.failure = [this, output](Error error) {
        report_failure(
            std::move(error),
            output.failure
        );
    };

    callbacks.defer_startup = [this, weak = std::weak_ptr<Recovery>(binding)](std::function<void()> work) {
        const auto current = weak.lock();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!current || current->cancelled || recovery_ != current || current->retrying || ready_ || failure_)
                return false;
        }
        queue_capture(std::packaged_task<void()>([current, work = std::move(work)] {
            if (!current->cancelled)
                work();
        }), false);
        return true;
    };
    binding->callbacks = std::move(callbacks);
    binding->callbacks.interrupted = [this, weak = std::weak_ptr<Recovery>(binding)](Error cause) {
        if (auto current = weak.lock())
            interrupted(current, std::move(cause));
    };
    {
        std::lock_guard<std::mutex> lock(mutex_);
        recovery_ = binding;
    }

    try {
        queue_capture(std::packaged_task<void()>([&, binding] {
            require(!cancel() && !binding->cancelled, XMAX_CANCELLED, "Camera startup cancelled");
            capture_ = factory_();
            capture_->start(device, before_rotation, binding->callbacks, cancel);
            if (!wait_for_first_frame) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (failure_)
                    throw *failure_;
                running_ = true;
                first_frame_deadline_ = Clock::now() + std::chrono::seconds(10);
            }
        }), true).get();

        if (!wait_for_first_frame)
            return;

        const auto deadline = Clock::now() + std::chrono::seconds(12);
        std::unique_lock<std::mutex> lock(mutex_);

        for (;;) {
            require(
                !cancel(),
                XMAX_CANCELLED,
                "Camera startup cancelled"
            );
            if (failure_)
                throw *failure_;
            if (ready_)
                break;

            require(
                Clock::now() < deadline,
                XMAX_TIMEOUT,
                "Camera produced no frames"
            );
            changed_.wait_for(
                lock,
                std::chrono::milliseconds(20)
            );
        }

        // Commit under the failure lock so each error belongs to startup or runtime, never both.
        running_ = true;
        lock.unlock();

        XmaxLogger::write(
            LogCategory::Media,
            XMAX_LOG_INFO,
            [](auto language) {
                return XmaxLogger::localized(
                    language,
                    "摄像头首帧就绪 (Camera First Frame Ready)",
                    "Camera First Frame Ready"
                );
            }
        );
    } catch (...) {
        stop();
        throw;
    }
}

void CameraController::retry_capture_orientation(const std::shared_ptr<Recovery>& binding) {
    const Cancel cancelled = [binding] { return binding->cancelled.load(); };
    if (cancelled())
        return;
    try {
        // Reopen on the capture worker; stopping drains callbacks from the original request.
        if (capture_) {
            capture_->stop();
            capture_.reset();
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (cancelled() || recovery_ != binding || failure_)
                return;
            binding->orientation_retrying = false;
        }
        capture_ = factory_();
        capture_->start(binding->device, binding->format, binding->callbacks, cancelled);
    } catch (const Error& error) {
        if (!cancelled())
            binding->callbacks.failure(error);
    } catch (const std::exception& error) {
        if (!cancelled())
            binding->callbacks.failure(Error(XMAX_MEDIA_ERROR, error.what()));
    }
}

void CameraController::interrupted(const std::shared_ptr<Recovery>& binding, Error cause) {
    bool startup = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (binding->cancelled || recovery_ != binding || failure_)
            return;
        if (binding->retrying) {
            binding->interruption = std::move(cause);
            changed_.notify_all();
            return;
        }
        // A preview may already be bound while the first camera sample is pending.
        startup = !running_ || !ready_;
        if (!startup)
            binding->retrying = true;
    }
    if (startup) {
        binding->callbacks.failure(std::move(cause));
        return;
    }
    queue_capture(std::packaged_task<void()>([this, binding] { recover_capture(binding); }), false);
}

void CameraController::recover_capture(const std::shared_ptr<Recovery>& binding) {
    const Cancel cancelled = [binding] { return binding->cancelled.load(); };
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    std::optional<Error> last_failure;
    while (!cancelled() && Clock::now() < deadline) {
        if (capture_) {
            capture_->stop();
            capture_.reset();
        }
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (changed_.wait_for(lock, std::chrono::milliseconds(250), [&] { return cancelled() || failure_.has_value(); }))
                return;
            ready_ = false;
            binding->interruption.reset();
        }
        last_failure.reset();
        try {
            capture_ = factory_();
            capture_->start(binding->device, binding->format, binding->callbacks, cancelled);
        } catch (const Error& error) {
            last_failure = error;
            continue;
        } catch (const std::exception&) {
            continue;
        }
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait_until(lock, std::min(deadline, Clock::now() + std::chrono::seconds(1)), [&] {
            return ready_ || cancelled() || binding->interruption || failure_.has_value();
        });
        if (cancelled() || failure_)
            return;
        last_failure = binding->interruption;
        if (ready_ && !last_failure) {
            binding->retrying = false;
            return;
        }
    }
    if (!cancelled())
        binding->callbacks.failure(last_failure.value_or(
            Error(XMAX_CAMERA_CAPTURE_FAILED, "Camera capture did not resume after interruption")));
}

/**
 * Retains the first capture failure and forwards it only after startup has committed.
 *
 * @param[in] error The original capture or frame-processing failure.
 * @param[in] receiver The runtime failure receiver, invoked outside the camera-state lock.
 */
void CameraController::report_failure(
    Error error,
    const std::function<void(Error)>& receiver,
    bool first_frame_pending
) {
    bool notify;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (failure_ || (first_frame_pending && ready_))
            return;

        failure_ = error;
        notify = running_;
    }
    changed_.notify_all();

    if (notify && receiver)
        receiver(std::move(error));
}

/**
 * Stops camera capture and drains frame and failure callbacks before returning.
 */
void CameraController::stop() noexcept {
    auto stopped = stop_async();
    if (stopped.valid())
        stopped.wait();
}

std::future<void> CameraController::stop_async() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (recovery_)
            recovery_->cancelled = true;
    }
    changed_.notify_all();
    return queue_capture(std::packaged_task<void()>([this] { stop_capture(); }), false);
}

void CameraController::stop_capture() noexcept {
    first_frame_deadline_.reset();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
        recovery_.reset();
    }

    if (capture_) {
        capture_->stop();
        capture_.reset();
        XmaxLogger::write(
            LogCategory::Media,
            XMAX_LOG_INFO,
            [](auto language) {
                return XmaxLogger::localized(
                    language,
                    "摄像头已停止 (Camera Stopped)",
                    "Camera Stopped"
                );
            }
        );
    }
}
} // namespace xmax::detail
