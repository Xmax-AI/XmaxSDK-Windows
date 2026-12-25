//
//  feature_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "Foundation/Media/FrameConverter.hpp"
#include "Stream/Quality/QualityController.hpp"
#include "TestSupport.hpp"
#include <future>
#include <limits>
#include <iostream>
struct CaptureProbe {
    std::atomic<int> starts{0}, stops{0};
    bool fail = false, block = false;
    CaptureCallbacks callbacks;
    std::string device;
};
static Frame captured(int64_t timestamp) {
    Frame frame;
    frame.width = 1920;
    frame.height = 1080;
    frame.timestamp_us = timestamp;
    frame.strides[0] = frame.width * 4;
    frame.planes[0].assign(frame.strides[0] * frame.height, 42);
    return frame;
}
struct FakeCamera : CameraCapture {
    std::shared_ptr<CaptureProbe> probe;
    bool active = false;
    explicit FakeCamera(std::shared_ptr<CaptureProbe> value) : probe(std::move(value)) {}
    ~FakeCamera() override { stop(); }
    std::vector<CameraDevice> devices() override {
        return {{"one", "Camera one", true}, {"two", "Camera two", false}};
    }
    void start(const std::string& id, xmax_video_format, CaptureCallbacks callbacks,
               const Cancel& cancel) override {
        probe->device = id;
        probe->callbacks = std::move(callbacks);
        active = true;
        ++probe->starts;
        while (probe->block && !cancel())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        require(!cancel(), XMAX_CANCELLED, "Capture cancelled");
        require(!probe->fail, XMAX_MEDIA_ERROR, "Camera is unavailable");
        probe->callbacks.frame(captured(1));
    }
    void stop() noexcept override {
        if (active) {
            active = false;
            ++probe->stops;
        }
    }
};
static void camera_creation_options() {
    struct MicrophoneProbe final : FakeRtc {
        FakeMicrophoneInput& microphone;
        explicit MicrophoneProbe(FakeMicrophoneInput& input) : microphone(input) {}
        void publish(bool audio) override {
            if (audio)
                CHECK(microphone.devices.size() == 1 && !microphone.devices.front()->active);
            FakeRtc::publish(audio);
        }
    };
    FakeMicrophoneInput microphone;
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<MicrophoneProbe>(microphone);
    auto probe = std::make_shared<CaptureProbe>();
    Config config; config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; },
        std::chrono::seconds(10), [probe] { return std::make_unique<FakeCamera>(probe); },
        {}, [](const std::string&) {}, microphone.factory());
    sdk.video_mirror({sizeof(xmax_video_mirror_config), 0, 1, 0});
    sdk.create_local_camera_stream("one", {1920,1080,30}, true, true, "recording-endpoint");
    auto mirror = sdk.video_mirror();
    CHECK(mirror.local_preview == 1 && mirror.published_video == 1 && mirror.remote_view == 1);
    CHECK(http->count("POST /session") == 0);
    auto preview = sdk.acquire_local_frame();
    CHECK(preview && preview->presentation_mirrored);
    CHECK(microphone.devices.empty());
    sdk.connect();
    CHECK(microphone.devices.empty() && !rtc->audio_published && rtc->publications == 0);
    sdk.start("test", "", false, false);
    CHECK(microphone.devices.size() == 1 && microphone.devices.front()->active);
    CHECK(rtc->audio_published && microphone.devices.back()->id == "recording-endpoint" && rtc->encoding.mirrored);
    sdk.disconnect(true);
    sdk.connect();
    CHECK(sdk.state_snapshot().state == XMAX_CONNECTED && rtc->publications == 1);
    sdk.create_local_camera_stream("two", {1920,1080,30}, false, false);
    sdk.set_microphone_enabled(true);
    sdk.switch_camera("one");
    probe->callbacks.frame(captured(3));
    CHECK(sdk.state_snapshot().state == XMAX_CONNECTED && rtc->publications == 1);
    CHECK(microphone.devices.size() == 1 && !rtc->audio_published && rtc->pushes == 0);
    sdk.set_microphone_enabled(false);
    mirror = sdk.video_mirror();
    CHECK(mirror.local_preview == 0 && mirror.published_video == 0 && mirror.remote_view == 1);
    sdk.start("test", "", false, false);
    CHECK(!rtc->audio_published && microphone.devices.size() == 1 && !microphone.devices.front()->active);
    CHECK(rtc->joins == 2 && rtc->publications == 2 && http->count("POST /session") == 2);
    sdk.disconnect(true);
}
static void camera_lifecycle() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    auto capture = std::make_shared<CaptureProbe>();
    Config config;
    config.key = "test";
    FakeMicrophoneInput microphone;
    XmaxRealtimeManager sdk(
        std::make_shared<ApiService>(config, http), [rtc] { return rtc; }, std::chrono::seconds(10),
        [capture] { return std::make_unique<FakeCamera>(capture); },
        {}, [](const std::string&) {}, microphone.factory());
    sdk.create_local_camera_stream("one", {1920, 1080, 30}, true);
    CHECK(sdk.state_snapshot().state == XMAX_READY && http->calls.empty());
    CHECK(sdk.format().width == 1920 && sdk.format().height == 1080);
    auto held = sdk.acquire_local_frame();
    CHECK(held && held->planes[0][0] == 42);
    CHECK(!sdk.requesting());
    sdk.connect();
    CHECK(!rtc->audio_published && microphone.devices.empty() && rtc->joins == 1);
    CHECK(sdk.state_snapshot().state == XMAX_CONNECTED);
    sdk.start("first", "https://ref", true, false);
    CHECK(rtc->audio_published && microphone.devices.back()->active && rtc->joins == 1);
    CHECK(json::parse(rtc->messages.front())["params"]["size"] == json::array({1920, 1080}));
    const auto first_task = std::string(sdk.state_snapshot().task_id);
    capture->callbacks.frame(captured(2));
    CHECK(rtc->pushes == 1);
    sdk.volume(.6f);
    sdk.switch_camera("two");
    CHECK(capture->device == "two" && capture->starts == 2 && capture->stops == 1);
    CHECK(rtc->joins == 1 && http->count("POST /session") == 1);
    CHECK(first_task != sdk.state_snapshot().task_id && sdk.state_snapshot().state == XMAX_GENERATING);
    CHECK(sdk.volume() == .6f);
    expect_error(XMAX_INVALID_STATE, [&] { sdk.connect(); });
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    sdk.disconnect(false);
    CHECK(capture->stops == 1 && sdk.state_snapshot().state == XMAX_READY);
    CHECK(!microphone.devices.back()->active && sdk.microphone_enabled());
    capture->callbacks.frame(captured(3));
    CHECK(sdk.acquire_local_frame());
    expect_error(XMAX_INVALID_ARGUMENT, [&] { sdk.generate(nullptr); });
    sdk.start("first", "https://ref", true, false);
    CHECK(rtc->audio_published && microphone.devices.back()->active && rtc->joins == 2);
    CHECK(http->count("POST /session") == 2);
    CHECK(microphone.devices.size() == 2 && microphone.devices.back()->active);
    sdk.disconnect(true);
    CHECK(capture->stops == 2 && !sdk.acquire_local_frame());
    CHECK(held->planes[0][0] == 42);
}
static void camera_rollback_and_cancel() {
    auto http = std::make_shared<FakeHttp>();
    auto capture = std::make_shared<CaptureProbe>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(
        std::make_shared<ApiService>(config, http), [] { return std::make_shared<FakeRtc>(); },
        std::chrono::seconds(10), [capture] { return std::make_unique<FakeCamera>(capture); });
    capture->fail = true;
    expect_error(XMAX_MEDIA_ERROR, [&] { sdk.create_local_camera_stream("one", {1920, 1080, 30}, false); });
    CHECK(sdk.state_snapshot().state == XMAX_IDLE && capture->stops == 1 && http->calls.empty());
    capture->fail = false;
    capture->block = true;
    auto start = std::async(std::launch::async, [&] {
        expect_error(XMAX_CANCELLED, [&] { sdk.create_local_camera_stream("one", {1920, 1080, 30}, false); });
    });
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (capture->starts < 2 && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(capture->starts == 2);
    sdk.disconnect(true);
    start.get();
    CHECK(sdk.state_snapshot().state == XMAX_IDLE && capture->stops == 2 && http->calls.empty());
}
static void separate_connect_and_generation() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    sdk.prepare({1280, 720, 30});
    CHECK(sdk.format().width == 1280);
    sdk.prepare({1920, 1024, 30});
    sdk.connect();
    CHECK(rtc->messages_count() == 0 && sdk.state_snapshot().state == XMAX_CONNECTED);
    xmax_generation_context context{sizeof(context), "hello", "https://ref", 1};
    sdk.generate(&context);
    const auto task = std::string(sdk.state_snapshot().task_id);
    sdk.generate(nullptr);
    CHECK(task == sdk.state_snapshot().task_id);
    CHECK(http->count("POST /session") == 1 && rtc->joins == 1);
    sdk.encoding({sizeof(xmax_encoding_config), 0, 2500, XMAX_ENCODER_MAINTAIN_QUALITY});
    CHECK(rtc->encoding.maximum_bitrate == 2500 && rtc->encoding.minimum_bitrate == 0);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { sdk.encoding({sizeof(xmax_encoding_config), 500, 100, 0}); });
    sdk.encoding({sizeof(xmax_encoding_config), -1, 50, 0});
    CHECK(rtc->encoding.minimum_bitrate == 50 && rtc->encoding.maximum_bitrate == 50);
    sdk.encoding({sizeof(xmax_encoding_config), 0, 2500, XMAX_ENCODER_MAINTAIN_QUALITY});
    CHECK(rtc->encoding.maximum_bitrate == 2500);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { sdk.encoding({sizeof(xmax_encoding_config), 10000, 0, XMAX_ENCODER_AUTO}); });
    CHECK(rtc->encoding.maximum_bitrate == 2500 && rtc->encoding.minimum_bitrate == 0);
    sdk.adaptive(false);
    CHECK(!sdk.quality().adaptive_enabled);
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    expect_error(XMAX_INVALID_STATE, [&] { sdk.stop_media(); });
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    sdk.disconnect(true);
}
static void conversion() {
    Frame source;
    source.width = 4;
    source.height = 2;
    source.timestamp_us = 7;
    source.format = XMAX_NV12;
    source.strides[0] = 4;
    source.strides[1] = 4;
    source.planes[0].assign(8, 235);
    source.planes[1].assign(4, 128);
    auto rgb = bgra_frame(source);
    CHECK(rgb.planes[0][0] >= 254 && rgb.planes[0][3] == 255);
    CHECK(rgb.width == 4 && rgb.height == 2 && rgb.timestamp_us == 7);
    source.planes[1].clear();
    expect_error(XMAX_INVALID_ARGUMENT, [&] { bgra_frame(source); });
}
static void quality_policy() {
    QualityDirection policy;
    CHECK(!policy.observe(4, 1, 1));
    CHECK(!policy.observe(4, 2, 2));
    CHECK(policy.observe(4, 3, 3) == 3);
    policy.complete(3, true, 3);
    CHECK(!policy.observe(4, 4, 4));
    CHECK(!policy.observe(4, 5, 5));
    CHECK(!policy.observe(4, 6, 6));
    for (int t = 7; t < 11; ++t)
        CHECK(!policy.observe(1, t, t));
    CHECK(policy.observe(1, 11, 11) == 2);
    policy.complete(2, true, 11);
    CHECK(!policy.observe(4, 15, 15));
    CHECK(!policy.observe(4, 16, 16));
    CHECK(policy.observe(4, 17, 17) == 3);
    policy.complete(3, true, 17);
    for (int t = 21; t <= 27; ++t)
        CHECK(!policy.observe(1, t, t));
    CHECK(!policy.observe(1, 28, 40)); // stale sample
    CHECK(!policy.observe(4, 28, 40)); // duplicate sample
    CHECK(quality_format({1920, 1024, 30}, 2, true).width == 1680);
    CHECK(quality_format({1920, 1024, 30}, 2, false).width == 1680);
    auto rtc = std::make_shared<FakeRtc>();
    StreamController stream([rtc] { return rtc; });
    const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 1024, 30});
    stream.allocate();
    stream.initialize_engine();
    const auto cancel = [] { return false; };
    stream.join({"a", "r", "u", "t", "b"}, {}, cancel);
    stream.publish(video_settings, false);
    stream.start("p", "", false, true, cancel);
    double stamp = std::chrono::duration<double>(Clock::now().time_since_epoch()).count() - .1;
    CHECK(stream.observe_quality(1, 4, stamp, cancel).empty());
    CHECK(stream.observe_quality(1, 4, stamp + .001, cancel).empty());
    auto events = stream.observe_quality(1, 4, stamp + .002, cancel);
    CHECK(events.size() == 1 && events[0].quality == 3);
    CHECK(stream.quality().downlink_level == 3);
    CHECK(json::parse(rtc->messages.back())["event"] == "change_target_size");
    stream.adaptive(false);
    CHECK(stream.observe_quality(0, 4, stamp + .003, cancel).empty());
}
static void playback_subscription_failure() {
    struct Probe : FakeRtc {
        bool reject = true;
        void observe_remote_media(bool enabled) override {
            require(!enabled || !reject, XMAX_RTC_ERROR, "PCM observation failed");
            FakeRtc::observe_remote_media(enabled);
        }
    };
    auto rtc = std::make_shared<Probe>();
    Config config;
    config.key = "test";
    auto api = std::make_shared<ApiService>(config, std::make_shared<FakeHttp>());
    XmaxRealtimeManager sdk(api, [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    sdk.volume(.25f);
    expect_error(XMAX_RTC_ERROR, [&] { sdk.start("test", "", false, false); });
    CHECK(rtc->remote_volume == 0 && rtc->leaves == 1 && sdk.volume() == .25f);
    rtc->reject = false;
    sdk.start("test", "", false, false);
    CHECK(rtc->observing_media && rtc->remote_volume == 0 && sdk.volume() == .25f);
    sdk.disconnect(true);
}

static void playback_policy_before_join() {
    struct Probe : FakeRtc {
        void join_room(const RtcRoomJoinConfiguration& connection,
                  RtcEventListener callbacks, const Cancel& cancel) override {
            CHECK(remote_volume == 0);
            FakeRtc::join_room(connection, std::move(callbacks), cancel);
        }
    };
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<Probe>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    sdk.volume(.25f);
    sdk.connect();
    CHECK(sdk.volume() == .25f);
    sdk.disconnect(true);
}

/**
 * Checks that playback volume completes while RTC join remains blocked.
 */
static void playback_volume_during_startup() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    rtc->block_join = true;

    auto startup = std::async(std::launch::async, [&] { sdk.start("test", "", false, false); });
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!rtc->joins && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool joining = rtc->joins != 0;
    if (!joining) {
        rtc->block_join = false;
        startup.get();
        CHECK(joining);
    }

    std::promise<void> submitted;
    auto volume = std::async(std::launch::async, [&] {
        submitted.set_value();
        sdk.volume(.75f);
        return sdk.volume();
    });
    submitted.get_future().wait();
    const auto pending = volume.wait_for(std::chrono::seconds(1));
    rtc->block_join = false;
    startup.get();
    const auto retained = volume.get();

    CHECK(pending == std::future_status::ready && retained == .75f);
    CHECK(sdk.volume() == .75f && rtc->remote_volume == 0);
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    xmax_event event{};
    while (sdk.poll(event))
        CHECK(event.type != XMAX_EVENT_ERROR);
    sdk.disconnect(true);
}

/**
 * Checks that result-frame waiting does not block reading or changing playback volume.
 */
static void playback_volume_during_first_frame_wait() {
    /**
     * An adapter whose first generated frame is released explicitly by the test.
     */
    struct Probe : FakeRtc {
        /**
         * Whether result-frame delivery remains suspended.
         */
        std::atomic<bool> held{true};

        /**
         * Whether generation has reached the result-frame wait.
         */
        std::atomic<bool> waiting{false};

        /**
         * Waits for explicit release while preserving cancellation and keepalive behavior.
         *
         * @param[in] cancel The operation cancellation predicate.
         * @param[in] keepalive The room and server maintenance callback.
         */
        void subscribe_remote_video(
            const Cancel& cancel, Clock::time_point deadline
        ) override {
            waiting = true;
            while (held && !cancel()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            FakeRtc::subscribe_remote_video(cancel, deadline);
        }
    };
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<Probe>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    auto startup = std::async(std::launch::async, [&] { sdk.start("test", "", false, false); });
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!rtc->waiting && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool waiting = rtc->waiting;
    auto volume = std::async(std::launch::async, [&] {
        sdk.volume(.4f);
        return sdk.volume();
    });
    const auto completed = volume.wait_for(std::chrono::seconds(1));
    rtc->held = false;
    startup.get();
    const auto retained = volume.get();

    CHECK(waiting && completed == std::future_status::ready && retained == .4f);
    CHECK(sdk.volume() == .4f && rtc->remote_volume == 0);
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    sdk.disconnect(true);
}

/**
 * Checks that room teardown cannot block monitor updates or unmute either RTC adapter.
 */
static void playback_volume_during_room_release() {
    /**
     * An adapter whose callback drain is released explicitly by the test.
     */
    struct Probe : FakeRtc {
        /**
         * Whether room shutdown has entered callback draining.
         */
        std::atomic<bool> draining{false};

        /**
         * Whether callback draining remains suspended.
         */
        std::atomic<bool> held{true};

        /**
         * The number of volume configurations received by this adapter.
         */
        std::atomic<int> volume_calls{0};

        /**
         * Records a playback configuration.
         *
         * @param[in] value The normalized playback volume.
         */
        void set_remote_audio_volume(
            float value
        ) override {
            ++volume_calls;
            FakeRtc::set_remote_audio_volume(value);
        }

        /**
         * Blocks callback draining until explicitly released.
         */
        void leave_room() noexcept override {
            draining = true;
            while (held)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            FakeRtc::leave_room();
        }
    };
    auto first = std::make_shared<Probe>();
    auto second = std::make_shared<FakeRtc>();
    int allocations = 0;
    Config config;
    config.key = "test";
    auto api = std::make_shared<ApiService>(config, std::make_shared<FakeHttp>());
    XmaxRealtimeManager sdk(api, [&]() -> std::shared_ptr<RtcManaging> { return allocations++ == 0 ? first : second; });
    sdk.volume(.25f);
    sdk.prepare({1920, 1024, 30});
    sdk.connect();
    const auto previous_calls = first->volume_calls.load();
    auto stop = std::async(std::launch::async, [&] { sdk.disconnect(false); });
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!first->draining && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool draining = first->draining;
    auto volume = std::async(std::launch::async, [&] {
        sdk.volume(.55f);
        return sdk.volume();
    });
    const auto completed = volume.wait_for(std::chrono::seconds(1));
    first->held = false;
    stop.get();
    const auto retained = volume.get();

    CHECK(draining && completed == std::future_status::ready && retained == .55f);
    CHECK(previous_calls == 1 && first->volume_calls == previous_calls && first->remote_volume == 0);
    sdk.connect();
    CHECK(second->remote_volume == 0 && sdk.volume() == .55f);
    sdk.volume(.8f);
    CHECK(sdk.volume() == .8f && second->remote_volume == 0 && first->volume_calls == previous_calls);
    sdk.disconnect(true);
}

/**
 * Only local monitoring changes during a session. Native volume failures cannot affect it.
 */
static void playback_volume_failure_preserves_generation() {
    /**
     * A native playback adapter that can reject volume updates.
     */
    struct Probe : FakeRtc {
        /**
         * Whether native volume updates should fail.
         */
        bool reject = false;

        /**
         * Applies playback volume unless the native adapter is configured to reject it.
         *
         * @param[in] value The normalized playback volume.
         */
        void set_remote_audio_volume(
            float value
        ) override {
            require(!reject, XMAX_RTC_ERROR, "Native volume update rejected");
            FakeRtc::set_remote_audio_volume(value);
        }
    };
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<Probe>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    sdk.start("test", "", false, false);
    sdk.volume(.25f);

    for (const auto invalid : {-.1f, 1.1f, std::numeric_limits<float>::quiet_NaN()})
        expect_error(XMAX_INVALID_ARGUMENT, [&] { sdk.volume(invalid); });
    CHECK(sdk.volume() == .25f && rtc->remote_volume == 0);
    rtc->reject = true;
    sdk.volume(.75f);
    CHECK(sdk.volume() == .75f && rtc->remote_volume == 0);
    CHECK(sdk.state_snapshot().state == XMAX_GENERATING);
    sdk.volume(0);
    CHECK(sdk.volume() == 0 && rtc->remote_volume == 0);
    sdk.volume(1);
    CHECK(sdk.volume() == 1 && rtc->remote_volume == 0);
    sdk.disconnect(true);
}
static void long_signaling_keepalive() {
    struct DroppedHeartbeat : FakeRtc {
        std::atomic<int> heartbeat_attempts{0};
        std::atomic<bool> waiting_for_result{false}, release_result{false};
        void send_room_message(const std::string& value) override {
            if (json::parse(value).value("event", "") == "heartbeat" && ++heartbeat_attempts == 1)
                throw Error(XMAX_RTC_ERROR, "First room heartbeat was dropped");
            FakeRtc::send_room_message(value);
        }
        void subscribe_remote_video(const Cancel& cancel, Clock::time_point deadline) override {
            waiting_for_result = true;
            while (!release_result && !cancel())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            FakeRtc::subscribe_remote_video(cancel, deadline);
        }
    };
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<DroppedHeartbeat>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(
        std::make_shared<ApiService>(config, http), [rtc] { return rtc; }, std::chrono::milliseconds(100));
    sdk.prepare({1920, 1024, 30});
    auto startup = std::async(std::launch::async, [&] { sdk.start(std::string(50000, 'p'), "", false, false); });
    auto independent_deadline = Clock::now() + std::chrono::seconds(5);
    while (!rtc->waiting_for_result && Clock::now() < independent_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const int previous_attempts = rtc->heartbeat_attempts;
    independent_deadline = Clock::now() + std::chrono::seconds(2);
    while (rtc->heartbeat_attempts <= previous_attempts && Clock::now() < independent_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool independent = rtc->waiting_for_result && rtc->heartbeat_attempts > previous_attempts &&
        http->count("PUT /session/session-1/heartbeat") == 0;
    rtc->release_result = true;
    startup.get();
    CHECK(independent);
    const auto heartbeat_deadline = Clock::now() + std::chrono::seconds(2);
    while ((http->count("PUT /session/session-1/heartbeat") == 0 || rtc->heartbeat_attempts < 2) &&
           Clock::now() < heartbeat_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(http->count("PUT /session/session-1/heartbeat") >= 1);
    bool room_heartbeat = false;
    {
        std::lock_guard<std::mutex> lock(rtc->mutex);
        for (const auto& packet : rtc->messages)
            if (json::parse(packet).value("event", "") == "heartbeat")
                room_heartbeat = true;
    }
    CHECK(room_heartbeat && sdk.state_snapshot().state == XMAX_GENERATING);
    sdk.disconnect(true);
}
/**
 * Each branch must reach the other before it can complete, independently of CPU speed.
 */
struct ParallelStartup final : FakeHttp, FakeRtc {
    std::promise<void> initializing;
    std::promise<void> requesting;
    bool fail_engine = false;
    bool cancel_request = false;
    std::atomic<bool> cancelled{false};

    void initialize_engine(const std::string& app_id) override {
        CHECK(app_id == agora_app_id);
        CHECK(publications == 0);
        FakeRtc::initialize_engine(app_id);
        initializing.set_value();
        CHECK(requesting.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready);
        if (fail_engine)
            throw Error(XMAX_RTC_ERROR, "Engine initialization failed");
    }

    HttpResponse request(const HttpRequest& input, const Cancel& cancel) override {
        if (input.method == "POST" && input.url.find("/session") != std::string::npos) {
            requesting.set_value();
            CHECK(initializing.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready);
            CHECK(joins == 0);
            cancelled = cancel_request;
        }
        return FakeHttp::request(input, cancel);
    }
};

static void parallel_connection_rollback() {
    for (auto expected : {XMAX_SESSION_ERROR, XMAX_RTC_ERROR, XMAX_CANCELLED}) {
        auto probe = std::make_shared<ParallelStartup>();
        probe->fail_engine = expected == XMAX_RTC_ERROR;
        probe->malformed = expected == XMAX_SESSION_ERROR;
        probe->cancel_request = expected == XMAX_CANCELLED;
        Config config;
        config.key = "test";
        XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, probe), [probe] { return probe; });
        sdk.prepare({1920, 1024, 30});
        expect_error(expected, [&] { sdk.connect([&] { return probe->cancelled.load(); }); });
        CHECK(probe->joins == 0 && probe->leaves == 1);
        CHECK(probe->count("DELETE /session/session-1") == 1);
        CHECK(sdk.state_snapshot().state == XMAX_READY);
    }
}

static void generation_startup_deadline() {
    using namespace std::chrono_literals;
    struct Probe final : FakeRtc {
        Clock::time_point initialized;
        Clock::time_point deadline;
        int subscriptions = 0;

        void initialize_engine(
            const std::string& app_id
        ) override {
            initialized = Clock::now();
            FakeRtc::initialize_engine(app_id);
        }

        void subscribe_remote_video(
            const Cancel& cancel,
            Clock::time_point limit
        ) override {
            deadline = limit;
            ++subscriptions;
            FakeRtc::subscribe_remote_video(cancel, limit);
        }
    };
    for (bool preconnected : {false, true}) {
        auto rtc = std::make_shared<Probe>();
        auto http = std::make_shared<FakeHttp>();
        Config config;
        config.key = "test";
        XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
        sdk.prepare({1920, 1024, 30});
        if (preconnected)
            sdk.connect();
        const auto before = Clock::now();
        sdk.start("first", "", false, false);
        CHECK(rtc->deadline >= before + 30s);
        CHECK(rtc->deadline <= (preconnected ? Clock::now() : rtc->initialized) + 30s);

        xmax_event_info info{};
        while (sdk.poll(info)) {}
        sdk.start("second", "", false, false);
        sdk.update("third", "", false);
        CHECK(rtc->subscriptions == 1);
        while (sdk.poll(info))
            CHECK(info.event.type != XMAX_EVENT_TIMING);
        sdk.disconnect(true);
    }
}

static void publication_timing() {
    auto rtc = std::make_shared<ParallelStartup>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager sdk(std::make_shared<ApiService>(config, rtc), [rtc] { return rtc; });
    sdk.prepare({1920, 1024, 30});
    sdk.start("test", "", false, false);
    xmax_event_info info{};
    std::vector<xmax_realtime_timing> reports;
    while (sdk.poll(info))
        if (info.event.type == XMAX_EVENT_TIMING)
            reports.push_back(info.timing);
    const double xmax_realtime_timing::*stages[]{
        &xmax_realtime_timing::local_stream_preparation_ms,
        &xmax_realtime_timing::rtc_initialization_ms,
        &xmax_realtime_timing::session_ms,
        &xmax_realtime_timing::rtc_join_ms,
        &xmax_realtime_timing::publish_ms,
        &xmax_realtime_timing::start_signal_submission_ms,
        &xmax_realtime_timing::remote_stream_wait_ms,
        &xmax_realtime_timing::first_frame_ms
    };
    CHECK(reports.size() == std::size(stages) + 1);
    for (size_t i = 0; i < reports.size(); ++i) {
        for (size_t j = 0; j < std::size(stages); ++j) {
            const auto value = reports[i].*stages[j];
            CHECK(j < i ? value >= 0 && value == reports.back().*stages[j] : value == -1);
        }
    }
    for (size_t i = 0; i + 1 < reports.size(); ++i)
        CHECK(reports[i].total_ms == -1);
    const auto& result = reports.back();
    CHECK(result.session_ms >= 0 && result.rtc_initialization_ms >= 0 && result.rtc_join_ms >= 0);
    CHECK(result.local_stream_preparation_ms >= 0 && result.publish_ms >= 0);
    CHECK(result.start_signal_submission_ms >= 0 && result.remote_stream_wait_ms >= 0);
    CHECK(result.first_frame_ms >= 0 && result.total_ms >= 0);
    const auto sum = result.session_ms + result.rtc_initialization_ms + result.local_stream_preparation_ms +
                     result.rtc_join_ms + result.publish_ms + result.start_signal_submission_ms +
                     result.remote_stream_wait_ms + result.first_frame_ms;
    CHECK(sum - std::min(result.session_ms, result.rtc_initialization_ms) <= result.total_ms + 0.001);
    if (rtc->callbacks.published)
        rtc->callbacks.published();
    sdk.state_snapshot();
    while (sdk.poll(info))
        CHECK(info.event.type != XMAX_EVENT_TIMING);
    sdk.disconnect(true);
}

static void async_exception_boundary() {
    std::atomic<int> failures{0};
    XmaxRealtimeLifecycleManager coordinator([&](Error error) {
                                        CHECK(error.code == XMAX_INTERNAL_ERROR);
                                        ++failures;
                                    });
    coordinator.enqueue([] { throw std::runtime_error("Internal asynchronous failure"); });
    coordinator.sync([&] { CHECK(failures == 1); });
    expect_error(XMAX_INVALID_STATE,
                 [&] { coordinator.sync([] { throw Error(XMAX_INVALID_STATE, "Caller error"); }); });
    coordinator.sync([&] { CHECK(failures == 1); });
}
int main() {
    int failures = 0;
    for (auto test : std::vector<std::pair<const char*, void (*)()>>{
             {"camera creation options", camera_creation_options},
             {"SDK camera lifecycle", camera_lifecycle},
             {"camera rollback and cancellation", camera_rollback_and_cancel},
             {"separate connection and generation", separate_connect_and_generation},
             {"CPU conversion and contain", conversion},
             {"adaptive quality policy", quality_policy},
             {"async exception containment", async_exception_boundary},
             {"parallel engine and session rollback", parallel_connection_rollback},
             {"shared generation startup deadline", generation_startup_deadline},
             {"actual publication timing and stale callback isolation", publication_timing},
             {"dual keepalive during long signaling", long_signaling_keepalive},
             {"playback policy applied before subscription", playback_policy_before_join},
             {"playback volume independent of startup", playback_volume_during_startup},
             {"playback volume independent of result-frame waits", playback_volume_during_first_frame_wait},
             {"playback volume independent of RTC callback draining", playback_volume_during_room_release},
             {"playback subscription failure and reconnect", playback_subscription_failure},
             {"playback volume failure preserves generation", playback_volume_failure_preserves_generation}}) {
        try {
            test.second();
            std::cout << "PASS " << test.first << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cerr << "FAIL " << test.first << ": " << e.what() << '\n';
        }
    }
    return failures ? 1 : 0;
}
