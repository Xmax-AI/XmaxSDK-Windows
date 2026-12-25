//
//  camera_creation_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//
#include "CAPI/RealtimeHandle.hpp"
#include "Foundation/Media/Camera/CameraCaptureFormat.hpp"
#include "TestSupport.hpp"
#include <future>
#include <iostream>
#include <limits>
using namespace std::chrono_literals;

struct CaptureState {
    std::vector<CameraDevice> devices{{"rear", "Rear", true, XMAX_CAMERA_POSITION_BACK},
        {"front", "Front", false, XMAX_CAMERA_POSITION_FRONT}, {"usb", "USB", false}};
    std::string selected;
    xmax_video_format requested{};
    std::atomic<int> starts{0};
    CaptureCallbacks callbacks;
    Frame source;
    std::vector<xmax_video_format> requests;
    std::function<Frame(int)> source_for_attempt;
};

static Frame pixels(uint32_t width = 4, uint32_t height = 2) {
    Frame frame;
    frame.width = width; frame.height = height; frame.timestamp_us = 1;
    frame.strides[0] = width * 4;
    frame.planes[0].resize(size_t(width) * height * 4);
    for (size_t i = 0; i < size_t(width) * height; ++i) {
        frame.planes[0][i * 4] = uint8_t(i + 1);
        frame.planes[0][i * 4 + 3] = 255;
    }
    return frame;
}

struct Camera : CameraCapture {
    std::shared_ptr<CaptureState> state;
    explicit Camera(std::shared_ptr<CaptureState> value) : state(std::move(value)) {}
    std::vector<CameraDevice> devices() override { return state->devices; }
    void start(const std::string& device, xmax_video_format format, CaptureCallbacks output, const Cancel&) override {
        state->selected = device; state->requested = format; state->callbacks = output;
        state->requests.push_back(format);
        const auto attempt = state->starts.fetch_add(1);
        output.frame(state->source_for_attempt ? state->source_for_attempt(attempt) : state->source);
    }
    void stop() noexcept override { state->callbacks = {}; }
};

static void orientation_retry_matches_web() {
    for (bool portrait : {true, false}) for (bool corrected : {true, false}) {
        const uint32_t width = portrait ? 2 : 4, height = portrait ? 4 : 2;
        auto state = std::make_shared<CaptureState>();
        state->source_for_attempt = [=](int attempt) {
            return attempt > 0 && corrected ? pixels(width, height) : pixels(height, width);
        };
        CameraController camera([state] { return std::make_unique<Camera>(state); });
        CameraProcessingOptions options;
        Frame result;
        camera.start("front", {width, height, 30},
            {[&](Frame frame) { result = std::move(frame); }, [](Error error) { throw error; }},
            [] { return false; }, true, options);
        CHECK(state->starts == 2 && state->requests.size() == 2);
        const auto first = state->requests[0], retry = state->requests[1];
        CHECK(first.width == width && first.height == height);
        CHECK(retry.width == first.height && retry.height == first.width && retry.fps == first.fps);
        CHECK(result.width == width && result.height == height);
    }
    for (unsigned rotation : {90u, 270u}) {
        auto state = std::make_shared<CaptureState>(); state->source = pixels(4, 2);
        CameraController camera([state] { return std::make_unique<Camera>(state); });
        CameraProcessingOptions options; options.rotation = rotation;
        Frame result;
        camera.start("front", {2, 4, 30},
            {[&](Frame frame) { result = std::move(frame); }, [](Error error) { throw error; }},
            [] { return false; }, true, options);
        CHECK(state->starts == 1 && state->requested.width == 4 && state->requested.height == 2);
        CHECK(result.width == 2 && result.height == 4);
    }
    auto failed = std::make_shared<CaptureState>();
    failed->source_for_attempt = [](int attempt) {
        if (attempt > 0) throw Error(XMAX_CAMERA_PERMISSION_DENIED, "Orientation retry rejected");
        return pixels(4, 2);
    };
    CameraController camera([failed] { return std::make_unique<Camera>(failed); });
    expect_error(XMAX_CAMERA_PERMISSION_DENIED, [&] {
        camera.start("front", {2, 4, 30}, {[](Frame) {}, [](Error) {}}, [] { return false; });
    });
    CHECK(failed->starts == 2);
}

static void rotated_capture_geometry() {
    CHECK(camera_capture_distance(3840, 2160, 30, {3840, 2160, 30}) == 0);
    CHECK(camera_capture_distance(1280, 720, 30, {1280, 720, 30}) <
        camera_capture_distance(1920, 1080, 30, {1280, 720, 30}));
    for (unsigned rotation : {0u, 90u, 180u, 270u}) {
        auto state = std::make_shared<CaptureState>(); state->source = pixels();
        CameraController camera([state] { return std::make_unique<Camera>(state); });
        Frame result;
        const auto quarter = rotation == 90 || rotation == 270;
        CameraProcessingOptions options; options.rotation = rotation;
        camera.start("front", {quarter ? 2u : 4u, quarter ? 4u : 2u, 30},
            {[&](Frame frame) { result = std::move(frame); }, [](Error error) { throw error; }}, [] { return false; }, true, options);
        CHECK(state->requested.width == 4 && state->requested.height == 2);
        const std::vector<uint8_t> expected = rotation == 0 ? std::vector<uint8_t>{1,2,3,4,5,6,7,8}
            : rotation == 90 ? std::vector<uint8_t>{5,1,6,2,7,3,8,4}
            : rotation == 180 ? std::vector<uint8_t>{8,7,6,5,4,3,2,1} : std::vector<uint8_t>{4,8,3,7,2,6,1,5};
        for (size_t i = 0; i < expected.size(); ++i) CHECK(result.planes[0][i * 4] == expected[i]);
    }
    auto state = std::make_shared<CaptureState>(); state->source = pixels();
    CameraController camera([state] { return std::make_unique<Camera>(state); });
    CameraProcessingOptions options; options.rotation = 90;
    Frame result;
    camera.start("front", {2, 4, 30}, {[&](Frame frame) { result = std::move(frame); }, [](Error error) { throw error; }},
        [] { return false; }, true, options);
    CHECK(state->requested.width == 4 && state->requested.height == 2 && state->requested.fps == 30);
    CHECK(result.width == 2 && result.height == 4 && result.planes[0][0] == 5);
    camera.stop();
    options.rotation = 0; options.limit_output_rate = true;
    int delivered = 0;
    camera.start("front", {4, 2, 30}, {[&](Frame) { ++delivered; }, [](Error error) { throw error; }},
        [] { return false; }, true, options);
    for (int64_t timestamp : {8334, 16667, 25000, 33334, 41667, 50000, 66667}) {
        auto frame = pixels(); frame.timestamp_us = timestamp; state->callbacks.frame(std::move(frame));
    }
    CHECK(delivered == 3);
}

static void camera_rate_limit_preserves_nominal_rate_with_jitter() {
    for (bool jittered : {true, false}) {
        auto state = std::make_shared<CaptureState>(); state->source = pixels();
        CameraController camera([state] { return std::make_unique<Camera>(state); });
        CameraProcessingOptions options; options.limit_output_rate = true;
        int delivered = 0;
        camera.start("front", {4, 2, 30}, {[&](Frame) { ++delivered; }, [](Error error) { throw error; }},
            [] { return false; }, true, options);
        const int source_fps = jittered ? 30 : 120;
        for (int index = 1; index <= source_fps * 10; ++index) {
            auto frame = pixels();
            const int jitter = !jittered || index % 3 == 0 ? 0 : index % 3 == 1 ? 1500 : -1500;
            frame.timestamp_us = 1 + std::llround(index * 1000000.0 / source_fps) + jitter;
            state->callbacks.frame(std::move(frame));
        }
        CHECK(delivered >= 300 && delivered <= 302);
    }
}

struct Fixture {
    std::shared_ptr<CaptureState> camera = std::make_shared<CaptureState>();
    std::shared_ptr<FakeHttp> http = std::make_shared<FakeHttp>();
    std::shared_ptr<FakeRtc> rtc = std::make_shared<FakeRtc>();
    std::unique_ptr<xmax_realtime_impl> handle;
    explicit Fixture(const char* model = "x2.1") {
        camera->source = pixels(640, 480);
        Config config; config.key = "offline-test";
        config.model = model;
        auto service = std::make_shared<ApiService>(config, http);
        handle = std::make_unique<xmax_realtime_impl>(std::make_unique<XmaxRealtimeManager>(service,
            [value = rtc] { return value; }, 10s, [value = camera] { return std::make_unique<Camera>(value); }));
    }
    xmax_camera_stream_options options() {
        xmax_camera_stream_options options{}; options.struct_size = sizeof(options);
        options.camera_position = XMAX_CAMERA_POSITION_FRONT; options.mirror = -1;
        options.video_format = {1920, 1080, 30};
        return options;
    }
};

static void model_camera_ratios() {
    struct Target { xmax_camera_ratio ratio; xmax_video_format standard, flash; };
    const Target targets[]{
        {XMAX_CAMERA_RATIO_16_9, {1920, 1080, 30}, {1280, 704, 30}},
        {XMAX_CAMERA_RATIO_9_16, {1080, 1920, 30}, {704, 1280, 30}},
        {XMAX_CAMERA_RATIO_1_1, {1408, 1408, 30}, {960, 960, 30}},
        {XMAX_CAMERA_RATIO_3_4, {1152, 1536, 30}, {768, 1024, 30}},
        {XMAX_CAMERA_RATIO_4_3, {1536, 1152, 30}, {1024, 768, 30}}
    };
    for (auto model : {"x2.1", "x2.2", "x2.1-flash", "x2.2-flash"}) {
        Fixture f(model);
        auto options = f.options();
        options.video_format = {};
        options.encoding = {sizeof(xmax_encoding_config), 500, 3500, XMAX_ENCODER_MAINTAIN_QUALITY};
        const bool flash = std::string_view(model).find("-flash") != std::string_view::npos;
        for (const auto& target : targets) {
            const auto expected = flash ? target.flash : target.standard;
            if (target.ratio == XMAX_CAMERA_RATIO_16_9) {
                options.camera_ratio = target.ratio;
                CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
                f.handle->session->complete_camera_preview(f.handle->session->local_stream_revision());
            } else {
                CHECK(xmax_realtime_update_camera_ratio(f.handle.get(), target.ratio) == XMAX_OK);
            }
            const auto actual = f.handle->session->camera_format();
            CHECK(actual.width == expected.width && actual.height == expected.height && actual.fps == expected.fps);
        }
        auto square = flash ? targets[2].flash : targets[2].standard;
        square.fps = 24;
        f.handle->session->update_camera_format(square);
        CHECK(xmax_realtime_update_camera_ratio(f.handle.get(), XMAX_CAMERA_RATIO_16_9) == XMAX_OK);
        CHECK(f.handle->session->camera_format().fps == 24);
        xmax_encoding_config encoding{};
        encoding.struct_size = sizeof(encoding);
        CHECK(xmax_realtime_get_encoding(f.handle.get(), &encoding) == XMAX_OK);
        CHECK(encoding.minimum_bitrate_kbps == 500 && encoding.maximum_bitrate_kbps == 3500 &&
            encoding.preference == XMAX_ENCODER_MAINTAIN_QUALITY);
    }
}

static void flash_camera_defaults_to_landscape() {
    Fixture f("x2.1-flash");
    xmax_camera_stream_options options{};
    options.struct_size = sizeof(options);
    CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
    const auto output = f.handle->session->camera_format();
    CHECK(output.width == 1280 && output.height == 704 && output.fps == 30);
}

static void creation_defaults_and_retained_settings() {
    Fixture f;
    f.handle->session->volume(.75f);
    auto options = f.options();
    const auto created = xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options);
    if (created != XMAX_OK) std::cerr << "Creation result " << created << ": " << xmax_last_error() << '\n';
    CHECK(created == XMAX_OK);
    CHECK(f.camera->selected == "front" && f.camera->requested.width == 1920 && f.camera->requested.height == 1080);
    CHECK(f.camera->requested.fps == 30 && f.handle->session->format().width == 1920);
    CHECK(f.handle->session->volume() == .75f && !f.handle->session->microphone_enabled());
    CHECK(f.http->calls.empty() && f.rtc->joins == 0);
    CHECK(f.handle->session->state_snapshot().state == XMAX_PREPARING);
    CHECK(f.handle->session->video_mirror().local_preview && f.handle->session->video_mirror().published_video);
    f.handle->session->complete_camera_preview(f.handle->session->local_stream_revision());
    CHECK(f.handle->session->state_snapshot().state == XMAX_READY);
    CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_INVALID_STATE);
    CHECK(f.camera->starts == 1 && f.handle->session->state_snapshot().state == XMAX_READY);
    f.handle->session->switch_camera("rear");
    CHECK(!f.handle->session->video_mirror().local_preview);
    CHECK(f.camera->requested.width == 1920 && f.camera->requested.height == 1080);
    f.handle->session->update_camera_format({1536, 1152, 30});
    CHECK(f.camera->requested.width == 1536 && f.handle->session->format().width == 1536);
    CHECK(f.handle->session->volume() == .75f);
}

static void selection_and_validation() {
    for (const auto id : {"rear", "front", "usb"}) {
        Fixture f; auto options = f.options(); options.device_id = id;
        CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
        CHECK(bool(f.handle->session->video_mirror().local_preview) == (std::string(id) == "front"));
    }
    { Fixture f; f.camera->devices = {{"usb", "USB", true}}; auto options = f.options(); options.device_id = "usb";
      CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
      CHECK(f.handle->session->video_mirror().local_preview); }
    { Fixture f; auto options = f.options(); options.camera_position = XMAX_CAMERA_POSITION_BACK; options.mirror = 1;
      CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
      CHECK(f.camera->selected == "rear" && f.handle->session->video_mirror().local_preview);
      f.handle->session->switch_camera("usb"); CHECK(f.handle->session->video_mirror().local_preview); }
    Fixture f;
    const auto invalid = [&](auto modify) {
        auto options = f.options(); modify(options);
        CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_INVALID_ARGUMENT);
        CHECK(f.camera->starts == 0 && f.http->calls.empty());
        CHECK(f.handle->session->state_snapshot().state == XMAX_IDLE);
    };
    invalid([](auto& o) { o.rotation = 45; });
    invalid([](auto& o) { o.camera_position = 7; });
    invalid([](auto& o) { o.mirror = 2; });
    invalid([](auto& o) { o.warmup_ms = -1; });
    invalid([](auto& o) { o.warmup_ms = std::numeric_limits<double>::quiet_NaN(); });
    invalid([](auto& o) { o.camera_ratio = XMAX_CAMERA_RATIO_16_9; });
    invalid([](auto& o) { o.video_format = {}; o.camera_ratio = static_cast<xmax_camera_ratio>(6); });
    invalid([](auto& o) { o.reserved = 1; });
    invalid([](auto& o) { o.device_id = ""; });
}

static void camera_warmup_before_frame_delivery() {
    Fixture f;
    auto options = f.options();
    options.warmup_ms = 180;
    CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
    const auto start = Clock::now();
    f.handle->session->start("test", "", false, false);
    CHECK(Clock::now() - start >= 170ms && f.rtc->joins == 1 && f.rtc->remote_volume == 0);
    auto frame = f.camera->source;
    frame.timestamp_us = 50000;
    f.camera->callbacks.frame(std::move(frame));
    CHECK(f.rtc->pushes == 1);

    f.handle->session->disconnect(false);
    f.handle->session->volume(.8f);
    const auto reconnect = Clock::now();
    f.handle->session->start("test", "", false, false);
    CHECK(Clock::now() - reconnect >= 170ms && f.handle->session->volume() == .8f && f.rtc->remote_volume == 0);
}

static void preconnection_overlaps_camera_warmup() {
    Fixture f;
    auto options = f.options();
    options.warmup_ms = 500;
    CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
    f.handle->session->connect();
    CHECK(f.rtc->publications == 0);
    std::this_thread::sleep_for(510ms);
    const auto start = Clock::now();
    f.handle->session->start("test", "", false, false);
    CHECK(Clock::now() - start < 450ms && f.rtc->joins == 1 && f.rtc->publications == 1);
}

static void cancel_camera_warmup_after_room_entry() {
    Fixture f;
    auto options = f.options();
    options.warmup_ms = 10000;
    CHECK(xmax_realtime_create_local_camera_stream_with_options(f.handle.get(), &options) == XMAX_OK);
    auto pending = std::async(std::launch::async, [&] {
        expect_error(XMAX_CANCELLED, [&] { f.handle->session->start("test", "", false, false); });
    });

    const auto limit = Clock::now() + 2s;
    while (!f.rtc->joined && Clock::now() < limit)
        std::this_thread::sleep_for(1ms);
    const bool joined = f.rtc->joined;
    const auto waiting = pending.wait_for(20ms);
    auto frame = f.camera->source;
    frame.timestamp_us = 50000;
    f.camera->callbacks.frame(std::move(frame));

    const auto stop = Clock::now();
    f.handle->session->disconnect(false);
    CHECK(pending.wait_for(2s) == std::future_status::ready);
    pending.get();
    CHECK(Clock::now() - stop < 2s);
    CHECK(joined && waiting == std::future_status::timeout);
    CHECK(f.rtc->pushes == 0 && f.rtc->leaves == 1);
    CHECK(f.http->count("DELETE /session/session-1") == 1);
    CHECK(f.handle->session->state_snapshot().state == XMAX_READY);
}

int main() {
    try {
        orientation_retry_matches_web(); rotated_capture_geometry(); camera_rate_limit_preserves_nominal_rate_with_jitter();
        model_camera_ratios(); flash_camera_defaults_to_landscape(); creation_defaults_and_retained_settings(); selection_and_validation();
        camera_warmup_before_frame_delivery();
        preconnection_overlaps_camera_warmup();
        cancel_camera_warmup_after_room_entry();
        std::cout << "Camera creation alignment tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
