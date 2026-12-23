//
//  camera_recovery_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "TestSupport.hpp"
#include <condition_variable>
#include <future>
#include <iostream>

/**
 * The native capture behavior for one camera configuration attempt.
 */
enum class CaptureAttempt {

    /**
     * Delivers a valid preview frame.
     */
    Ready,

    /**
     * Throws before capture becomes ready.
     */
    Throw,

    /**
     * Reports a capture failure from a native worker thread without delivering a frame.
     */
    AsyncFailure,

    /**
     * Delivers a frame and reports failure before native startup returns.
     */
    FrameThenFailure,

    // A camera can be preempted before its first frame or after preview starts.
    Preempted,

    /**
     * Delivers an invalid frame during startup.
     */
    InvalidFrame,

    /**
     * Leaves startup pending until its caller cancels.
     */
    Wait
};

/**
 * Stores scripted capture attempts and the active native callbacks without using a physical camera.
 */
struct CaptureScript {

    /**
     * Protects the attempt count and active callbacks shared with the test thread.
     */
    std::mutex mutex;

    /**
     * Notifies the test when a capture attempt starts.
     */
    std::condition_variable changed;

    /**
     * The sequence of native startup outcomes.
     */
    std::vector<CaptureAttempt> attempts;

    /**
     * The number of native startup attempts, including recovery attempts.
     */
    size_t starts = 0;
    std::thread::id start_thread;
    std::thread::id stop_thread;

    /**
     * The callbacks belonging to the currently open native camera.
     */
    CaptureCallbacks callbacks;
};

/**
 * Creates an independently owned, valid frame with native capture dimensions.
 */
static Frame camera_frame() {
    Frame frame;
    frame.width = 640;
    // Keep recovery scripts orientation-neutral; camera creation tests cover orientation retries.
    frame.height = 640;
    frame.timestamp_us = 1;
    frame.strides[0] = 2560;
    frame.planes[0].resize(2560 * 640);
    return frame;
}

/**
 * Executes scripted native capture outcomes and drains its asynchronous failure thread on stop.
 */
class ScriptedCamera final : public CameraCapture {

    /**
     * The script and active callbacks shared with the test.
     */
    std::shared_ptr<CaptureScript> script_;

    /**
     * The worker delivering a native startup failure.
     */
    std::thread worker_;

  public:

    /**
     * Retains the capture script for this native camera instance.
     */
    explicit ScriptedCamera(
        std::shared_ptr<CaptureScript> script
    )
        : script_(std::move(script)) {
    }

    /**
     * Drains native callbacks before releasing the camera instance.
     */
    ~ScriptedCamera() override {
        stop();
    }

    /**
     * Returns the scripted camera without accessing native devices.
     */
    std::vector<CameraDevice> devices() override {
        return {{"scripted", "Scripted camera", true}};
    }

    /**
     * Runs the next capture attempt, preserving asynchronous failure delivery when requested.
     *
     * @param[in] device The unused native camera identifier.
     * @param[in] format The unused encoding target; output frames retain native dimensions.
     * @param[in] callbacks The frame and failure receivers for this capture attempt.
     * @param[in] cancel The unused predicate; pending startup is cancelled by CameraController.
     */
    void start(
        const std::string& device,
        xmax_video_format format,
        CaptureCallbacks callbacks,
        const Cancel& cancel
    ) override {
        (void)device;
        (void)format;
        (void)cancel;
        CaptureAttempt attempt;
        size_t index;
        {
            std::lock_guard<std::mutex> lock(script_->mutex);
            index = script_->starts++;
            script_->start_thread = std::this_thread::get_id();
            attempt = script_->attempts.at(index);
            script_->callbacks = callbacks;
        }
        script_->changed.notify_all();

        const Error failure(
            XMAX_CAMERA_PERMISSION_DENIED,
            "Capture attempt " + std::to_string(index) + " rejected"
        );

        switch (attempt) {
        case CaptureAttempt::Ready:
            callbacks.frame(camera_frame());
            break;
        case CaptureAttempt::Throw:
            throw failure;
        case CaptureAttempt::AsyncFailure:
            worker_ = std::thread([callbacks, failure] { callbacks.failure(failure); });
            break;
        case CaptureAttempt::FrameThenFailure:
            callbacks.frame(camera_frame());
            callbacks.failure(failure);
            break;
        case CaptureAttempt::Preempted:
            callbacks.interrupted(Error(XMAX_CAMERA_IN_USE, "Camera capture failed (HRESULT 3222093475)"));
            break;
        case CaptureAttempt::InvalidFrame:
            callbacks.frame(Frame{});
            break;
        case CaptureAttempt::Wait:
            break;
        }
    }

    /**
     * Drains the native worker and releases the active callbacks.
     */
    void stop() noexcept override {
        if (worker_.joinable())
            worker_.join();

        {
            std::lock_guard<std::mutex> lock(script_->mutex);
            script_->callbacks = {};
            script_->stop_thread = std::this_thread::get_id();
        }
        script_->changed.notify_all();
    }
};

/**
 * Creates a realtime manager whose camera and RTC adapters require no hardware or network access.
 *
 * @param[in] script The ordered capture outcomes and active native callbacks.
 *
 * @return An independent realtime manager with the scripted camera factory.
 */
static std::unique_ptr<XmaxRealtimeManager> camera_manager(
    const std::shared_ptr<CaptureScript>& script
) {
    return std::make_unique<XmaxRealtimeManager>(
        std::make_shared<ApiService>(Config{}),
        [] { return std::make_shared<FakeRtc>(); },
        std::chrono::seconds(10),
        [script] { return std::make_unique<ScriptedCamera>(script); }
    );
}

/**
 * Checks that failed reconfiguration preserves the original error and restores usable preview.
 *
 * @param[in] attempt The failure path taken by the requested configuration.
 */
static void restores_previous_format(
    CaptureAttempt attempt
) {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Ready, attempt, CaptureAttempt::Ready};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1080, 1920, 24}, false);

    const auto expected = attempt == CaptureAttempt::InvalidFrame ? XMAX_MEDIA_ERROR
                                                                 : XMAX_CAMERA_PERMISSION_DENIED;
    expect_error(expected, [&] { manager->update_camera_format({1920, 1080, 30}); });

    const auto state = manager->state_info();
    const auto format = manager->camera_format();
    CHECK(state.event.state == XMAX_READY && state.reason == XMAX_REASON_NONE);
    CHECK(format.width == 1080 && format.height == 1920 && format.fps == 24);
    CHECK(script->starts == 3);
    const auto preview = manager->acquire_local_frame();
    CHECK(preview && preview->width == 1080 && preview->height == 1920);

    CaptureCallbacks callbacks;
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        callbacks = script->callbacks;
    }
    auto next = camera_frame();
    next.timestamp_us = 2;
    callbacks.frame(std::move(next));
    CHECK(manager->acquire_local_frame()->timestamp_us == 2);

    // A restored camera must still report runtime device failures through normal cleanup.
    callbacks.failure(Error(XMAX_CAMERA_DISCONNECTED, "Camera disconnected after recovery"));
    CHECK(manager->camera_format().width == 0);
    CHECK(manager->state_info().event.state == XMAX_IDLE);
    CHECK(manager->state_info().error.code == XMAX_CAMERA_DISCONNECTED);
    CHECK(!manager->acquire_local_frame());
}

/**
 * Checks that failed recovery releases preview and retains the requested configuration's error.
 */
static void failed_recovery_closes_preview() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Ready, CaptureAttempt::AsyncFailure, CaptureAttempt::AsyncFailure};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1080, 1920, 24}, false);

    expect_error(XMAX_CAMERA_PERMISSION_DENIED, [&] {
        manager->update_camera_format({1920, 1080, 30});
    });

    const auto state = manager->state_info();
    CHECK(state.event.state == XMAX_IDLE && state.reason == XMAX_REASON_FAILURE);
    CHECK(std::string(state.error.message) == "Capture attempt 1 rejected");
    CHECK(script->starts == 3 && manager->camera_format().width == 0);
    CHECK(!manager->acquire_local_frame());
}

/**
 * Checks that initial callback failures retain their original error and do not leave media ready.
 */
static void initial_failure_closes_preview() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::AsyncFailure};
    auto manager = camera_manager(script);

    expect_error(XMAX_CAMERA_PERMISSION_DENIED, [&] {
        manager->create_local_camera_stream("scripted", {1080, 1920, 24}, false);
    });

    CHECK(manager->state_info().event.state == XMAX_IDLE);
    CHECK(manager->camera_format().width == 0 && script->starts == 1);
    CHECK(!manager->acquire_local_frame());
}

/**
 * Checks that explicit cancellation stops reconfiguration without reopening the previous camera.
 */
static void cancelled_update_does_not_restore() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Ready, CaptureAttempt::Wait};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1080, 1920, 24}, false);

    auto update = std::async(std::launch::async, [&] {
        manager->update_camera_format({1920, 1080, 30});
    });
    bool started;
    {
        std::unique_lock<std::mutex> lock(script->mutex);
        started = script->changed.wait_for(lock, std::chrono::seconds(3), [&] {
            return script->starts == 2;
        });
    }
    manager->disconnect(true);

    CHECK(started);
    expect_error(XMAX_CANCELLED, [&] { update.get(); });
    CHECK(manager->state_info().event.state == XMAX_IDLE);
    CHECK(manager->camera_format().width == 0 && script->starts == 2);
    CHECK(!manager->acquire_local_frame());
}

static void close_releases_camera_during_remote_cleanup() {
    struct BlockingCloseHttp : FakeHttp {
        std::promise<void> entered;
        std::promise<void> release;

        HttpResponse request(const HttpRequest& input, const Cancel& cancel) override {
            if (input.method == "DELETE") {
                entered.set_value();
                release.get_future().wait_for(std::chrono::seconds(5));
            }
            return FakeHttp::request(input, cancel);
        }
    };

    auto http = std::make_shared<BlockingCloseHttp>();
    auto entered = http->entered.get_future();
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Ready};
    Config config;
    config.key = "offline-test";
    XmaxRealtimeManager manager(
        std::make_shared<ApiService>(config, http),
        [] { return std::make_shared<FakeRtc>(); },
        std::chrono::seconds(10),
        [script] { return std::make_unique<ScriptedCamera>(script); }
    );
    manager.create_local_camera_stream("scripted", {1080, 1920, 24}, false);
    manager.connect(false);
    auto disconnect = std::async(std::launch::async, [&] { manager.disconnect(false); });
    CHECK(entered.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        CHECK(script->callbacks.frame);
    }
    auto close = std::async(std::launch::async, [&] { manager.disconnect(true); });
    bool capture_released;
    {
        std::unique_lock<std::mutex> lock(script->mutex);
        capture_released = script->changed.wait_for(lock, std::chrono::seconds(2), [&] {
            return !script->callbacks.frame && script->stop_thread == script->start_thread;
        });
    }
    const auto closing = manager.state_info();
    http->release.set_value();
    disconnect.get();
    close.get();
    CHECK(capture_released && closing.event.state == XMAX_DISCONNECTING && closing.reason == XMAX_REASON_NONE);
    CHECK(manager.state_info().event.state == XMAX_IDLE);
}

static void preemption_before_first_frame_preserves_error() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Preempted, CaptureAttempt::Wait};
    auto manager = camera_manager(script);
    expect_error(XMAX_CAMERA_IN_USE, [&] {
        manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, true);
    });
    CHECK(script->starts == 1);
    manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, true);
    CaptureCallbacks callbacks;
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        callbacks = script->callbacks;
    }
    callbacks.interrupted(Error(XMAX_CAMERA_IN_USE, "Camera capture failed (HRESULT 3222093475)"));
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (manager->state_snapshot().state != XMAX_IDLE && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto state = manager->state_info();
    CHECK(state.event.state == XMAX_IDLE && state.reason == XMAX_REASON_FAILURE);
    CHECK(state.error.code == XMAX_CAMERA_IN_USE && script->starts == 2);
    CHECK(std::string(state.error.message) == "Camera capture failed (HRESULT 3222093475)");
}

static void deferred_startup_failure_runs_on_camera_worker() {
    for (auto code : {XMAX_CAMERA_IN_USE, XMAX_CAMERA_CAPTURE_FAILED}) {
        auto script = std::make_shared<CaptureScript>();
        script->attempts = {CaptureAttempt::Wait};
        auto manager = camera_manager(script);
        manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, true);
        CaptureCallbacks callbacks;
        std::thread::id capture_thread;
        {
            std::lock_guard<std::mutex> lock(script->mutex);
            callbacks = script->callbacks;
            capture_thread = script->start_thread;
        }
        const std::string message = "Camera capture failed (HRESULT 3222091524)";
        auto thread = std::make_shared<std::promise<std::thread::id>>();
        auto result = thread->get_future();
        CHECK(callbacks.defer_startup([thread, callbacks, code, message] {
            thread->set_value(std::this_thread::get_id());
            const auto& report = code == XMAX_CAMERA_IN_USE ? callbacks.interrupted : callbacks.failure;
            report(Error(code, message));
        }));
        CHECK(result.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
        CHECK(result.get() == capture_thread);
        const auto deadline = Clock::now() + std::chrono::seconds(2);
        while (manager->state_snapshot().state != XMAX_IDLE && Clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const auto state = manager->state_info();
        CHECK(state.event.state == XMAX_IDLE && state.reason == XMAX_REASON_FAILURE);
        CHECK(state.error.code == code && state.error.message == message);
        CHECK(!callbacks.defer_startup([] {}));
    }
}

static void resumes_preempted_camera_without_replacing_track() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Ready, CaptureAttempt::Throw, CaptureAttempt::Ready};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, false);
    const auto track = manager->local_stream_revision();
    const auto original = manager->acquire_local_frame(track);
    CHECK(original);
    CaptureCallbacks callbacks;
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        callbacks = script->callbacks;
    }
    callbacks.interrupted(Error(XMAX_CAMERA_IN_USE, "Camera was preempted"));

    const auto deadline = Clock::now() + std::chrono::seconds(3);
    std::shared_ptr<Frame> recovered;
    while (!(recovered = manager->acquire_local_frame(track)) && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(recovered && recovered->timestamp_us > original->timestamp_us);
    CHECK(manager->local_stream_revision() == track && manager->state_snapshot().state == XMAX_READY);
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        CHECK(script->starts == 3 && script->start_thread == script->stop_thread);
    }
}

static void camera_preview_binds_before_first_frame() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Wait};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, true);
    const auto track = manager->local_stream_revision();
    manager->complete_camera_preview(track);
    CHECK(manager->state_snapshot().state == XMAX_PREPARING);
    CHECK(!manager->acquire_local_frame(track));

    CaptureCallbacks callbacks;
    {
        std::lock_guard<std::mutex> lock(script->mutex);
        callbacks = script->callbacks;
    }
    auto frame = camera_frame();
    frame.format = XMAX_NV12;
    frame.strides[0] = frame.strides[1] = frame.width;
    frame.planes[0].assign(frame.width * frame.height, 82);
    frame.planes[1].assign(frame.width * frame.height / 2, 128);
    callbacks.frame(std::move(frame));
    CHECK(!callbacks.defer_startup([] {}));
    // Attachment is idempotent and serializes behind queued readiness work.
    manager->complete_camera_preview(track);
    CHECK(manager->state_snapshot().state == XMAX_READY);
    const auto preview = manager->acquire_local_frame(track);
    CHECK(preview && preview->format == XMAX_BGRA && preview->width == 1920 && preview->height == 1080);
}

static void missing_first_frame_reports_timeout_after_creation() {
    auto script = std::make_shared<CaptureScript>();
    script->attempts = {CaptureAttempt::Wait};
    auto manager = camera_manager(script);
    manager->create_local_camera_stream("scripted", {1920, 1080, 30}, false, false, {}, true);
    const auto track = manager->local_stream_revision();
    manager->complete_camera_preview(track);
    CHECK(manager->state_snapshot().state == XMAX_PREPARING);

    const auto deadline = Clock::now() + std::chrono::seconds(14);
    while (manager->state_snapshot().state != XMAX_IDLE && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto state = manager->state_info();
    CHECK(state.event.state == XMAX_IDLE && state.reason == XMAX_REASON_FAILURE);
    CHECK(state.error.code == XMAX_TIMEOUT && manager->local_stream_revision() != track);
}

/**
 * Runs deterministic capture recovery, runtime failure, and cancellation contracts.
 *
 * @return Zero when all recovery contracts pass; otherwise one.
 */
int main() {
    try {
        restores_previous_format(CaptureAttempt::Throw);
        restores_previous_format(CaptureAttempt::AsyncFailure);
        restores_previous_format(CaptureAttempt::FrameThenFailure);
        restores_previous_format(CaptureAttempt::InvalidFrame);
        failed_recovery_closes_preview();
        initial_failure_closes_preview();
        cancelled_update_does_not_restore();
        close_releases_camera_during_remote_cleanup();
        preemption_before_first_frame_preserves_error();
        deferred_startup_failure_runs_on_camera_worker();
        resumes_preempted_camera_without_replacing_track();
        camera_preview_binds_before_first_frame();
        missing_first_frame_reports_timeout_after_creation();
        std::cout << "Camera recovery, original errors, runtime failure, and cancellation passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
