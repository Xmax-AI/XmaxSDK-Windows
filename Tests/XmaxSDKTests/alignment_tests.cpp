//
//  alignment_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "Core/XmaxClient.hpp"
#include "Service/Media/MediaService.hpp"
#include "TestSupport.hpp"
#include <xmax/xmax.hpp>
#include <cmath>
#include <iostream>

struct RecordingHttp : FakeHttp {
    std::vector<HttpRequest> requests;
    HttpResponse request(const HttpRequest& input, const Cancel& cancel) override {
        requests.push_back(input);
        return FakeHttp::request(input, cancel);
    }
};

static void model_and_environment() {
    const auto model = xmax::client::model_info(xmax::RealtimeModel::x2_2);
    CHECK(std::string(model.identifier) == "x2.2" && std::string(model.display_name) == "X2.2");
    CHECK(model.format_count == 5 && model.default_frame_rate == 30);
    CHECK(model.default_camera_format.width == 1920 && model.default_camera_format.height == 1080);
    CHECK(model.default_camera_format.fps == 30);
    CHECK(model.minimum_input_pixels == 200000 && model.maximum_input_pixels == 2100000);
    CHECK(model.input_size_alignment == 32);
    const xmax_video_format expected[]{{1920,1080,30}, {1080,1920,30}, {1408,1408,30},
                                       {1152,1536,30}, {1536,1152,30}};
    for (uint32_t i = 0; i < model.format_count; ++i) {
        CHECK(model.supported_formats[i].width == expected[i].width);
        CHECK(model.supported_formats[i].height == expected[i].height);
        CHECK(model.supported_formats[i].fps == expected[i].fps);
    }
    for (const auto identifier : {"x2.0", "x2.1.1-preview-cn", "x2.1.1-preview-us", "unknown"})
        expect_error(XMAX_INVALID_ARGUMENT, [&] { RealtimeModelDefinition::parse(identifier); });
    for (int value : {-1, 4, 999}) {
        const auto invalid = static_cast<xmax::RealtimeModel>(value);
        CHECK(xmax::model_identifier(invalid)[0] == 0);
        expect_error(XMAX_INVALID_ARGUMENT, [&] { RealtimeModelDefinition::info(invalid); });
    }
    for (int value : {0, 11, 12})
        expect_error(XMAX_INVALID_ARGUMENT, [&] {
            RealtimeModelDefinition::preset_format(static_cast<xmax_camera_preset>(value), 30);
        });
    Config config;
    config.model = model.identifier;
    config.environment = XMAX_ENVIRONMENT_GLOBAL;
    CHECK(config.base_url() == "https://api.xmax.cloud/open/api/v1");
    CHECK(config.base_url(true) == "https://api.xmax.ai/open/api/v1");
    config.key = "test";
    auto http = std::make_shared<RecordingHttp>();
    auto api = std::make_shared<ApiService>(config, http);
    api->request("GET", "/media", nullptr, [] { return false; });
    RealtimeSessionService session(api);
    session.create([] { return false; });
    CHECK(http->requests.front().url.find("api.xmax.cloud") != std::string::npos);
    CHECK(http->requests.back().url.find("api.xmax.ai") != std::string::npos);
    CHECK(json::parse(http->requests.back().body)["model"] == "x2.2");
    session.close();
    config.select_model("preview-custom");
    CHECK(config.model == "x2.1");
    RealtimeSessionService custom(std::make_shared<ApiService>(config, http));
    custom.create([] { return false; });
    CHECK(json::parse(http->requests.back().body)["model"] == "preview-custom");
    custom.close();
    config.select_model("x2.2-flash");
    CHECK(config.model == "x2.2-flash" && config.requested_model_id.empty());
    for (const auto& format : expected) {
        const auto requested = MediaService::camera_input(format);
        const auto canvas = MediaService::generation(format);
        CHECK(requested.width == format.width && requested.height == format.height);
        CHECK(canvas.width == format.width && canvas.height == format.height);
        const auto preset = RealtimeModelDefinition::preset(format);
        CHECK(preset != XMAX_CAMERA_PRESET_NONE);
        const auto restored = RealtimeModelDefinition::preset_format(preset, 24);
        CHECK(restored.width == format.width && restored.height == format.height && restored.fps == 24);
        auto rtc = std::make_shared<FakeRtc>();
        XmaxRealtimeManager pipeline(api, [rtc] { return rtc; });
        pipeline.adaptive(false);
        pipeline.prepare(format);
        pipeline.start("prompt", "", false, false);
        const auto params = json::parse(rtc->messages.front())["params"];
        CHECK(params["size"] == json::array({format.width, format.height}));
        CHECK(params["target_size"] == json::array({format.width, format.height}));
        CHECK(!params.contains("padding"));
    }
    CHECK(MediaService::input({1280, 720, 30}).width == 1280);
    expect_error(XMAX_INVALID_ARGUMENT, [] { MediaService::camera_input({1280, 720, 30}); });
}

struct FailingHttp : Http {
    HttpResponse request(const HttpRequest&, const Cancel&) override {
        return {403, R"({"success":false,"code":1234,"message":"access rejected"})"};
    }
};

static void error_details() {
    Config config;
    config.key = "test";
    auto api = std::make_shared<ApiService>(config, std::make_shared<FailingHttp>());
    XmaxRealtimeManager manager(api, [] { return std::make_shared<FakeRtc>(); });
    manager.prepare({1280, 720, 30});
    try {
        manager.connect(false);
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == XMAX_API_ERROR && error.api_code == 1234 && error.http_status == 403);
    }
    const auto state = manager.state_info();
    CHECK(state.event.state == XMAX_READY && state.reason == XMAX_REASON_FAILURE);
    CHECK(state.error.api_code == 1234 && state.error.http_status == 403);
    xmax_event_info event{};
    bool reason_found = false;
    while (manager.poll(event))
        reason_found = reason_found || (event.reason == XMAX_REASON_FAILURE && event.error.http_status == 403);
    CHECK(reason_found);
    manager.disconnect_reason(XMAX_REASON_ORIENTATION_CHANGED);
    CHECK(manager.state_info().reason == XMAX_REASON_FAILURE);
    CHECK(manager.state_info().error.api_code == 1234);
    manager.prepare({1280, 720, 30});
    CHECK(manager.state_info().reason == XMAX_REASON_NONE);
}

struct CameraProbe {
    int starts = 0;
    xmax_video_format current{};
    uint32_t fail_width = 0;
};
struct ProbeCamera : CameraCapture {
    std::shared_ptr<CameraProbe> probe;
    explicit ProbeCamera(std::shared_ptr<CameraProbe> value) : probe(std::move(value)) {}
    std::vector<CameraDevice> devices() override { return {{"one", "one", true}}; }
    void start(const std::string&, xmax_video_format format, CaptureCallbacks callbacks,
               const Cancel&) override {
        ++probe->starts;
        probe->current = format;
        require(format.width != probe->fail_width, XMAX_MEDIA_ERROR, "Device configuration failed");
        Frame frame;
        frame.width = 640;
        // Format rollback is independent of first-frame orientation negotiation.
        frame.height = 640;
        frame.timestamp_us = 1;
        frame.strides[0] = 2560;
        frame.planes[0].resize(2560 * 640);
        callbacks.frame(std::move(frame));
    }
    void stop() noexcept override {}
};

static void flash_model(xmax::RealtimeModel selected, const char* identifier, const char* display_name) {
    const auto model = xmax::client::model_info(selected);
    CHECK(std::string(model.identifier) == identifier && std::string(model.display_name) == display_name);
    CHECK(model.format_count == 5 && model.default_frame_rate == 30);
    CHECK(model.default_camera_format.width == 1280 && model.default_camera_format.height == 704);
    CHECK(model.default_camera_format.fps == 30);
    CHECK(model.minimum_input_pixels == 200000 && model.maximum_input_pixels == 960 * 960);
    CHECK(model.input_size_alignment == 32);

    const xmax_video_format expected[]{
        {704, 1280, 30}, {1280, 704, 30}, {960, 960, 30}, {1024, 768, 30}, {768, 1024, 30}
    };
    for (uint32_t i = 0; i < model.format_count; ++i) {
        const auto format = expected[i];
        CHECK(model.supported_formats[i].width == format.width);
        CHECK(model.supported_formats[i].height == format.height);
        CHECK(model.supported_formats[i].fps == format.fps);
        const auto preset = RealtimeModelDefinition::preset(format);
        CHECK(preset == static_cast<xmax_camera_preset>(i + 6));
        const auto restored = RealtimeModelDefinition::preset_format(preset, 24);
        CHECK(restored.width == format.width && restored.height == format.height && restored.fps == 24);
        xmax_video_format result{};
        CHECK(xmax_resolve_media_format(identifier, &format, 1, &result) == XMAX_OK);
        CHECK(result.width == format.width && result.height == format.height && result.fps == format.fps);
        const xmax_media_size source{2.0 * format.width, 2.0 * format.height};
        xmax_media_size size{};
        CHECK(xmax_resolve_media_size(identifier, &source, 0, &size) == XMAX_OK);
        CHECK(size.width * size.height <= model.maximum_input_pixels);
        CHECK(xmax_resolve_generation_size(identifier, &size, &size) == XMAX_OK);
        CHECK(size.width == format.width && size.height == format.height);
    }
    const xmax_video_format full_hd{1920, 1080, 30};
    xmax_video_format resolved{};
    CHECK(xmax_resolve_media_format(identifier, &full_hd, 1, &resolved) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_resolve_media_format(identifier, &full_hd, 0, &resolved) == XMAX_OK);
    CHECK(resolved.width * resolved.height <= model.maximum_input_pixels);
    CHECK(xmax_resolve_generation_format(identifier, &resolved, &resolved) == XMAX_OK);
    CHECK(resolved.width == 1280 && resolved.height == 704 && resolved.fps == 30);

    xmax::client client(xmax::XmaxConfiguration{"", xmax::XmaxEnvironment::global});
    auto controller = client.create_realtime(xmax::RealtimeConfiguration{selected});
    CHECK(xmax_realtime_prepare_external(controller.get(), &full_hd) == XMAX_INVALID_ARGUMENT);
    controller.prepare(expected[0]);
    CHECK(controller.state().connection_state == xmax::realtime_connection_state::ready);

    Config config;
    config.key = "test";
    config.model = identifier;
    const auto http = std::make_shared<RecordingHttp>();
    const auto rtc = std::make_shared<FakeRtc>();
    const auto camera = std::make_shared<CameraProbe>();
    XmaxRealtimeManager manager(std::make_shared<ApiService>(config, http), [rtc] { return rtc; },
        std::chrono::seconds(10), [camera] { return std::make_unique<ProbeCamera>(camera); });
    manager.adaptive(false);
    manager.create_local_camera_stream("one", expected[0], false);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { manager.update_camera_format(full_hd); });
    manager.update_camera_format(model.default_camera_format);
    CHECK(manager.camera_format().width == 1280 && manager.camera_format().height == 704);
    manager.start("prompt", "", false, false);
    CHECK(json::parse(http->requests.front().body)["model"] == identifier);
    const auto params = json::parse(rtc->messages.front())["params"];
    CHECK(params["size"] == json::array({1280, 704}));
    CHECK(params["target_size"] == json::array({1280, 704}));
    manager.quality_level(0, 5);
    const auto uplink = manager.quality().uplink;
    CHECK(uplink.width == rtc->encoding.format.width && uplink.height == rtc->encoding.format.height);
    CHECK(uplink.width == 640 && uplink.height == 352 && uplink.fps == 16);
}

static void camera_configuration() {
    auto probe = std::make_shared<CameraProbe>();
    Config config;
    XmaxRealtimeManager manager(std::make_shared<ApiService>(config), [] { return std::make_shared<FakeRtc>(); },
        std::chrono::seconds(10), [probe] { return std::make_unique<ProbeCamera>(probe); });
    CHECK(manager.camera_format().width == 0);
    manager.create_local_camera_stream("one", {1920, 1080, 24}, false);
    manager.update_camera_format({1080, 1920, 24});
    CHECK(manager.camera_format().height == 1920 && manager.camera_format().fps == 24);
    const auto preview = manager.acquire_local_frame();
    CHECK(preview && preview->width == 1080 && preview->height == 1920);
    probe->fail_width = 1920;
    expect_error(XMAX_MEDIA_ERROR, [&] { manager.update_camera_format({1920, 1080, 24}); });
    CHECK(manager.state_snapshot().state == XMAX_READY);
    CHECK(manager.camera_format().width == 1080 && probe->current.width == 1080);
    CHECK(manager.acquire_local_frame());
    manager.stop_media();
    CHECK(manager.camera_format().width == 0);
}

struct ControlledRtc : FakeRtc {
    bool fail_encoding = false, fail_send = false;
    std::atomic<bool> block_send{false}, sending{false};
    void configure_video_encoding(VideoEncodingConfiguration value) override {
        require(!fail_encoding, XMAX_RTC_ERROR, "Encoder failed");
        FakeRtc::configure_video_encoding(value);
    }
    void send_room_message(const std::string& value) override {
        require(!fail_send, XMAX_RTC_ERROR, "Signal failed");
        sending = true;
        while (block_send)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        FakeRtc::send_room_message(value);
    }
};

static void manual_quality_and_interaction() {
    auto rtc = std::make_shared<ControlledRtc>();
    auto http = std::make_shared<FakeHttp>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager manager(std::make_shared<ApiService>(config, http), [rtc] { return rtc; });
    CHECK(manager.quality().uplink_level == 0);
    CHECK(!manager.video_mirror().published_video);
    manager.video_mirror({sizeof(xmax_video_mirror_config), 1, 0, 1});
    manager.prepare({1280, 720, 30});
    expect_error(XMAX_INVALID_STATE, [&] { manager.quality_level(0, 1); });
    manager.start("prompt", "", false, false);
    CHECK(rtc->encoding.mirrored && manager.video_mirror().local_preview);
    CHECK(rtc->encoding.minimum_bitrate == 500);
    manager.quality_level(0, 1);
    CHECK(manager.quality().uplink_level == 1 && rtc->encoding.format.width == 1280);
    CHECK(rtc->encoding.mirrored);
    rtc->fail_encoding = true;
    expect_error(XMAX_RTC_ERROR, [&] {
        manager.video_mirror({sizeof(xmax_video_mirror_config), 0, 1, 0});
    });
    CHECK(manager.video_mirror().local_preview == 1 && manager.video_mirror().remote_view == 0);
    CHECK(manager.video_mirror().published_video == 1 && rtc->encoding.mirrored);
    expect_error(XMAX_RTC_ERROR, [&] { manager.quality_level(0, 4); });
    CHECK(manager.quality().uplink_level == 1);
    rtc->fail_encoding = false;
    manager.quality_level(1, 4);
    CHECK(manager.quality().downlink_level == 4);
    rtc->fail_send = true;
    expect_error(XMAX_RTC_ERROR, [&] { manager.quality_level(1, 3); });
    CHECK(manager.quality().downlink_level == 4);
    rtc->fail_send = false;
    manager.encoding({sizeof(xmax_encoding_config), -1, 80, XMAX_ENCODER_AUTO});
    CHECK(rtc->encoding.minimum_bitrate == 80 && rtc->encoding.maximum_bitrate == 80);
    CHECK(rtc->encoding.mirrored);
    manager.video_mirror({sizeof(xmax_video_mirror_config), 1, 1, 0});
    CHECK(!rtc->encoding.mirrored);
    xmax_point points[]{{50, 50}, {10, 10}, {75, 75}};
    xmax_interaction_frame sample{sizeof(sample), points, 3, 100, 100, 1920, 1080, XMAX_CONTENT_FIT};
    const auto mapped = InteractionCoordinateMapper::map(sample);
    CHECK(mapped.size() == 2 && std::abs(mapped[0].x - .5) < 1e-9 && std::abs(mapped[0].y - .5) < 1e-9);
    manager.submit_interaction(sample);
    manager.state_snapshot(); // Barrier after the queued trajectory sender.
    bool tracks_found = false;
    for (const auto& encoded : rtc->messages) {
        const auto message = json::parse(encoded);
        if (message["event"] == "tracks") {
            tracks_found = true;
            CHECK(message["uid"] == manager.state_snapshot().task_id);
            CHECK(message["tracks"].size() == 2);
            CHECK(message["tracks"][0] == json::array({.5, .5}));
        }
    }
    CHECK(tracks_found && manager.trajectory().size() == 2);
    manager.disconnect(false);
    CHECK(manager.video_mirror().remote_view == 1 && !manager.video_mirror().published_video);
    CHECK(manager.trajectory().empty() && manager.quality().uplink_level == 0);
    expect_error(XMAX_INVALID_STATE, [&] { manager.submit_interaction(sample); });
    sample.points = nullptr;
    expect_error(XMAX_INVALID_ARGUMENT, [&] { InteractionCoordinateMapper::map(sample); });
}

static void interaction_does_not_block_ui() {
    auto rtc = std::make_shared<ControlledRtc>();
    Config config;
    config.key = "test";
    XmaxRealtimeManager manager(std::make_shared<ApiService>(config, std::make_shared<FakeHttp>()),
                                [rtc] { return rtc; });
    manager.prepare({1280, 720, 30});
    manager.start("prompt", "", false, false);
    rtc->sending = false;
    rtc->block_send = true;
    xmax_point point{50, 50};
    xmax_interaction_frame frame{sizeof(frame), &point, 1, 100, 100, 1280, 720, XMAX_CONTENT_FILL};
    manager.submit_interaction(frame);
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (!rtc->sending && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool sender_started = rtc->sending;
    auto submit = std::async(std::launch::async, [&] {
        for (int i = 0; i < 100; ++i) {
            point.x = double(i);
            manager.submit_interaction(frame);
        }
    });
    const bool ui_returned = submit.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    rtc->block_send = false;
    submit.get();
    manager.state_snapshot();
    manager.state_snapshot();
    CHECK(sender_started && ui_returned);
    int count = 0;
    json last;
    {
        std::lock_guard<std::mutex> lock(rtc->mutex);
        for (const auto& text : rtc->messages) {
            auto message = json::parse(text);
            if (message["event"] == "tracks") {
                ++count;
                last = message;
            }
        }
    }
    CHECK(count == 2);
    CHECK(last["tracks"][0][0].get<double>() > .7);
}

static void room_owns_partial_join_cleanup() {
    struct JoinFailure : FakeRtc {
        bool fail = true;
        void join_room(const RtcRoomJoinConfiguration& connection, VideoEncodingConfiguration encoding, bool microphone,
                  RtcEventListener callbacks, const Cancel& cancel) override {
            FakeRtc::join_room(connection, encoding, microphone, std::move(callbacks), cancel);
            require(!fail, XMAX_RTC_ERROR, "Join failed after backend allocation");
        }
    };
    auto rtc = std::make_shared<JoinFailure>();
    RoomController room;
    RtcSessionConnection connection;
    connection.room = "room";
    VideoEncodingConfiguration encoding{{1280, 720, 30}, 500, 2000, XMAX_ENCODER_AUTO};
    room.bind(rtc);
    expect_error(XMAX_RTC_ERROR, [&] { room.join(connection, encoding, false, {}, [] { return false; }); });
    CHECK(!room.joined() && rtc->leaves == 1);
    rtc->fail = false;
    room.bind(rtc);
    room.join(connection, encoding, false, {}, [] { return false; });
    CHECK(room.joined() && rtc->joins == 2);
    room.leave();
    room.leave();
    CHECK(!room.joined() && rtc->leaves == 2);
}

static void independent_timing_and_error_ownership() {
    auto now = Clock::time_point(std::chrono::seconds(1));
    RealtimeTiming timing([&] { return now; });
    timing.begin();
    timing.begin_session();
    CHECK(timing.snapshot().first_frame_ms == -1);
    now += std::chrono::milliseconds(120);
    timing.finish_session();
    timing.begin_join();
    now += std::chrono::milliseconds(70);
    timing.begin_publication();
    auto publication = timing.publication();
    CHECK(RealtimeTiming::published(publication, now + std::chrono::milliseconds(12)));
    CHECK(!RealtimeTiming::published(publication, now + std::chrono::milliseconds(20)));
    now += std::chrono::milliseconds(30);
    timing.finish_join();
    timing.begin_signal();
    now += std::chrono::milliseconds(250);
    timing.finish_signal();
    timing.finish();
    const auto snapshot = timing.snapshot();
    CHECK(snapshot.session_ms == 120 && snapshot.rtc_join_ms == 100);
    CHECK(snapshot.publish_ms == 12 && snapshot.first_frame_ms == 250 && snapshot.total_ms == 470);
    timing.reset_publication();
    timing.begin();
    timing.begin_session();
    timing.begin_join();
    CHECK(!timing.update_publication(publication));
    CHECK(timing.snapshot().publish_ms == -1);

    XmaxRealtimeErrorManager errors;
    const auto secret = XmaxLogger::protect_secret("STRUCTURE_SECRET_SENTINEL");
    errors.record(Error(XMAX_API_ERROR, "STRUCTURE_SECRET_SENTINEL: 拒绝访问", 123, 403));
    const auto details = errors.details();
    CHECK(details.code == XMAX_API_ERROR && details.api_code == 123 && details.http_status == 403);
    CHECK(std::string(details.message).find(*secret) == std::string::npos);
    CHECK(errors.reason() == XMAX_REASON_FAILURE && errors.error());
    errors.reset(XMAX_REASON_ORIENTATION_CHANGED);
    CHECK(!errors.error() && errors.details().code == XMAX_OK);
    CHECK(errors.reason() == XMAX_REASON_ORIENTATION_CHANGED);
}

static void public_configuration() {
    xmax_model_info info{};
    info.struct_size = sizeof(info);
    CHECK(xmax_model_get_info(nullptr, &info) == XMAX_OK);
    CHECK(std::string(info.identifier) == "x2.1" && info.default_camera_format.width == 1920 && info.default_camera_format.height == 1080 && info.format_count == 5);
    CHECK(xmax_model_get_info("x2.1", &info) == XMAX_OK);
    CHECK(xmax_model_get_info("x2.1.1-preview-cn", &info) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_model_get_info("x2.1.1-preview-us", &info) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_model_get_info("unknown", &info) == XMAX_INVALID_ARGUMENT);
    xmax_error_info error{};
    error.struct_size = sizeof(error);
    CHECK(xmax_last_error_info(&error) == XMAX_OK && error.code == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_last_error_info(&error) == XMAX_OK && error.code == XMAX_INVALID_ARGUMENT);
    xmax::client client(xmax::XmaxConfiguration{"", xmax::XmaxEnvironment::global});
    auto realtime = client.create_realtime(xmax::RealtimeConfiguration{xmax::RealtimeModel::x2_2});
    auto overseas = client.create_realtime("preview-custom");
    overseas.prepare({1280, 720, 30});
    CHECK(overseas.state().connection_state == xmax::realtime_connection_state::ready);
    CHECK(realtime.camera_format().width == 0);
    realtime.prepare({1280, 720, 30});
    const auto state = realtime.state();
    CHECK(state.connection_state == xmax::realtime_connection_state::ready && !state.reason);
}

int main() {
    try {
        model_and_environment();
        flash_model(RealtimeModelDefinition::parse("x2.1-flash"), "x2.1-flash", "X2.1-Flash");
        flash_model(xmax::RealtimeModel::x2_2_flash, "x2.2-flash", "X2.2-Flash");
        error_details();
        camera_configuration();
        manual_quality_and_interaction();
        public_configuration();
        independent_timing_and_error_ownership();
        room_owns_partial_join_cleanup();
        interaction_does_not_block_ui();
        std::cout << "Alignment contract tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
