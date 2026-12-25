//
//  realtime_extensions_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "CAPI/RealtimeHandle.hpp"
#include "Render/Video/RemoteMediaFrameDispatcher.hpp"
#include "Render/Video/RemoteAudioTimeline.hpp"
#include "TestSupport.hpp"
#include <xmax/xmax.hpp>
#include <condition_variable>
#include <future>
#include <iostream>
#include <map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace std::chrono_literals;

static std::shared_ptr<ApiService> api(std::shared_ptr<Http> http = std::make_shared<FakeHttp>()) {
    Config config;
    config.key = "test";
    return std::make_shared<ApiService>(config, std::move(http));
}

template <class F> static void eventually(F condition) {
    const auto deadline = Clock::now() + 5s;
    while (!condition()) {
        CHECK(Clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

struct MemoryPreferences : PreferenceStore {
    std::map<std::string, std::string> values;
    std::optional<std::string> read(const std::string& key) noexcept override {
        const auto found = values.find(key);
        return found == values.end() ? std::nullopt : std::optional<std::string>(found->second);
    }
    void write(const std::string& key, const std::string& value) noexcept override { values[key] = value; }
};

static Frame video(int64_t time = 1000000, uint32_t width = 4, uint32_t height = 4) {
    Frame result;
    result.width = width;
    result.height = height;
    result.timestamp_us = time;
    result.strides[0] = size_t(width) * 4;
    result.planes[0].assign(size_t(width) * height * 4, 0x41);
    return result;
}

static AudioFrame audio(int64_t time = 1000, uint32_t rate = 48000, uint32_t samples = 480) {
    AudioFrame result;
    result.render_time_ms = time;
    result.sample_rate = rate;
    result.channels = 1;
    result.samples_per_channel = samples;
    result.data.assign(size_t(samples) * 2, 0x31);
    return result;
}

static void disabled_quality() {
    auto preferences = std::make_shared<MemoryPreferences>();
    auto history = std::make_shared<QualityHistory>("x2.1", preferences);
    history->write(4, false);
    history->write(5, true);
    auto rtc = std::make_shared<FakeRtc>();
    XmaxRealtimeManager manager(api(), [rtc] { return rtc; }, 10s, make_camera_capture, history);
    manager.adaptive(false);
    manager.prepare({640, 480, 30});
    manager.start("first", "", false, false);
    CHECK(!manager.quality().adaptive_enabled);
    CHECK(manager.quality().uplink_level == 1 && manager.quality().downlink_level == 1);
    manager.quality_level(0, 3);
    manager.quality_level(1, 2);
    CHECK(manager.quality().uplink_level == 3 && manager.quality().downlink_level == 2);
    CHECK(history->read(false) == 4 && history->read(true) == 5);
    manager.disconnect(false);
    manager.start("next", "", false, false);
    CHECK(manager.quality().uplink_level == 1 && manager.quality().downlink_level == 1);
    manager.disconnect(false);
    manager.adaptive(true);
    manager.start("next", "", false, false);
    CHECK(manager.quality().uplink_level == 4 && manager.quality().downlink_level == 5);
}

struct WaitingRtc : FakeRtc {
    std::atomic<int> waits{0};
    void subscribe_remote_video(const Cancel& cancel, Clock::time_point) override {
        if (++waits != 1) {
            display_result();
            return;
        }
        const auto deadline = Clock::now() + 5s;
        while (!cancel() && Clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
        }
        throw Error(XMAX_CANCELLED, "Generation cancelled");
    }
};

static xmax_generation_context context(const char* prompt) {
    return {sizeof(xmax_generation_context), prompt, nullptr, 0};
}

/**
 * Checks both public start paths against the actual room messages for each service environment.
 */
static void generation_safety_check() {
    for (auto environment : {XMAX_ENVIRONMENT_CHINA, XMAX_ENVIRONMENT_GLOBAL}) {
        for (auto safety : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
            Config config;
            config.key = "test";
            config.environment = environment;
            auto service = std::make_shared<ApiService>(config, std::make_shared<FakeHttp>());
            auto rtc = std::make_shared<FakeRtc>();
            auto* native = new xmax_realtime_impl(
                std::make_unique<XmaxRealtimeManager>(service, [rtc] { return rtc; })
            );
            xmax::realtime controller(native);
            controller.prepare({640, 480, 30});
            const auto local = controller.local_stream();
            const xmax::realtime_context initial{"initial", std::nullopt};
            const bool expected = safety.value_or(environment == XMAX_ENVIRONMENT_CHINA);
            uint64_t revision = 0;
            CHECK(xmax_realtime_start_generation(
                native, 0, nullptr, 0, 2, &revision, 0, nullptr, nullptr
            ) == XMAX_INVALID_ARGUMENT);
            if (safety) {
                controller.start_generation(local, initial, !expected, safety);
            } else {
                controller.connect();
                controller.start_generation(local, initial);
            }
            controller.start_generation(std::nullopt, true, !expected);
            std::lock_guard lock(rtc->mutex);
            const auto start = json::parse(rtc->messages.front());
            const auto update = json::parse(rtc->messages.back());
            CHECK(start["event"] == "start" && start["params"]["health_check"] == expected);
            CHECK(start["params"]["face_replace"] == (safety.has_value() && !expected));
            CHECK(!start["params"].contains("safetyCheck"));
            CHECK(update["event"] == "change_condition" && update["uid"] == start["uid"]);
            CHECK(update["params"]["prompt"] == "initial" && update["params"]["face_replace"] == true);
            CHECK(!update["params"].contains("health_check") && !update["params"].contains("safetyCheck"));
        }
    }
}

/**
 * Keeps the connection's media binding until a cancelled task invalidates it.
 */
static void generation_replacement() {
    auto rtc = std::make_shared<WaitingRtc>();
    auto http = std::make_shared<FakeHttp>();
    XmaxRealtimeManager manager(api(http), [rtc] { return rtc; });
    manager.prepare({640, 480, 30});
    manager.local_media_listener([](auto) {});
    manager.connect();
    CHECK(rtc->callbacks.local_revision() == 0);
    auto old = std::async(std::launch::async, [&] {
        const auto value = context("old conditions");
        expect_error(XMAX_CANCELLED, [&] { manager.generate(&value); });
    });
    eventually([&] { return rtc->waits == 1; });
    const auto connected = rtc->callbacks.local_revision();
    CHECK(connected != 0);
    const auto value = context("latest conditions");
    manager.generate(&value);
    CHECK(old.wait_for(5s) == std::future_status::ready);
    old.get();
    CHECK(manager.state_snapshot().state == XMAX_GENERATING);
    CHECK(rtc->joins == 1 && rtc->leaves == 0 && rtc->waits == 2);
    const auto replacement = rtc->callbacks.local_revision();
    CHECK(replacement != 0 && replacement != connected);
    CHECK(http->count("POST /session") == 1);
    auto pixels = video(1000000, 640, 480);
    auto input = pixels.view();
    // Request replacement must not cancel the connection's publication callback.
    manager.push(input);
    CHECK(rtc->pushes == 1);
    manager.generate(nullptr);
    std::lock_guard<std::mutex> lock(rtc->mutex);
    CHECK(rtc->messages.back().find("latest conditions") != std::string::npos);
    CHECK(rtc->messages.back().find("old conditions") == std::string::npos);
}

static void replacement_during_connect() {
    auto first = std::make_shared<FakeRtc>();
    first->block_join = true;
    auto second = std::make_shared<FakeRtc>();
    std::atomic<int> created{0};
    auto http = std::make_shared<FakeHttp>();
    XmaxRealtimeManager manager(api(http), [&]() -> std::shared_ptr<RtcManaging> {
        return ++created == 1 ? first : second;
    });
    manager.prepare({640, 480, 30});
    auto old = std::async(std::launch::async, [&] {
        expect_error(XMAX_CANCELLED, [&] { manager.start("old", "", false, false); });
    });
    eventually([&] { return first->joins == 1; });
    manager.start("latest", "", false, false);
    CHECK(old.wait_for(5s) == std::future_status::ready);
    old.get();
    CHECK(created == 2 && first->leaves == 1 && second->joins == 1);
    CHECK(http->count("DELETE /session/session-1") == 1);
    CHECK(manager.state_snapshot().state == XMAX_GENERATING);
}

static void room_entry_without_media() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    auto* native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(http), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.connect();
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::connected);
    CHECK(rtc->joins == 1 && rtc->publications == 0 && !rtc->observing_media);
    CHECK(!rtc->audio_published && !native->session->quality().uplink_level);
    controller.disconnect();
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::idle);
    CHECK(http->count("DELETE /session/session-1") == 1);

    controller.connect();
    const xmax::realtime_context conditions{"first", {}};
    const auto reject_update = [&] {
        try {
            controller.start_generation(conditions);
            CHECK(false);
        } catch (const xmax::error& error) {
            CHECK(error.code() == XMAX_INVALID_STATE);
        }
        CHECK(rtc->publications == 0 && rtc->pushes == 0);
        CHECK(controller.state().connection_state == xmax::realtime_connection_state::connected);
    };
    reject_update();
    auto sink = controller.bind_external({640, 480, 30});
    sink.push(video(10000, 640, 480).view());
    CHECK(controller.acquire_local_frame());
    reject_update();

    const auto remote = controller.start_generation(controller.local_stream(), conditions);
    CHECK(!remote.is_local() && rtc->joins == 2 && rtc->publications == 1);
    sink.push(video(50000, 640, 480).view());
    CHECK(rtc->pushes == 1);
    controller.start_generation(xmax::realtime_context{"update", {}});
    CHECK(rtc->publications == 1 && rtc->joins == 2 && http->count("POST /session") == 2);
    controller.close();
}

static void scoped_connect_and_cleanup_contract() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    auto* native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(http), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.prepare({640, 480, 30});
    const auto local = controller.local_stream();
    std::atomic<bool> cancelled{false};
    const auto cancel = [](void* value) -> int32_t {
        return static_cast<std::atomic<bool>*>(value)->load();
    };
    rtc->block_join = true;
    auto pending = std::async(std::launch::async, [&]() -> xmax_result {
        try {
            controller.connect(cancel, &cancelled);
            return XMAX_OK;
        } catch (const xmax::error& failure) {
            return failure.code();
        }
    });
    bool read_while_connecting = false;
    std::future<xmax::realtime_state> state;
    try {
        eventually([&] { return rtc->joins == 1; });
        state = std::async(std::launch::async, [&] { return controller.state(); });
        read_while_connecting = state.wait_for(2s) == std::future_status::ready;
    } catch (...) { cancelled = true; throw; }
    cancelled = true;
    CHECK(pending.get() == XMAX_CANCELLED);
    CHECK(read_while_connecting && state.get().connection_state == xmax::realtime_connection_state::connecting);
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::ready);
    CHECK(rtc->leaves == 1);

    rtc->block_join = false;
    controller.connect();
    CHECK(rtc->publications == 0 && rtc->joins == 2);
    CHECK(controller.state().session_id == "session-1");
    const auto remote = controller.start_generation(local, xmax::realtime_context{u8"\u200b prompt\u3000", u8"\u00a0\r\n"});
    {
        std::lock_guard<std::mutex> lock(rtc->mutex);
        const auto params = json::parse(rtc->messages.back())["params"];
        CHECK(!remote.is_local() && rtc->publications == 1);
        CHECK(params["prompt"] == "prompt" && !params.contains("ref_image_path"));
    }
    http->close_failure = true;
    controller.disconnect(xmax::realtime_stop_reason::orientation_changed);
    const auto disconnected = controller.state();
    CHECK(disconnected.connection_state == xmax::realtime_connection_state::ready);
    CHECK(disconnected.reason && std::get<xmax::realtime_stop_reason>(*disconnected.reason) ==
          xmax::realtime_stop_reason::orientation_changed);
    controller.disconnect();
    const auto repeated = controller.state();
    CHECK(repeated.reason && std::get<xmax::realtime_stop_reason>(*repeated.reason) ==
          xmax::realtime_stop_reason::orientation_changed);
    CHECK(rtc->leaves == 2);
    controller.connect();
    xmax_error_info detail{};
    detail.api_code = 42;
    detail.http_status = 403;
    controller.disconnect(xmax::realtime_reason{xmax::error(XMAX_API_ERROR, "Caller stopped", detail)});
    const auto failed = controller.state();
    CHECK(failed.reason && std::holds_alternative<xmax::error>(*failed.reason));
    const auto& reason = std::get<xmax::error>(*failed.reason);
    CHECK(reason.code() == XMAX_API_ERROR && reason.api_code() == 42 && reason.http_status() == 403);
    CHECK(std::string(reason.what()) == "Caller stopped");
    controller.close();
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::idle);
}

static void explicit_disconnect_cancels_request() {
    auto rtc = std::make_shared<WaitingRtc>();
    XmaxRealtimeManager manager(api(), [rtc] { return rtc; });
    manager.prepare({640, 480, 30});
    manager.connect();
    auto pending = std::async(std::launch::async, [&] {
        const auto value = context("pending");
        expect_error(XMAX_CANCELLED, [&] { manager.generate(&value); });
    });
    eventually([&] { return rtc->waits == 1; });
    manager.disconnect(false);
    CHECK(pending.wait_for(5s) == std::future_status::ready);
    pending.get();
    CHECK(manager.state_snapshot().state == XMAX_READY);
    CHECK(rtc->joins == 1 && rtc->leaves == 1);
}

static void source_preview_revision() {
    ExternalVideoController source;
    source.prepare({4, 4, 30}, 1);
    int delivered = 0;
    source.preview([&](Frame) { ++delivered; }, 2);
    // A late old-source submit must not be routed through the replacement preview callback.
    source.push({}, 1);
    CHECK(delivered == 0);
    source.prepare({4, 4, 30}, 2);
    auto pixels = video();
    source.push(pixels.view(), 2);
    CHECK(delivered == 1);
}

struct FailingCamera : CameraCapture {
    std::vector<CameraDevice> devices() override { return {}; }
    void start(const std::string&, xmax_video_format, CaptureCallbacks callbacks, const Cancel&) override {
        callbacks.failure(Error(XMAX_MEDIA_ERROR, "native capture failure"));
    }
    void stop() noexcept override {}
};

static void camera_startup_failure_contract() {
    XmaxRealtimeManager manager(api(), [] { return std::make_shared<FakeRtc>(); }, 10s,
        [] { return std::make_unique<FailingCamera>(); });
    expect_error(XMAX_MEDIA_ERROR, [&] { manager.create_local_camera_stream("", {1080, 1920, 30}, false); });
    const auto state = manager.state_info();
    CHECK(state.event.state == XMAX_IDLE && state.error.code == XMAX_MEDIA_ERROR);
    CHECK(std::string(state.error.message).find("native capture failure") != std::string::npos);
}

static void external_source_failures() {
    auto rtc = std::make_shared<WaitingRtc>();
    XmaxRealtimeManager manager(api(), [rtc] { return rtc; });
    const auto stale = manager.prepare({640, 480, 30});
    const auto active = manager.prepare({640, 480, 30});
    CHECK(active != stale);
    manager.push({}, stale);
    manager.external_failure(stale, Error(XMAX_MEDIA_ERROR, "stale capture"));
    CHECK(manager.state_info().reason == XMAX_REASON_NONE);
    manager.connect();
    CHECK(!manager.requesting(stale) && manager.requesting(active));
    auto pending = std::async(std::launch::async, [&] {
        const auto value = context("waiting for capture");
        expect_error(XMAX_MEDIA_ERROR, [&] { manager.generate(&value); });
    });
    eventually([&] { return rtc->waits == 1; });
    manager.external_failure(active, Error(XMAX_MEDIA_ERROR, "capture disconnected", 1234, 503));
    manager.external_failure(active, Error(XMAX_MEDIA_ERROR, "duplicate"));
    CHECK(pending.wait_for(5s) == std::future_status::ready);
    pending.get();
    eventually([&] { return manager.state_info().event.state == XMAX_IDLE; });
    const auto state = manager.state_info();
    CHECK(state.event.state == XMAX_IDLE && state.reason == XMAX_REASON_FAILURE);
    CHECK(state.error.code == XMAX_MEDIA_ERROR && state.error.api_code == 1234 && state.error.http_status == 503);
    int failures = 0;
    xmax_event_info event{};
    eventually([&] {
        while (manager.poll(event))
            if (event.event.type == XMAX_EVENT_ERROR && event.event.code == XMAX_MEDIA_ERROR)
                ++failures;
        return failures != 0;
    });
    CHECK(failures == 1 && !manager.requesting(active));
    const auto latest = manager.prepare({640, 480, 30});
    CHECK(latest != active);
    manager.push({}, active);
    manager.external_failure(active, Error(XMAX_MEDIA_ERROR, "late capture failure"));
    CHECK(manager.state_info().event.state == XMAX_READY);
    CHECK(manager.state_info().reason == XMAX_REASON_NONE);
}

struct CollectedFrames {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::shared_ptr<const RemoteMediaFrame>> values;
    void add(std::shared_ptr<const RemoteMediaFrame> value) {
        std::lock_guard<std::mutex> lock(mutex);
        values.push_back(std::move(value));
        changed.notify_all();
    }
    std::vector<std::shared_ptr<const RemoteMediaFrame>> wait(size_t count) {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(changed.wait_for(lock, 5s, [&] { return values.size() >= count; }));
        return values;
    }
};

static long double seconds(xmax_media_time value) {
    CHECK(value.timescale > 0);
    return static_cast<long double>(value.value) / value.timescale;
}

static void audio_sample_timeline() {
    RemoteAudioTimeline timeline;
    xmax_media_time time{};
    bool discontinuous = false;
    auto packet = audio(1000, 44100, 1);
    for (int i = 0; i < 1000; ++i) {
        CHECK(timeline.resolve(packet, time, discontinuous));
        CHECK(discontinuous == (i == 0));
        CHECK(time.value == int64_t(1000) * 44100 + int64_t(i) * 1000);
        CHECK(time.timescale == 44100000);
    }
    packet.render_time_ms = 1200;
    CHECK(timeline.resolve(packet, time, discontinuous) && discontinuous);
    CHECK(time.value == int64_t(1200) * 44100);
    packet.data.pop_back();
    CHECK(!timeline.resolve(packet, time, discontinuous));
    packet = audio(1201, 48000, 480);
    CHECK(timeline.resolve(packet, time, discontinuous) && discontinuous);
    packet.render_time_ms = 0;
    CHECK(!timeline.resolve(packet, time, discontinuous));
    packet.render_time_ms = std::numeric_limits<int64_t>::max();
    CHECK(!timeline.resolve(packet, time, discontinuous));
}

static void shared_media_timeline() {
    CollectedFrames collected;
    RemoteMediaFrameDispatcher dispatcher;
    dispatcher.listener([&](auto frame) { collected.add(std::move(frame)); });
    dispatcher.bind(10);
    dispatcher.audio(audio(), 10);
    dispatcher.video(std::make_shared<Frame>(video()), 10);
    dispatcher.audio(audio(), 10); // Native callbacks may batch with repeated render times.
    dispatcher.audio(audio(1020), 10);
    auto values = collected.wait(4);
    CHECK(values[0]->type == XMAX_MEDIA_AUDIO && values[1]->type == XMAX_MEDIA_VIDEO);
    CHECK(values[0]->stream_id == values[1]->stream_id && values[0]->stream_id != 0);
    CHECK(values[0]->discontinuous && values[1]->discontinuous);
    CHECK(!values[2]->discontinuous && !values[3]->discontinuous);
    CHECK(seconds(values[0]->presentation_time) == seconds(values[1]->presentation_time));
    CHECK(std::fabs(seconds(values[2]->presentation_time) - 1.01L) < 0.0000001L);
    CHECK(std::fabs(seconds(values[3]->presentation_time) - 1.02L) < 0.0000001L);
    CHECK(seconds(values[0]->duration) == 0.01L && values[1]->duration.timescale == 0);
    const auto pcm = values[0]->view();
    CHECK(pcm.audio.data_size == 960 && pcm.audio.data[0] == 0x31 && pcm.video.width == 0);
    const auto pixels = values[1]->view();
    CHECK(pixels.video.planes[0][0] == 0x41 && pixels.audio.data == nullptr);

    dispatcher.video(std::make_shared<Frame>(video(1030000)), 10);
    dispatcher.video(std::make_shared<Frame>(video(1040000, 6)), 10);
    dispatcher.video(std::make_shared<Frame>(video(1040000, 6)), 10);
    dispatcher.audio(audio(2000), 10);
    dispatcher.audio({}, 10);
    dispatcher.audio(audio(2010), 10);
    values = collected.wait(9);
    CHECK(!values[4]->discontinuous);
    CHECK(values[5]->discontinuous && values[6]->discontinuous);
    CHECK(values[7]->discontinuous && values[8]->discontinuous);
    CHECK(seconds(values[7]->presentation_time) == 2.0L);

    dispatcher.bind(11);
    dispatcher.audio(audio(3000), 10);
    dispatcher.video(std::make_shared<Frame>(video()), 10);
    dispatcher.audio(audio(3000), 11);
    values = collected.wait(10);
    CHECK(values.size() == 10 && values[9]->stream_id != values[0]->stream_id);
    CHECK(values[9]->discontinuous);
    const auto current_stream = values[9]->stream_id;
    dispatcher.listener({});
    dispatcher.listener([&](auto frame) { collected.add(std::move(frame)); });
    dispatcher.audio(audio(3010), 11);
    values = collected.wait(11);
    CHECK(values[10]->stream_id == current_stream && values[10]->discontinuous);
    dispatcher.unbind(12);
    dispatcher.bind(11); // A stale bind must not reactivate a stopped result.
    dispatcher.audio(audio(3020), 11);
    dispatcher.bind(13);
    dispatcher.audio(audio(3030), 13);
    values = collected.wait(12);
    CHECK(values.size() == 12 && values[11]->stream_id != current_stream);
}

static void shared_scheduled_delivery() {
    CollectedFrames scheduled;
    std::promise<void> entered, resume;
    auto gate = resume.get_future().share();
    RemoteMediaFrameDispatcher dispatcher;
    dispatcher.listener([&](auto) {
        entered.set_value();
        gate.wait_for(3s);
    });
    dispatcher.listener([&](auto frame) { scheduled.add(std::move(frame)); }, XMAX_MEDIA_DELIVERY_PLAYBACK);
    dispatcher.bind(1);
    auto pixels = std::make_shared<Frame>(video());
    dispatcher.video(pixels, 1);
    CHECK(entered.get_future().wait_for(3s) == std::future_status::ready);
    // An occupied Immediate callback cannot block the playback clock or the preview.
    auto frames = scheduled.wait(1);
    resume.set_value();
    CHECK(frames[0]->video == pixels && dispatcher.player().take_video() == pixels);
    CHECK(frames[0]->discontinuous);
    dispatcher.listener({});
    CHECK(dispatcher.has_listener());

    // The next frame is not due until long after this binding is replaced.
    dispatcher.video(std::make_shared<Frame>(video(1900000)), 1);
    dispatcher.unbind(2);
    dispatcher.bind(3);
    dispatcher.audio(audio(), 1);
    dispatcher.video(pixels, 1);
    dispatcher.audio(audio(0), 3); // Missing RTC timestamp, host fallback, no device or view.
    frames = scheduled.wait(2);
    CHECK(!dispatcher.player().take_video());
    CHECK(frames[1]->type == XMAX_MEDIA_AUDIO && frames[1]->discontinuous);
    CHECK(frames[1]->stream_id != frames[0]->stream_id && frames[1]->audio.channels == 2);
    CHECK(frames[1]->audio.data[480] != 0 && frames[1]->audio.data[481] != 0);
    dispatcher.listener({}, XMAX_MEDIA_DELIVERY_PLAYBACK);
    CHECK(!dispatcher.has_listener());
}

static void stalled_playback_callback() {
    CollectedFrames collected;
    std::promise<void> entered, release;
    auto gate = release.get_future().share();
    RemoteMediaFrameDispatcher dispatcher;
    bool first = true;
    dispatcher.listener([&](auto frame) {
        if (std::exchange(first, false)) {
            entered.set_value();
            gate.wait_for(3s);
        }
        collected.add(std::move(frame));
    }, XMAX_MEDIA_DELIVERY_PLAYBACK);
    dispatcher.bind(1);
    dispatcher.audio(audio(1000), 1);
    dispatcher.audio(audio(1010), 1);
    CHECK(entered.get_future().wait_for(3s) == std::future_status::ready);
    std::this_thread::sleep_for(180ms); // No more arrivals to evict the backlog.
    release.set_value();
    dispatcher.audio(audio(1300), 1);
    const auto frames = collected.wait(2);
    CHECK(frames[1]->presentation_time.value - frames[0]->presentation_time.value >= 200000);
    CHECK(frames[1]->discontinuous);
}

static void bounded_media_queue(bool byte_limit) {
    CollectedFrames collected;
    std::promise<void> entered, release;
    auto gate = release.get_future().share();
    RemoteMediaFrameDispatcher dispatcher(byte_limit ? 256 : 2, byte_limit ? 1920 : 32 * 1024 * 1024);
    dispatcher.listener([&](auto frame) {
        if (frame->audio.render_time_ms == 1000) {
            entered.set_value();
            CHECK(gate.wait_for(5s) == std::future_status::ready);
        }
        collected.add(std::move(frame));
    });
    dispatcher.bind(1);
    dispatcher.audio(audio(1000), 1);
    CHECK(entered.get_future().wait_for(5s) == std::future_status::ready);
    dispatcher.audio(audio(1010), 1);
    dispatcher.audio(audio(1020), 1); // Exceeds the limit including the in-flight first packet.
    release.set_value();
    auto values = collected.wait(2);
    CHECK(values.size() == 2);
    dispatcher.audio(audio(1030), 1);
    values = collected.wait(3);
    CHECK(values[2]->discontinuous);
    CHECK(std::fabs(seconds(values[2]->presentation_time) - 1.03L) < 0.0000001L);
    CHECK(!values[1]->discontinuous);
}

static void listener_replacement_and_reentrancy() {
    CollectedFrames collected;
    std::promise<void> entered, release;
    auto gate = release.get_future().share();
    auto life = std::make_shared<int>(1);
    std::weak_ptr<int> weak = life;
    std::atomic<int> old_calls{0};
    RemoteMediaFrameDispatcher dispatcher;
    dispatcher.listener([&, life](auto) {
        ++old_calls;
        entered.set_value();
        CHECK(gate.wait_for(5s) == std::future_status::ready);
    });
    life.reset();
    dispatcher.bind(1);
    dispatcher.audio(audio(), 1);
    CHECK(entered.get_future().wait_for(5s) == std::future_status::ready);
    dispatcher.audio(audio(1010), 1);
    dispatcher.listener([&](auto frame) {
        dispatcher.listener({}); // Removing the listener from its own callback must not deadlock.
        collected.add(std::move(frame));
    });
    CHECK(!weak.expired());
    dispatcher.audio(audio(1020), 1);
    release.set_value();
    const auto values = collected.wait(1);
    CHECK(old_calls == 1 && values[0]->discontinuous);
    CHECK(!dispatcher.has_listener());
    eventually([&] { return weak.expired(); });
}

/**
 * Checks shared external delivery while retaining direct-call and source-bound error contracts.
 */
static void external_video_entry_contracts() {
    auto http = std::make_shared<FakeHttp>();
    auto rtc = std::make_shared<FakeRtc>();
    XmaxRealtimeManager manager(api(http), [rtc] { return rtc; });
    const auto original = manager.prepare({4, 4, 30});
    auto pixels = video(1);

    CHECK(manager.requesting() && manager.requesting(original));
    manager.push(pixels.view());
    auto direct = manager.acquire_local_frame();
    CHECK(direct && direct->timestamp_us == 1 && direct->planes[0] == pixels.planes[0]);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { manager.push(pixels.view()); });
    CHECK(manager.requesting() && manager.state_info().event.state == XMAX_READY);

    manager.push(pixels.view(), original);
    CHECK(!manager.acquire_local_frame()); // Source-bound duplicate timestamps are ignored.
    pixels.timestamp_us = 2;
    manager.push(pixels.view(), original);
    auto bound = manager.acquire_local_frame();
    CHECK(bound && bound->timestamp_us == 2 && bound->planes[0] == direct->planes[0]);

    const auto replacement = manager.prepare({4, 4, 30});
    CHECK(manager.requesting() && !manager.requesting(original) && manager.requesting(replacement));
    manager.push({}, original);
    CHECK(!manager.acquire_local_frame() && manager.requesting(replacement));
    pixels.timestamp_us = 3;
    auto invalid = pixels.view();
    invalid.planes[0] = nullptr;
    expect_error(XMAX_INVALID_ARGUMENT, [&] { manager.push(invalid); });
    CHECK(manager.requesting(replacement) && manager.state_info().event.state == XMAX_READY);
    manager.push(invalid, replacement);
    CHECK(!manager.requesting() && !manager.requesting(replacement));
    eventually([&] { return manager.state_info().event.state == XMAX_IDLE; });
    CHECK(manager.state_info().reason == XMAX_REASON_FAILURE);
}

static void public_options_and_external_sink() {
    xmax::client client("");
    xmax::RealtimeConfiguration settings;
    settings.is_adaptive_quality_enabled = false;
    auto controller = client.create_realtime(settings);
    CHECK(!controller.quality().adaptive_enabled);
    auto original = controller.bind_external({640, 480, 30});
    auto latest = controller.bind_external({640, 480, 30});
    CHECK(!original.requesting() && latest.requesting() && original.format().width == 640);
    original.push({});
    original.report_error(XMAX_MEDIA_ERROR, "old source");
    CHECK(!controller.state().reason);
    auto pixels = video(1, 640, 480);
    latest.push(pixels.view());
    CHECK(controller.acquire_local_frame());
    latest.report_error(XMAX_MEDIA_ERROR, "current source", 47, 503);
    eventually([&] { return controller.state().connection_state == xmax::realtime_connection_state::idle; });
    const auto state = controller.state();
    CHECK(state.connection_state == xmax::realtime_connection_state::idle && state.reason);
    const auto& failure = std::get<xmax::error>(*state.reason);
    CHECK(failure.api_code() == 47 && failure.http_status() == 503);

    const xmax_realtime_options invalid{sizeof(invalid), "x2.1", 2};
    xmax_realtime missing = reinterpret_cast<xmax_realtime>(1);
    CHECK(xmax_realtime_create_with_options(client.get(), &invalid, &missing) == XMAX_INVALID_ARGUMENT);
    CHECK(missing == nullptr);
    const xmax_realtime_config legacy{sizeof(legacy), "x2.1"};
    CHECK(xmax_realtime_create_with_config(client.get(), &legacy, &missing) == XMAX_OK);
    xmax::realtime compatibility(missing);
    CHECK(compatibility.quality().adaptive_enabled);

    xmax::external_frame_sink expired;
    {
        auto temporary = client.create_realtime();
        expired = temporary.bind_external({640, 480, 30});
    }
    CHECK(!expired.requesting());
    expired.push({});
    expired.report_error(XMAX_MEDIA_ERROR, "controller already destroyed");
    CHECK(expired.format().height == 480);
}

/**
 * Rejects malformed camera creation options before opening a physical device.
 */
static void public_camera_creation_validation() {
    xmax::client client("");
    auto controller = client.create_realtime();
    xmax_local_camera_options options{};
    options.struct_size = sizeof(options);
    options.mirror = 2;
    CHECK(xmax_realtime_create_local_camera_stream(controller.get(), &options) == XMAX_INVALID_ARGUMENT);
    options.mirror = 0;
    options.microphone = 3;
    CHECK(xmax_realtime_create_local_camera_stream(controller.get(), &options) == XMAX_INVALID_ARGUMENT);
    options.microphone = XMAX_MICROPHONE_DEVICE;
    CHECK(xmax_realtime_create_local_camera_stream(controller.get(), &options) == XMAX_INVALID_ARGUMENT);
    options.microphone = XMAX_MICROPHONE_DISABLED;
    options.microphone_device_id = "unexpected-endpoint";
    CHECK(xmax_realtime_create_local_camera_stream(controller.get(), &options) == XMAX_INVALID_ARGUMENT);
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::idle);
}

static void destruction_with_inflight_source_reference() {
    auto rtc = std::make_shared<FakeRtc>();
    auto* native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    auto in_flight = native->session;
    xmax_external_frame_sink raw_sink = nullptr;
    const xmax_video_format format{4, 4, 30};
    CHECK(xmax_realtime_bind_external_video(native, &format, &raw_sink) == XMAX_OK);
    xmax::external_frame_sink sink(raw_sink);
    CHECK(xmax_realtime_connect(native, 0) == XMAX_OK && sink.requesting());
    xmax_realtime_destroy(native);
    CHECK(rtc->leaves == 1 && !sink.requesting());
    sink.push({});
    sink.report_error(XMAX_MEDIA_ERROR, "late source failure after handle destruction");
    // The temporary call reference may delay allocation release, but never RTC or worker cleanup.
    in_flight.reset();
    CHECK(!sink.requesting());
}

struct MediaProbe {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<xmax::media_frame> frames;
    std::atomic<int> released{0};
    std::atomic<bool> release_reentry_ok{false};
    void add(xmax::media_frame frame) {
        std::lock_guard<std::mutex> lock(mutex);
        frames.push_back(std::move(frame));
        changed.notify_all();
    }
    void wait(size_t count) {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(changed.wait_for(lock, 5s, [&] { return frames.size() >= count; }));
    }
};

struct MediaContext {
    std::shared_ptr<MediaProbe> probe;
    xmax_realtime controller;
};

static void XMAX_CALL media_callback(void* context, xmax_media_frame borrowed) {
    auto& value = *static_cast<MediaContext*>(context);
    xmax_media_frame_view view{};
    view.struct_size = sizeof(view);
    CHECK(xmax_media_frame_get_view(borrowed, &view) == XMAX_OK);
    xmax_event_info state{};
    state.struct_size = sizeof(state);
    // Application callbacks execute outside the lifecycle and native RTC threads.
    CHECK(xmax_realtime_get_state_info(value.controller, &state) == XMAX_OK);
    xmax_media_frame retained = nullptr;
    CHECK(xmax_media_frame_retain(borrowed, &retained) == XMAX_OK);
    value.probe->add(xmax::media_frame(retained));
}

static void XMAX_CALL release_media_context(void* context) {
    auto* value = static_cast<MediaContext*>(context);
    xmax_event_info state{};
    state.struct_size = sizeof(state);
    value->probe->release_reentry_ok = xmax_realtime_get_state_info(value->controller, &state) == XMAX_OK;
    ++value->probe->released;
    delete value;
}

/**
 * Verifies task identity, input ownership, and callback replacement across the native API.
 */
static void generation_frame_listeners() {
    /** Emulates the native acceptance boundary and the server echoing the submitted marking. */
    struct SubmissionRtc : FakeRtc {
        /** Reserves a number even when the native transport rejects the frame. */
        void submit(
            const Frame& source,
            bool accepted
        ) {
            const auto revision = callbacks.local_revision();
            const auto payload = video_frames_.next();
            if (!accepted)
                return;
            callbacks.submitted(source, revision, payload);
            if (payload.size) {
                auto result = video(source.timestamp_us);
                video_frames_.read_result(result, payload.bytes.data(), payload.size);
                callbacks.frame(std::move(result));
            }
        }
    };
    auto rtc = std::make_shared<SubmissionRtc>();
    auto* native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.remote_video_beauty(std::nullopt);
    auto local = std::make_shared<MediaProbe>();
    auto remote = std::make_shared<MediaProbe>();
    controller.local_media_listener([local](xmax::media_frame frame) { local->add(std::move(frame)); });
    controller.prepare({640, 480, 30});
    controller.connect();
    CHECK(rtc->callbacks.local_revision() == 0);
    rtc->submit(video(), true);
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    const auto connected = rtc->callbacks.local_revision();
    CHECK(connected != 0);
    controller.remote_media_listener([remote](xmax::media_frame frame) { remote->add(std::move(frame)); });
    const auto task = controller.state().task_id;
    auto source = video();
    rtc->submit(source, true);
    source.planes[0][0] = 0;
    local->wait(1);
    remote->wait(1);
    rtc->submit(video(1033333), false);
    auto planar = video(1066666);
    planar.format = XMAX_I420;
    planar.strides[0] = 4;
    planar.strides[1] = planar.strides[2] = 2;
    planar.planes[0].assign(16, 100);
    planar.planes[1].assign(4, 128);
    planar.planes[2].assign(4, 128);
    rtc->submit(planar, true);
    local->wait(2);
    remote->wait(2);

    const auto stale = rtc->callbacks.local_revision();
    controller.local_media_listener({});
    CHECK(!rtc->callbacks.local_revision());
    auto replacement = std::make_shared<MediaProbe>();
    controller.local_media_listener([replacement](xmax::media_frame frame) { replacement->add(std::move(frame)); });
    rtc->callbacks.local_video(source, stale, "task-old", 123);
    rtc->submit(video(1100000), true);
    replacement->wait(1);
    controller.close();
    CHECK(local->frames.size() == 2 && replacement->frames.size() == 1);
    CHECK(*replacement->frames[0].view().frame_id == 3);
    for (auto& probe : {local, remote}) {
        const auto first = probe->frames.at(0).view();
        const auto next = probe->frames.at(1).view();
        CHECK(first.task_id && first.task_id == task && first.frame_id && *first.frame_id == 0);
        CHECK(next.task_id && next.task_id == task && next.frame_id && *next.frame_id == 2);
        CHECK(first.video.planes[0][0] == 0x41 && next.video.pixel_format == XMAX_BGRA);
        CHECK(first.stream_id == next.stream_id && first.is_discontinuous);
    }

    // A caller built against the original v2 view must never receive writes past its final video field.
    xmax_media_frame_view previous{};
    previous.struct_size = offsetof(xmax_media_frame_view, task_id);
    previous.task_id = "unchanged";
    CHECK(xmax_media_frame_get_view(local->frames.at(0).get(), &previous) == XMAX_OK);
    CHECK(previous.struct_size == offsetof(xmax_media_frame_view, task_id));
    CHECK(std::string(previous.task_id) == "unchanged" && previous.video.width == 4);
}

static void local_playback_bridge() {
    auto rtc = std::make_shared<FakeRtc>();
    auto native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.remote_video_beauty(std::nullopt);
    controller.volume(.8f);
    controller.prepare({640, 480, 30});
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    CHECK(rtc->observing_media && rtc->remote_volume == 0 && controller.volume() == .8f);
    rtc->callbacks.frame(video());
    controller.volume(0);
    eventually([&] {
        auto frame = native->session->acquire_frame();
        return frame && frame->timestamp_us == 1000000;
    });
    controller.volume(1);
    CHECK(rtc->remote_volume == 0);
    controller.disconnect();
    CHECK(!native->session->acquire_frame());
}

static void playback_bridge() {
    auto rtc = std::make_shared<FakeRtc>();
    auto native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.remote_video_beauty(std::nullopt);
    auto immediate = std::make_shared<MediaProbe>();
    auto playback = std::make_shared<MediaProbe>();
    controller.prepare({640, 480, 30});
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    controller.remote_media_listener([immediate](xmax::media_frame frame) { immediate->add(std::move(frame)); });
    controller.remote_media_listener(XMAX_MEDIA_DELIVERY_PLAYBACK,
        [playback](xmax::media_frame frame) { playback->add(std::move(frame)); });
    controller.remote_playback_offset(-20);
    controller.volume(0);
    const auto start = Clock::now();
    rtc->callbacks.audio(audio());
    auto result = video();
    result.metadata = {"task-playback", 19};
    rtc->callbacks.frame(std::move(result));
    immediate->wait(2);
    controller.remote_media_listener({});
    CHECK(rtc->observing_media);
    for (int i = 1; i < 30; ++i) rtc->callbacks.audio(audio(0));
    playback->wait(2);
    eventually([&] {
        std::lock_guard lock(playback->mutex);
        bool audible = false, visible = false;
        for (auto& packet : playback->frames) {
            const auto value = packet.view();
            CHECK(value.stream_id == immediate->frames.front().view().stream_id);
            CHECK(value.presentation_time.timescale == 1000000);
            if (value.type == XMAX_MEDIA_VIDEO) {
                visible = value.video.planes[0][0] == 0x41;
                CHECK(value.task_id && std::string(value.task_id) == "task-playback");
                CHECK(value.frame_id && *value.frame_id == 19);
            }
            else {
                CHECK(!value.task_id && !value.frame_id);
                CHECK(value.audio.channels == 2);
                for (size_t i = 0; i < value.audio.samples_per_channel * 4; ++i)
                    audible |= value.audio.data[i] != 0;
            }
        }
        return audible && visible;
    });
    CHECK(Clock::now() - start >= 80ms);
    auto preview = native->session->acquire_frame();
    CHECK(preview && preview->timestamp_us == 1000000);
    CHECK(!native->session->acquire_frame());
    controller.remote_media_listener(XMAX_MEDIA_DELIVERY_PLAYBACK, {});
    CHECK(rtc->observing_media);
    controller.disconnect();
    CHECK(!native->session->acquire_frame());
    controller.close();
}

static void public_media_bridge() {
    auto rtc = std::make_shared<FakeRtc>();
    auto probe = std::make_shared<MediaProbe>();
    auto native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    controller.remote_video_beauty(std::nullopt); // This fixture verifies lossless raw transport.
    auto* context = new MediaContext{probe, native};
    const xmax_remote_media_listener listener{sizeof(listener), media_callback, context, release_media_context};
    controller.prepare({640, 480, 30});
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    CHECK(xmax_realtime_set_remote_media_frame_listener(native, &listener) == XMAX_OK);
    CHECK(rtc->observing_media && rtc->remote_volume == 0);
    auto pcm = audio();
    rtc->callbacks.audio(pcm);
    pcm.data[0] = 0x7f;
    rtc->callbacks.frame(video());
    probe->wait(2);
    {
        std::lock_guard<std::mutex> lock(probe->mutex);
        const auto first = probe->frames[0].view();
        const auto second = probe->frames[1].view();
        CHECK(first.audio.data[0] == 0x31 && second.video.planes[0][0] == 0x41);
        CHECK(first.stream_id == second.stream_id);
    }

    // Failed registration keeps the old listener and leaves the new context caller-owned.
    auto rejected_probe = std::make_shared<MediaProbe>();
    auto* rejected = new MediaContext{rejected_probe, native};
    const xmax_remote_media_listener replacement{sizeof(replacement), nullptr, rejected, release_media_context};
    CHECK(xmax_realtime_set_remote_media_frame_listener(native, &replacement) == XMAX_INVALID_ARGUMENT);
    CHECK(rejected_probe->released == 0 && probe->released == 0);
    delete rejected;
    rtc->callbacks.audio(audio(1010));
    probe->wait(3);

    const auto previous = rtc->callbacks;
    controller.disconnect();
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"again", {}});
    probe->wait(4);
    previous.audio(audio(2000));
    previous.frame(video(2000000));
    rtc->callbacks.audio(audio(2000));
    probe->wait(5);
    {
        std::lock_guard<std::mutex> lock(probe->mutex);
        CHECK(probe->frames.size() == 5);
        CHECK(probe->frames[3].view().stream_id != probe->frames[0].view().stream_id);
        CHECK(probe->frames[3].view().is_discontinuous);
    }

    auto cpp_probe = std::make_shared<MediaProbe>();
    controller.remote_media_listener([cpp_probe](xmax::media_frame frame) {
        cpp_probe->add(std::move(frame));
    });
    eventually([&] { return probe->released == 1; });
    CHECK(probe->release_reentry_ok);
    rtc->callbacks.audio(audio(2010));
    cpp_probe->wait(1);
    {
        std::lock_guard<std::mutex> lock(cpp_probe->mutex);
        auto retained = cpp_probe->frames[0].retain();
        CHECK(retained.view().audio.data[0] == 0x31);
        CHECK(retained.view().is_discontinuous);
    }
    controller.remote_media_listener({});
    CHECK(rtc->observing_media && rtc->remote_volume == 0);
    controller.close();
    controller = xmax::realtime();
    // Retained packets remain usable after their realtime controller has been destroyed.
    CHECK(probe->frames[0].view().audio.data[0] == 0x31);
}

static xmax_external_audio_frame pcm_view(const std::vector<int16_t>& data, uint32_t rate, uint32_t channels, int64_t time) {
    return {sizeof(xmax_external_audio_frame), XMAX_AUDIO_PCM16, rate, channels,
            uint32_t(data.size() / channels), time, data.data(), data.size() * sizeof(int16_t)};
}

static void external_pcm_conversion() {
    ExternalAudioConverter converter;
    std::vector<ExternalAudioPacket> output;
    const auto receive = [&](const ExternalAudioPacket& value) { output.push_back(value); };
    std::vector<int16_t> samples(160, 12345);
    for (int i = 0; i < 6; ++i)
        converter.append(pcm_view(samples, 48000, 1, 1000000 + int64_t(i) * 160 * 1000000 / 48000), receive);
    CHECK(output.size() == 2 && output[0].timestamp_us == 1000000 && output[1].timestamp_us == 1010000);
    CHECK(output[0].samples == std::vector<int16_t>(480, 12345));
    converter.append(pcm_view(samples, 48000, 1, 1000000), receive);
    CHECK(output.size() == 2); // Overlapping source PCM cannot be replayed.
    converter.append(pcm_view(samples, 48000, 1, -1), receive);
    CHECK(output.size() == 2);
    samples.assign(480, 23456);
    converter.append(pcm_view(samples, 48000, 1, 2000000), receive);
    CHECK(output.size() == 3 && output.back().timestamp_us == 2000000);
    CHECK(output.back().samples == samples); // A timestamp gap contains no synthesized silence.
    expect_error(XMAX_MEDIA_ERROR, [&] { converter.append(pcm_view(samples, 44100, 1, 2010000), receive); });
    auto malformed = pcm_view(samples, 48000, 1, 2010000);
    --malformed.data_size;
    expect_error(XMAX_MEDIA_ERROR, [&] { converter.append(malformed, receive); });

    ExternalAudioConverter resampled;
    output.clear();
    std::vector<int16_t> source(4410, 8192);
    for (int i = 0; i < 10; ++i)
        resampled.append(pcm_view(source, 44100, 1, i * 100000), receive);
    CHECK(output.size() == 99); // The streaming filter retains its final lookahead, not a full packet queue.
    for (size_t i = 0; i < output.size(); ++i) {
        CHECK(output[i].timestamp_us == int64_t(i) * 10000);
        for (const auto sample : output[i].samples)
            CHECK(std::abs(sample - 8192) <= 1);
    }

    ExternalAudioConverter antialias;
    output.clear();
    source.resize(9600);
    for (size_t i = 0; i < source.size(); ++i)
        source[i] = int16_t(20000 * std::sin(2 * 3.141592653589793 * 30000 * i / 96000));
    antialias.append(pcm_view(source, 96000, 1, 0), receive);
    CHECK(output.size() == 9);
    double energy = 0;
    for (const auto sample : output[4].samples)
        energy += double(sample) * sample;
    CHECK(std::sqrt(energy / 480) < 200); // Frequencies above the new Nyquist limit must not alias into speech.

    ExternalAudioConverter floats;
    output.clear();
    std::vector<float> stereo(960);
    for (size_t i = 0; i < stereo.size(); i += 2) {
        stereo[i] = .5f;
        stereo[i + 1] = -.5f;
    }
    xmax_external_audio_frame frame{sizeof(frame), XMAX_AUDIO_FLOAT32, 48000, 2, 480, 0,
                                    stereo.data(), stereo.size() * sizeof(float)};
    floats.append(frame, receive);
    CHECK(output.size() == 1 && output[0].samples == std::vector<int16_t>(480, 0));
    stereo[0] = std::numeric_limits<float>::quiet_NaN();
    frame.timestamp_us = 10000;
    expect_error(XMAX_MEDIA_ERROR, [&] { floats.append(frame, receive); });

    // Planar 32-bit PCM should mix the corresponding samples across channels and handle large buffers.
    ExternalAudioConverter planar;
    output.clear();
    constexpr uint32_t count = 48480;
    std::vector<int32_t> planes(size_t(count) * 2, 1073741824);
    std::fill(planes.begin() + count, planes.end(), -536870912);
    const xmax_external_audio_frame planes_frame{sizeof(planes_frame), XMAX_AUDIO_PCM32_PLANAR,
        48000, 2, count, 0, planes.data(), planes.size() * sizeof(int32_t)};
    planar.append(planes_frame, receive);
    CHECK(output.size() == 101);
    for (size_t i = 0; i < output.size(); ++i) {
        CHECK(output[i].timestamp_us == int64_t(i) * 10000);
        CHECK(output[i].samples == std::vector<int16_t>(480, 4096));
    }
}

static void external_audio_public_bridge() {
    auto rtc = std::make_shared<FakeRtc>();
    xmax::realtime controller(new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; })));
    const xmax_external_media_config config{sizeof(config), {640, 480, 30}, 1};
    auto sink = controller.bind_external_media(config);
    CHECK(sink.requesting() && controller.requesting_frames()); // Binding accepts disconnected preview.
    const xmax_external_media_config invalid{sizeof(invalid), {2, 2, 30}, 1};
    xmax_external_frame_sink rejected = reinterpret_cast<xmax_external_frame_sink>(1);
    CHECK(xmax_realtime_bind_external_media(controller.get(), &invalid, &rejected) == XMAX_INVALID_ARGUMENT);
    CHECK(rejected == nullptr && sink.requesting()); // Rejected configuration must preserve a usable source.
    sink.push(video(0, 640, 480).view());
    CHECK(controller.acquire_local_frame());
    sink.push(video(0, 640, 480).view());
    sink.push(video(-1, 640, 480).view());
    CHECK(!controller.acquire_local_frame() && sink.requesting());
    std::vector<int16_t> samples(480, 1111);
    sink.push_audio(pcm_view(samples, 48000, 1, 0));
    CHECK(rtc->audio_packets.empty());
    CHECK(xmax_realtime_connect(controller.get(), 1) == XMAX_OK);
    CHECK(!rtc->audio_published && rtc->audio_packets.empty());
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    CHECK(rtc->audio_published && rtc->audio_packets.empty());
    sink.push_audio(pcm_view(samples, 48000, 1, 10000));
    CHECK(rtc->audio_packets.size() == 1 && rtc->audio_packets[0].timestamp_us == 10000);
    controller.disconnect();
    CHECK(sink.requesting());
    sink.push_audio(pcm_view(samples, 48000, 1, 20000));
    CHECK(rtc->audio_packets.size() == 1);
    CHECK(xmax_realtime_connect(controller.get(), 0) == XMAX_OK);
    controller.start_generation(controller.local_stream(), xmax::realtime_context{"test", {}});
    CHECK(rtc->audio_packets.size() == 1);
    sink.push_audio(pcm_view(samples, 48000, 1, 30000));
    CHECK(rtc->audio_packets.size() == 2 && rtc->audio_packets.back().timestamp_us == 30000);
    auto malformed = pcm_view(samples, 44100, 1, 40000);
    CHECK(xmax_external_frame_sink_push_audio_frame(sink.get(), &malformed) == XMAX_OK);
    CHECK(!sink.requesting());
    eventually([&] { return controller.state().connection_state == xmax::realtime_connection_state::idle; });
    CHECK(std::holds_alternative<xmax::error>(*controller.state().reason));
    auto replacement = controller.bind_external_media(config);
    CHECK(replacement.requesting() && !sink.requesting());
    sink.push_audio({});
    auto silent = controller.bind_external({640, 480, 30});
    silent.push_audio({}); // Sources without audio ignore submissions without starting the microphone.
    CHECK(!replacement.requesting() && silent.requesting());
    auto bad_frame = video(1, 4, 4);
    auto bad_pixels = bad_frame.view();
    CHECK(xmax_external_frame_sink_push_video_frame(silent.get(), &bad_pixels) == XMAX_OK);
    CHECK(!silent.requesting());
    eventually([&] { return controller.state().connection_state == xmax::realtime_connection_state::idle; });
    controller.close();
    CHECK(!silent.requesting());
}

static void full_video_statistics() {
    auto rtc = std::make_shared<FakeRtc>();
    auto* native = new xmax_realtime_impl(std::make_unique<XmaxRealtimeManager>(api(), [rtc] { return rtc; }));
    xmax::realtime controller(native);
    CHECK(!controller.video_statistics(0).available && controller.video_statistics(0).capture_fps == -1);
    CHECK(!controller.video_statistics(1).available && controller.video_statistics(1).render_fps == -1);
    auto sink = controller.bind_external({640, 480, 30});
    controller.connect();
    xmax_video_statistics value{};
    value.struct_size = sizeof(value);
    value.available = 1;
    value.direction = 0;
    value.capture_fps = 30;
    value.encode_fps = 24;
    value.send_fps = 22;
    rtc->callbacks.statistics(value);
    CHECK(controller.video_statistics(0).capture_fps == 30);
    CHECK(controller.video_statistics(0).encode_fps == 24 && controller.video_statistics(0).send_fps == 22);
    const auto old = rtc->callbacks.statistics;
    value.direction = 1;
    value.decode_fps = 25;
    value.render_fps = 23;
    std::strcpy(value.user_id, "result-user");
    rtc->callbacks.statistics(value);
    CHECK(controller.video_statistics(1).decode_fps == 25);
    CHECK(std::string(controller.video_statistics(1).user_id) == "result-user");
    controller.disconnect();
    old(value);
    CHECK(!controller.video_statistics(0).available && !controller.video_statistics(1).available);
    controller.connect();
    old(value);
    CHECK(!controller.video_statistics(1).available);
    CHECK(xmax_realtime_get_video_statistics(controller.get(), 2, &value) == XMAX_INVALID_ARGUMENT);
    value.struct_size = 0;
    CHECK(xmax_realtime_get_video_statistics(controller.get(), 0, &value) == XMAX_INVALID_ARGUMENT);
    controller.close();
}

static void generation_startup_measurement() {
    auto now = Clock::time_point{};
    std::vector<xmax_realtime_timing> snapshots;
    std::vector<xmax_result> errors;
    RealtimeTiming timing(
        [&] { return now; },
        [&](const xmax_realtime_timing& snapshot, const Error* error) {
            snapshots.push_back(snapshot);
            if (error)
                errors.push_back(error->code);
        }
    );
    const auto requested_at = now;
    now += 6ms;
    timing.begin(requested_at);
    CHECK(snapshots.size() == 1 && snapshots.front().total_ms == -1);
    now += 69ms;
    timing.record(RealtimeTiming::initialization);
    now += 70ms;
    timing.finish_initialization();
    now += 50ms;
    timing.record_session(120ms, false);
    timing.record(RealtimeTiming::join);
    now += 350ms;
    timing.record(RealtimeTiming::publication);
    now += 25ms;
    timing.record(RealtimeTiming::submission);
    now += 40ms;
    timing.record(RealtimeTiming::subscription);
    now += 100ms;
    timing.record(RealtimeTiming::first_frame);
    CHECK(snapshots.size() == 8 && snapshots.back().total_ms == -1);
    CHECK(snapshots.back().first_frame_ms == -1 && snapshots.back().remote_stream_wait_ms == 100);
    now += 400ms;
    timing.ready();
    now += 1s;
    timing.finish();
    const auto completed = snapshots.back();
    CHECK(snapshots.size() == 9);
    CHECK(completed.local_stream_preparation_ms == 75 && completed.rtc_initialization_ms == 70);
    CHECK(completed.session_ms == 120 && completed.rtc_join_ms == 350 && completed.publish_ms == 25);
    CHECK(completed.start_signal_submission_ms == 40 && completed.remote_stream_wait_ms == 100);
    CHECK(completed.first_frame_ms == 400 && completed.total_ms == 1110);
    CHECK(snapshots.front().local_stream_preparation_ms == -1);
    const auto count = snapshots.size();
    timing.reset();
    timing.reset();
    CHECK(snapshots.size() == count + 1 && snapshots.back().total_ms == -1);
    CHECK(snapshots.back().session_ms == -1 && snapshots.back().local_stream_preparation_ms == -1);

    // Remaining camera warmup belongs to publication, after room entry.
    timing.begin();
    timing.record(RealtimeTiming::initialization);
    now += 70ms;
    timing.finish_initialization();
    timing.record_session(30ms, false);
    timing.record(RealtimeTiming::join);
    timing.record(RealtimeTiming::preparation);
    timing.record(RealtimeTiming::initialization);
    timing.record(RealtimeTiming::session);
    now += 10ms;
    timing.record(RealtimeTiming::publication);
    now += 20ms;
    timing.finish();
    CHECK(timing.snapshot().rtc_initialization_ms == 70 && timing.snapshot().session_ms == 30);
    CHECK(timing.snapshot().rtc_join_ms == 10 && timing.snapshot().publish_ms == 20);
    CHECK(timing.snapshot().total_ms == 100);

    // An early session failure keeps the request's own elapsed time while RTC finishes.
    timing.begin();
    timing.record(RealtimeTiming::initialization);
    now += 80ms;
    timing.finish_initialization();
    timing.record_session(15ms, true);
    timing.failure(Error(XMAX_SESSION_ERROR, "invalid credentials"));
    CHECK(timing.snapshot().rtc_initialization_ms == 80 && timing.snapshot().session_ms == 15);
    CHECK(timing.snapshot().rtc_join_ms == -1 && timing.snapshot().total_ms == 80);
    CHECK(errors == std::vector<xmax_result>{XMAX_SESSION_ERROR});
    errors.clear();

    now += 10s;
    timing.begin();
    timing.record(RealtimeTiming::submission);
    now += 7ms;
    timing.finish();
    CHECK(timing.snapshot().total_ms == 7 && timing.snapshot().session_ms == -1);
    CHECK(timing.snapshot().rtc_join_ms == -1 && timing.snapshot().publish_ms == -1);
    timing.begin();
    timing.failure(Error(XMAX_CANCELLED, "superseded"));
    CHECK(errors.empty() && snapshots.back().total_ms == -1);
    timing.begin();
    timing.record(RealtimeTiming::session);
    now += 2ms;
    timing.record(RealtimeTiming::join);
    now += 1ms;
    timing.failure(Error(XMAX_RTC_ERROR, "join failed"));
    const auto failed = snapshots.back();
    CHECK(failed.session_ms == 2 && failed.total_ms == 3 && failed.rtc_join_ms == 1);
    CHECK(failed.first_frame_ms == -1 && failed.publish_ms == -1);
    timing.failure(Error(XMAX_RTC_ERROR, "duplicate"));
    CHECK(errors == std::vector<xmax_result>{XMAX_RTC_ERROR});

    auto rtc = std::make_shared<FakeRtc>();
    XmaxRealtimeManager sdk(api(), [rtc] { return rtc; });
    sdk.prepare({640, 480, 30});
    sdk.connect();
    xmax_event_info info{};
    while (sdk.poll(info))
        CHECK(info.event.type != XMAX_EVENT_TIMING);
    sdk.start("first", "", false, false);
    unsigned finished = 0;
    while (sdk.poll(info)) {
        if (info.event.type != XMAX_EVENT_TIMING)
            continue;
        const auto& event = info.event;
        CHECK(event.session_ms == -1 && event.rtc_join_ms == -1);
        CHECK(info.timing.rtc_initialization_ms == -1 && info.timing.total_ms == event.total_ms);
        if (event.total_ms < 0)
            continue;
        CHECK(event.publish_ms >= 0 && info.timing.publish_ms == event.publish_ms);
        CHECK(info.timing.local_stream_preparation_ms >= 0 && info.timing.start_signal_submission_ms >= 0);
        CHECK(info.timing.remote_stream_wait_ms >= 0 && info.timing.first_frame_ms >= 0);
        CHECK(event.total_ms >= event.first_frame_ms && event.state == XMAX_GENERATING);
        ++finished;
    }
    CHECK(finished == 1);
    sdk.update("updated", "", false);
    while (sdk.poll(info))
        CHECK(info.event.type != XMAX_EVENT_TIMING);
}

static void quality_format_and_effect_contracts() {
    CHECK(quality_format({1920, 1080, 30}, 2, false).width == 1728);
    CHECK(quality_format({1920, 1080, 30}, 2, false).height == 972);
    CHECK(quality_format({1920, 1080, 30}, 3, false).width == 1408);
    CHECK(quality_format({1920, 1080, 30}, 4, false).width == 1152);
    const auto reduced = quality_format({640, 480, 30}, 5, false);
    CHECK(uint64_t(reduced.width) * reduced.height >= 200000);
    CHECK(reduced.width <= 640 && reduced.height <= 480 && reduced.width % 4 == 0 && reduced.height % 4 == 0);
    QualityDirection policy;
    CHECK(!policy.observe(4, 0, 0, [](int level) { return level == 5; }));
    CHECK(!policy.observe(4, 1, 1, [](int level) { return level == 5; }));
    CHECK(policy.observe(4, 2, 2, [](int level) { return level == 5; }) == 5);
    auto rtc = std::make_shared<FakeRtc>();
    StreamController stream([rtc] { return rtc; });
    const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 1080, 30});
    stream.allocate();
    stream.initialize_engine();
    stream.join({"a", "r", "u", "t", "b"}, {}, [] { return false; });
    stream.publish(video_settings, false);
    CHECK(rtc->encoding.minimum_bitrate == 500); // The existing Windows default remains intentional.
    stream.start("camera", "", false, true, [] { return false; });
    CHECK(!json::parse(rtc->messages.back())["params"].contains("padding"));
    stream.stop();
    const auto external_settings = stream.prepare(xmax::RtcProvider::agora, {640, 480, 30}, {1920, 1024, 30});
    stream.allocate();
    stream.initialize_engine();
    stream.join({"a", "r", "u", "t", "b"}, {}, [] { return false; });
    stream.publish(external_settings, false);
    stream.start("external", "", false, true, [] { return false; });
    CHECK(json::parse(rtc->messages.back())["params"]["padding"] == "contain");

    TrajectoryBitmap first(120, 120), animated(120, 120), faded(120, 120);
    first.segment({25, 60}, {60, 60}, 1, 1);
    first.pointer({60, 60}, 0, 1, 1);
    animated.segment({25, 60}, {60, 60}, 1, 1);
    animated.pointer({60, 60}, .25, 1, 1);
    CHECK(first.pixels() != animated.pixels());
    CHECK((first.pixels()[60 * 120 + 60] & 0x00ffffff) == 0x00ffffff);
    CHECK((first.pixels()[60 * 120 + 80] >> 24) > 0); // Ring and radial glow extend beyond the white core.
    faded.segment({25, 60}, {60, 60}, .1, 1);
    CHECK((faded.pixels()[60 * 120 + 40] >> 24) < (first.pixels()[60 * 120 + 40] >> 24));
    for (const auto pixel : first.pixels()) {
        const auto alpha = pixel >> 24;
        CHECK((pixel & 255) <= alpha && ((pixel >> 8) & 255) <= alpha && ((pixel >> 16) & 255) <= alpha);
    }
    TrajectoryRegistry registry;
    registry.update({{.2, .3}, {.4, .5}});
    registry.update({{.6, .7}});
    double elapsed = 0;
    CHECK(registry.effects(elapsed).size() == 3 && elapsed >= 0);
    registry.clear();
    CHECK(registry.effects(elapsed).empty() && registry.snapshot().empty());
}

#ifdef _WIN32
static void native_trajectory_compositing() {
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"XmaxSDK.TrajectoryEffectsTest";
    CHECK(RegisterClassW(&type) != 0);
    const auto window = CreateWindowExW(0, type.lpszClassName, L"SDK trajectory effects verification",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 320, 280, nullptr, nullptr, type.hInstance, nullptr);
    CHECK(window != nullptr);
    try {
        auto image = video(1, 640, 480);
        render_window(image, window, XMAX_CONTENT_FIT);
        render_trajectory_effects(window, {640, 480, 30}, XMAX_CONTENT_FIT,
                                  {{{{.25, .5}, {.5, .5}}, 0}}, 0);
        GdiFlush();
        RECT bounds{};
        CHECK(GetClientRect(window, &bounds));
        const auto dc = GetDC(window);
        const auto center = GetPixel(dc, bounds.right / 2, bounds.bottom / 2);
        const double dpi = std::max(1.0, GetDeviceCaps(dc, LOGPIXELSX) / 96.0);
        const auto ring = GetPixel(dc, bounds.right / 2 + int(18 * dpi), bounds.bottom / 2);
        ReleaseDC(window, dc);
        CHECK(center != CLR_INVALID && GetRValue(center) > 200 && GetGValue(center) > 200);
        CHECK(ring != CLR_INVALID && GetGValue(ring) > GetRValue(ring) + 10);
    } catch (...) {
        DestroyWindow(window);
        throw;
    }
    DestroyWindow(window);
    UnregisterClassW(type.lpszClassName, type.hInstance);
}
#endif

int main() {
    try {
#ifdef _WIN32
        native_trajectory_compositing();
#endif
        external_pcm_conversion();
        external_audio_public_bridge();
        full_video_statistics();
        generation_startup_measurement();
        quality_format_and_effect_contracts();
        disabled_quality();
        generation_safety_check();
        generation_replacement();
        replacement_during_connect();
        explicit_disconnect_cancels_request();
        room_entry_without_media();
        scoped_connect_and_cleanup_contract();
        source_preview_revision();
        camera_startup_failure_contract();
        external_source_failures();
        audio_sample_timeline();
        shared_media_timeline();
        bounded_media_queue(false);
        bounded_media_queue(true);
        listener_replacement_and_reentrancy();
        shared_scheduled_delivery();
        stalled_playback_callback();
        external_video_entry_contracts();
        public_options_and_external_sink();
        public_camera_creation_validation();
        destruction_with_inflight_source_reference();
        public_media_bridge();
        generation_frame_listeners();
        local_playback_bridge();
        playback_bridge();
        std::cout << "Realtime request replacement, quality options, external failures and remote media output passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
