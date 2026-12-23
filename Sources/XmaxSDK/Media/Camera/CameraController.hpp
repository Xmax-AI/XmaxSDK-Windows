//
//  CameraController.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/Camera/CameraCapture.hpp"
#include "Service/Media/CameraStreamSettings.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

namespace xmax::detail {

/**
 * Owns native capture, frame preparation, and first-frame readiness.
 */
class CameraController {

  public:

    /**
     * Retains the native camera adapter factory for enumeration and capture.
     */
    explicit CameraController(
        CameraFactory factory = make_camera_capture
    )
        : factory_(std::move(factory)) {
    }

    /**
     * Stops camera capture, drains callbacks, and releases owned media resources.
     */
    ~CameraController();

    /**
     * Enumerates camera identifiers and names without starting capture.
     *
     * @return A camera information snapshot, or an empty collection if no cameras are available.
     */
    std::vector<CameraDevice> devices() {
        return factory_()->devices();
    }

    /**
     * Starts native capture and delivers frames at the requested dimensions.
     * When first-frame waiting is disabled, a first-frame timeout is delivered through the failure callback.
     *
     * @param[in] device The UTF-8 camera identifier; an empty string selects the default camera.
     * @param[in] format The requested pixel dimensions and frame rate, subject to the interface's format
     * limits.
     * @param[in] output The synchronous native-thread callbacks for capture frames and errors.
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     */
    void
    start(
        const std::string& device,
        xmax_video_format format,
        CaptureCallbacks output,
        const Cancel& cancel,
        bool wait_for_first_frame = true,
        CameraProcessingOptions processing = {}
    );

    /**
     * Stops camera capture and drains frame and failure callbacks before returning.
     */
    void stop() noexcept;

    /** Requests capture stop without waiting for the camera thread. */
    std::future<void> stop_async();

  private:

    /** Queues native camera work, starting the camera thread only when capture is requested. */
    std::future<void> queue_capture(std::packaged_task<void()> work, bool start_worker);

    /** Runs native start and stop on the same thread to preserve Media Foundation's COM ownership. */
    void capture_loop();
    void check_first_frame_deadline();

    // Accessed only on the capture worker.
    std::optional<Clock::time_point> first_frame_deadline_;

    struct Recovery {
        std::string device;
        xmax_video_format format;
        CaptureCallbacks callbacks;
        std::function<void(Error)> failure;
        std::atomic<bool> cancelled{false};
        bool retrying = false;
        std::optional<Error> interruption;
        bool check_orientation = false;
        bool orientation_retrying = false;
    };

    void interrupted(const std::shared_ptr<Recovery>& binding, Error cause);
    void recover_capture(const std::shared_ptr<Recovery>& binding);
    void retry_capture_orientation(const std::shared_ptr<Recovery>& binding);

    /** Releases the native adapter on the camera thread. */
    void stop_capture() noexcept;

    /**
     * Retains the first capture failure and forwards it only after startup has committed.
     *
     * @param[in] error The original capture or frame-processing failure.
     * @param[in] receiver The runtime failure receiver, invoked outside the camera-state lock.
     */
    void report_failure(
        Error error,
        const std::function<void(Error)>& receiver,
        bool first_frame_pending = false
    );

    /**
     * The native camera adapter factory for enumeration and capture.
     */
    CameraFactory factory_;

    /**
     * The exclusively owned native camera adapter.
     */
    std::unique_ptr<CameraCapture> capture_;

    /** Serializes camera commands independently of the realtime lifecycle worker. */
    std::mutex capture_mutex_;
    std::condition_variable capture_changed_;
    std::deque<std::packaged_task<void()>> capture_work_;
    std::thread capture_worker_;
    bool capture_exiting_ = false;

    /**
     * The mutex protecting readiness, failure reason, and the latest timestamp.
     */
    std::mutex mutex_;

    /**
     * Notifies waiters when the first frame arrives or capture fails.
     */
    std::condition_variable changed_;

    /**
     * Whether this capture binding has received and delivered its first valid frame.
     */
    bool ready_ = false;

    /**
     * Whether startup has committed and subsequent failures belong to the active camera stream.
     */
    bool running_ = false;
    std::shared_ptr<Recovery> recovery_;

    /**
     * The first capture or conversion failure, including its original code and diagnostics.
     */
    std::optional<Error> failure_;

    /**
     * The latest accepted monotonic timestamp for this input binding, in microseconds.
     */
    int64_t last_timestamp_ = -1;
    double next_output_timestamp_us_ = -1;
};
} // namespace xmax::detail
