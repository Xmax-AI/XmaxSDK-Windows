//
//  layer_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Media/MediaController.hpp"
#include "Render/RenderController.hpp"
#include "Service/Realtime/RealtimeSessionService.hpp"
#include "Stream/StreamController.hpp"
#include "TestSupport.hpp"
#include <future>
#include <iostream>

struct ByteHttp : Http {
    HttpResponse response{200, R"({"success":true,"data":{"value":42}})"};
    HttpRequest received;
    int calls = 0;
    HttpResponse request(const HttpRequest& request, const Cancel&) override {
        received = request;
        ++calls;
        return response;
    }
};
static void api_transport_boundary() {
    auto http = std::make_shared<ByteHttp>();
    Config config;
    config.key = "test-key";
    config.model = "x2.1";
    config.environment = XMAX_ENVIRONMENT_GLOBAL;
    config.timeout_ms = 2345;
    ApiService api(config, http);
    const json body{{"prompt", "你好✨"}};
    CHECK(api.request("POST", "/media", &body, [] { return false; })["value"] == 42);
    CHECK(http->received.url == "https://api.xmax.cloud/open/api/v1/media");
    CHECK(http->received.method == "POST" && http->received.timeout_ms == 2345);
    CHECK(json::parse(http->received.body) == body);
    CHECK(std::find(http->received.headers.begin(), http->received.headers.end(),
                    std::make_pair(std::string("X-Api-Key"), std::string("test-key"))) !=
          http->received.headers.end());
    for (const auto& response : std::vector<HttpResponse>{{503, "unavailable"},
                                                          {200, "not JSON"},
                                                          {200, R"({"success":false,"data":{}})"},
                                                          {200, R"({"success":"true","data":{}})"},
                                                          {200, R"({"success":true})"}}) {
        http->response = response;
        expect_error(XMAX_API_ERROR, [&] { api.request("GET", "/media", nullptr, [] { return false; }); });
    }
    const auto count = http->calls;
    expect_error(XMAX_CANCELLED, [&] { api.request("GET", "/media", nullptr, [] { return true; }); });
    CHECK(http->calls == count);
}
static void service_rollback_ownership() {
    auto http = std::make_shared<FakeHttp>();
    Config config;
    config.key = "test";
    RealtimeSessionService service(std::make_shared<ApiService>(config, http));
    http->malformed = true;
    expect_error(XMAX_SESSION_ERROR, [&] { service.create([] { return false; }); });
    CHECK(service.active().id == "session-1");
    service.close();
    service.close();
    CHECK(http->count("DELETE /session/session-1") == 1);
    http->malformed = false;
    service.create([] { return false; });
    http->close_failure = true;
    expect_error(XMAX_NETWORK_ERROR, [&] { service.close(); });
    CHECK(service.active().id.empty());
}
static void stream_without_core() {
    auto rtc = std::make_shared<FakeRtc>();
    StreamController stream([rtc] { return rtc; });
    const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 1080, 30});
    stream.allocate();
    stream.initialize_engine();
    const auto cancel = [] { return false; };
    stream.join({"app", "room", "user", "token", "bot"}, {}, cancel);
    stream.publish(video_settings, true);
    CHECK(rtc->encoding.format.width == 1728 && rtc->encoding.format.height == 972 && rtc->encoding.format.fps == 24);
    CHECK(rtc->encoding.minimum_bitrate == 500);
    CHECK(rtc->audio_published && rtc->remote_volume == 0 && rtc->observing_media);
    stream.start("角色✨", "https://ref", true, true, cancel);
    const auto task = stream.task();
    stream.update("updated", "", false, cancel);
    stream.heartbeat(cancel);
    stream.push(Frame{});
    CHECK(rtc->pushes == 1);
    stream.stop();
    stream.push(Frame{});
    stream.stop();
    CHECK(rtc->pushes == 1 && rtc->leaves == 1);
    CHECK(rtc->messages_count() == 4);
    CHECK(json::parse(rtc->messages[0])["event"] == "start");
    CHECK(json::parse(rtc->messages[1])["uid"] == task);
    CHECK(json::parse(rtc->messages[2])["event"] == "heartbeat");
    CHECK(json::parse(rtc->messages[3])["event"] == "stop");
    CHECK(stream.task().empty());
}

/**
 * Captures the metadata at the point where an adapter submits each input frame.
 */
struct MarkedVideoRtc : FakeRtc {

    /**
     * The most recent payload, empty for a frame without a generation task.
     */
    std::string marking;

    /**
     * Whether the next native submission should fail after reserving its frame ID.
     */
    bool reject_next = false;

    /**
     * Records the exact bytes received by the transport.
     */
    void push_external_video_frame(
        const Frame&
    ) override {
        const auto payload = video_frames_.next();
        marking.assign(payload.bytes.begin(), payload.bytes.begin() + payload.size);
        if (std::exchange(reject_next, false))
            throw Error(XMAX_RTC_ERROR, "Rejected video frame");
    }
};

/**
 * Checks the numbering of submitted frames across generation and connection boundaries.
 */
static void generation_frame_ids() {
    auto rtc = std::make_shared<MarkedVideoRtc>();
    StreamController stream([rtc] { return rtc; });
    const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 1080, 30});
    stream.allocate();
    stream.initialize_engine();
    const auto cancel = [] { return false; };
    stream.join({"app", "room", "user", "token", "bot"}, {}, cancel);
    stream.publish(video_settings, false);
    stream.push(Frame{});
    CHECK(rtc->marking.empty());

    expect_error(XMAX_TIMEOUT, [&] { stream.start("p", "", false, true, cancel, Clock::now()); });
    stream.push(Frame{});
    CHECK(rtc->marking.empty());

    stream.start("p", "", false, true, cancel);
    const auto task = stream.task();
    const auto prefix = task + "&ai_generated=true&provider=xmax&frameId=";
    CHECK(task.substr(task.find('?')) == "?os=windows");
    CHECK(json::parse(rtc->messages.front())["uid"] == task);
    stream.push(Frame{});
    CHECK(rtc->marking == prefix + "0");
    stream.update("updated", "", false, cancel);
    stream.push(Frame{});
    CHECK(rtc->marking == prefix + "1");
    rtc->reject_next = true;
    stream.push(Frame{});
    CHECK(rtc->marking == prefix + "2");
    stream.push(Frame{});
    CHECK(rtc->marking == prefix + "3");

    stream.stop_generation(cancel);
    stream.push(Frame{});
    CHECK(rtc->marking.empty());
    stream.start("another", "", false, true, cancel);
    CHECK(stream.task() != task);
    stream.push(Frame{});
    CHECK(rtc->marking == stream.task() + "&ai_generated=true&provider=xmax&frameId=0");
    stream.stop();
    rtc->push_external_video_frame(Frame{});
    CHECK(rtc->marking.empty());
}

/**
 * Simulates independent RTC rejections without involving a capture device.
 */
struct RejectingRtc final : FakeRtc {

    /**
     * The result of video submissions until changed by the test.
     */
    xmax_result video_result = XMAX_OK;

    /**
     * Whether the transport rejects audio submissions.
     */
    bool reject_audio = false;

    /**
     * Counts accepted video frames separately from failures.
     */
    void push_external_video_frame(
        const Frame& frame
    ) override {
        if (video_result != XMAX_OK)
            throw Error(video_result, "Video submission failed");
        FakeRtc::push_external_video_frame(frame);
    }

    /**
     * Records only packets accepted by the transport.
     */
    void push_external_audio_frame(
        const ExternalAudioPacket& packet
    ) override {
        if (reject_audio)
            throw Error(XMAX_RTC_ERROR, "Audio submission failed");
        FakeRtc::push_external_audio_frame(packet);
    }
};

/**
 * Checks that a successful packet resets only its own track and a new room starts clean.
 */
static void frame_rejection_recovery() {
    auto rtc = std::make_shared<RejectingRtc>();
    StreamController stream([rtc] { return rtc; });
    std::vector<xmax_result> failures;
    RtcEventListener listener;
    listener.failure = [&](Error error) { failures.push_back(error.code); };
    const auto join = [&] {
        const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 1080, 30});
        stream.allocate();
        stream.initialize_engine();
        stream.join(
            {"app", "room", "user", "token", "bot"},
            listener,
            [] { return false; }
        );
        stream.publish(video_settings, true);
    };
    join();
    rtc->video_result = XMAX_MEDIA_ERROR;
    expect_error(XMAX_MEDIA_ERROR, [&] { stream.push(Frame{}); });
    rtc->video_result = XMAX_RTC_ERROR;
    rtc->reject_audio = true;
    for (int i = 0; i < 2; ++i) {
        stream.push(Frame{});
        stream.push_audio({});
    }
    stream.push_audio({});
    CHECK(failures.empty());
    std::this_thread::sleep_for(std::chrono::seconds(1));
    rtc->reject_audio = false;
    stream.push_audio({});
    rtc->reject_audio = true;
    stream.push_audio({});
    CHECK(rtc->audio_packets.size() == 1 && failures.empty());
    stream.push(Frame{});
    stream.push(Frame{});
    stream.push_audio({});
    CHECK(failures == std::vector<xmax_result>{XMAX_RTC_ERROR});

    stream.stop();
    join();
    stream.push(Frame{});
    rtc->video_result = XMAX_OK;
    stream.push(Frame{});
    CHECK(rtc->pushes == 1 && failures.size() == 1);

    stream.push_audio({});
    stream.push_audio({});
    stream.audio_publication(false);
    std::this_thread::sleep_for(std::chrono::seconds(1));
    stream.audio_publication(true);
    stream.push_audio({});
    CHECK(failures.size() == 1);
    stream.stop();
}

/**
 * Checks the byte limit when the decimal ID grows by one digit.
 */
static void frame_metadata_capacity() {
    RtcVideoFrameSequence sequence;
    const std::string suffix = "?ai_generated=true&provider=xmax&frameId=0";
    const std::string task(RtcVideoFrameSequence::max_size - suffix.size(), 'a');
    sequence.reset(task);
    const auto first = sequence.next();
    CHECK(first.size == RtcVideoFrameSequence::max_size);
    CHECK(std::string(first.bytes.begin(), first.bytes.end()) == task + suffix);
    for (int id = 1; id < 10; ++id)
        CHECK(sequence.next().size == RtcVideoFrameSequence::max_size);
    CHECK(sequence.next().size == 0);
    sequence.reset(task + "a");
    CHECK(sequence.next().size == 0);
}

/**
 * Checks plain and legacy task metadata, including reuse of the same RTC room.
 */
static void result_task_confirmation() {
    RtcVideoFrameSequence frames;
    Frame frame;
    const auto confirm = [&](const std::string& text) {
        frames.read_result(
            frame,
            reinterpret_cast<const uint8_t*>(text.data()),
            static_cast<int>(text.size())
        );
        return frame.generation_confirmed;
    };

    CHECK(!confirm("task-first"));
    frames.reset("task-first?os=windows");
    CHECK(!confirm(""));
    CHECK(!confirm("task-first-extra?frameId=0"));
    CHECK(!confirm("task-other?taskId=task-first"));
    CHECK(!confirm("task-first?os=ios#fragment"));
    CHECK(!confirm("task-first?" + std::string(128, 'x')));
    CHECK(!confirm(R"({"frameId":0})"));
    CHECK(!confirm(R"({"taskId":5})"));
    CHECK(!confirm("{"));
    CHECK(confirm("task-first?os=ios&frameId=19"));
    CHECK(frame.metadata.task_id == "task-first?os=ios" && frame.metadata.frame_id == 19);
    CHECK(confirm(""));
    CHECK(frame.metadata.task_id.empty() && !frame.metadata.frame_id);
    CHECK(confirm("task-first?frameId=20&os=ios"));
    CHECK(frame.metadata.task_id == "task-first?os=ios" && frame.metadata.frame_id == 20);

    frames.reset("task-second?os=windows");
    CHECK(!confirm("task-first?frameId=0"));
    CHECK(!confirm(R"({"taskId":"task-first","frameId":0})"));
    CHECK(frame.metadata.task_id == "task-first" && frame.metadata.frame_id == 0);
    CHECK(confirm(R"({"taskId":"task-second?os=android","frameId":"unknown"})"));
    CHECK(frame.metadata.task_id == "task-second?os=android" && !frame.metadata.frame_id);
    frames.reset("task-third?os=windows");
    CHECK(confirm("task-third"));
    frames.reset({});
    CHECK(!confirm("task-third"));
}

static void deadline_and_equal_downlink_dimensions() {
    auto rtc = std::make_shared<FakeRtc>();
    StreamController stream([rtc] { return rtc; });
    stream.adaptive(false);
    const auto video_settings = stream.prepare(xmax::RtcProvider::agora, {1920, 240, 90});
    stream.allocate();
    stream.initialize_engine();
    const auto cancel = [] { return false; };
    stream.join({"app", "room", "user", "token", "bot"}, {}, cancel);
    stream.publish(video_settings, false);
    expect_error(XMAX_TIMEOUT, [&] { stream.start("p", "", false, true, cancel, Clock::now()); });
    CHECK(rtc->messages_count() == 0);
    stream.start("p", "", false, true, cancel);
    const auto level = stream.set_quality(1, 5, cancel);
    CHECK(level.quality == 5 && level.width == 1920 && level.height == 240);
    CHECK(rtc->messages_count() == 1);
}
static Frame small_frame(int64_t timestamp) {
    Frame frame;
    frame.width = frame.height = 4;
    frame.timestamp_us = timestamp;
    frame.strides[0] = 16;
    frame.planes[0].assign(64, 42);
    return frame;
}
static void media_without_rtc() {
    MediaController media;
    auto& input = media.external();
    input.prepare({4, 4, 30});
    auto source = small_frame(0);
    input.push(source.view());
    CHECK(input.bound() && !input.requesting());
    Frame received;
    int deliveries = 0;
    input.start([&](const Frame& frame) {
        received = frame;
        ++deliveries;
    });
    source.timestamp_us = 1;
    input.push(source.view());
    source.planes[0][0] = 0;
    CHECK(received.planes[0][0] == 42 && deliveries == 1);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { input.push(source.view()); });
    media.stop();
    CHECK(input.bound() && !input.requesting());
    source.timestamp_us = 2;
    input.push(source.view());
    CHECK(deliveries == 1);
    media.close();
    CHECK(!input.bound());
    expect_error(XMAX_INVALID_STATE, [&] { input.push(source.view()); });
}
static void media_stop_drains_delivery() {
    ExternalVideoController input;
    input.prepare({4, 4, 30});
    std::promise<void> entered, release;
    auto release_future = release.get_future().share();
    input.start([&](const Frame&) {
        entered.set_value();
        release_future.wait();
    });
    auto push = std::async(std::launch::async, [&] { input.push(small_frame(0).view()); });
    entered.get_future().wait();
    auto stop = std::async(std::launch::async, [&] { input.stop(); });
    const auto blocked = stop.wait_for(std::chrono::milliseconds(20));
    release.set_value();
    push.get();
    stop.get();
    CHECK(blocked == std::future_status::timeout);
    CHECK(!input.requesting());
}
static void render_rejects_stale_streams() {
    RenderController render;
    render.beauty(std::nullopt);
    render.mirror(true, false);
    render.bind_local(1);
    render.receive_local(small_frame(0), 1);
    auto local = render.acquire_local_frame();
    CHECK(local && local->presentation_mirrored && local->planes[0][0] == 42);
    render.bind(10);
    render.receive(small_frame(1), 10);
    render.receive(small_frame(33334), 10);
    std::shared_ptr<Frame> held;
    for (int i = 0; i < 1000 && (!held || held->timestamp_us != 33334); ++i) {
        if (auto next = render.acquire_frame()) held = next;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(held && held->timestamp_us == 33334 && !held->presentation_mirrored);

    // Reusing the binding must not let an earlier result satisfy the new task's first-frame wait.
    const auto running = [] { return false; };
    render.media_frames().wait_ready(10, Clock::now(), running);
    render.begin_generation(10);
    expect_error(XMAX_TIMEOUT, [&] { render.wait_displayable_result(10, Clock::now(), running); });

    render.mirror(false, true);
    CHECK(!render.acquire_frame());
    render.unbind(11);
    render.bind(10); // A late join from a cancelled generation cannot reactivate rendering.
    render.receive(small_frame(3), 10);
    CHECK(!render.acquire_frame());
    render.bind(11);
    render.receive(small_frame(4), 11);
    render.receive(small_frame(999), 10); // Old callbacks cannot overwrite the new generation.
    std::shared_ptr<Frame> mirrored;
    for (int i = 0; i < 1000 && !mirrored; ++i) { mirrored = render.acquire_frame(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    CHECK(mirrored->timestamp_us == 4 && mirrored->presentation_mirrored);
    CHECK(!held->presentation_mirrored && local->presentation_mirrored);
    render.unbind(12);
    CHECK(held->timestamp_us == 33334 && held->planes[0][0] == 42);
}
int main() {
    int failures = 0;
    for (auto test : std::vector<std::pair<const char*, void (*)()>>{
             {"API and byte transport boundary", api_transport_boundary},
             {"server allocation ownership", service_rollback_ownership},
             {"stream without Core", stream_without_core},
             {"generation frame IDs", generation_frame_ids},
             {"frame rejection recovery", frame_rejection_recovery},
             {"frame metadata capacity", frame_metadata_capacity},
             {"decoded result task confirmation", result_task_confirmation},
             {"generation deadline and unchanged downlink dimensions", deadline_and_equal_downlink_dimensions},
             {"media without RTC", media_without_rtc},
             {"media delivery draining", media_stop_drains_delivery},
             {"render generation isolation", render_rejects_stale_streams}}) {
        try {
            test.second();
            std::cout << "PASS " << test.first << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << test.first << ": " << error.what() << '\n';
        }
    }
    return failures ? 1 : 0;
}
