#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "Core/Storage/XmaxStorageManager.hpp"
#include "Foundation/RTC/RtcStatsLogger.hpp"
#include "Service/Network/ApiService.hpp"
#include "TestSupport.hpp"
#include <cstring>
#include <iostream>

static std::vector<xmax_log_record> drain() {
    std::vector<xmax_log_record> records;
    xmax_log_record value{};
    while (XmaxLogger::poll(value))
        records.push_back(value);
    return records;
}
static std::string messages(const std::vector<xmax_log_record>& records) {
    std::string text;
    for (const auto& record : records)
        text += std::string(record.message) + "\n";
    return text;
}
static void defaults_and_filtering() {
    CHECK(XmaxLogger::configuration().options == XMAX_LOG_NONE);
    bool evaluated = false;
    XmaxLogger::write(LogCategory::API, XMAX_LOG_ERROR, [&](auto) {
        evaluated = true;
        return "off";
    });
    CHECK(!evaluated && drain().empty());
    XmaxLogger::configure(XMAX_LOG_BUSINESS, XMAX_LOG_ENGLISH);
    CHECK(XmaxLogger::is_enabled(XMAX_LOG_BUSINESS));
    CHECK(!XmaxLogger::is_enabled(0) && !XmaxLogger::is_enabled(XMAX_LOG_ALL));
    XmaxLogger::write(
        LogCategory::RTC, XMAX_LOG_DEBUG,
        [&](auto) {
            evaluated = true;
            return "metrics";
        },
        XMAX_LOG_PERFORMANCE);
    CHECK(!evaluated);
    for (auto level : {XMAX_LOG_DEBUG, XMAX_LOG_INFO, XMAX_LOG_WARNING, XMAX_LOG_ERROR})
        XmaxLogger::write(LogCategory::API, level,
                          [](auto language) { return XmaxLogger::localized(language, "中文", "English"); });
    const auto records = drain();
    CHECK(records.size() == 4);
    for (size_t i = 0; i < records.size(); ++i) {
        CHECK(int(records[i].level) == int(i));
        CHECK(records[i].timestamp_us > 0 && records[i].sequence > 0);
        CHECK(std::string(records[i].message) == "[Xmax][API] English");
    }
    expect_error(XMAX_INVALID_ARGUMENT, [] { XmaxLogger::configure(16, XMAX_LOG_CHINESE); });
    expect_error(XMAX_INVALID_ARGUMENT, [] { XmaxLogger::configure(0, static_cast<xmax_log_language>(5)); });
    CHECK(XmaxLogger::configuration().options == XMAX_LOG_BUSINESS);
}
static void categories_localization_and_bounds() {
    XmaxLogger::configure(XMAX_LOG_ALL, XMAX_LOG_CHINESE);
    for (auto category : {LogCategory::Realtime, LogCategory::RTC, LogCategory::Media, LogCategory::API,
                          LogCategory::Storage, LogCategory::Room, LogCategory::Stream, LogCategory::Render,
                          LogCategory::Interaction, LogCategory::Permission, LogCategory::Timing})
        XmaxLogger::write(category, XMAX_LOG_INFO, [](auto language) {
            return XmaxLogger::localized(language, "第一行\n第二行", "first\nsecond");
        });
    for (const auto& record : drain()) {
        const std::string prefix = std::string("[Xmax][") + record.category + "] ";
        CHECK(std::string(record.message) == prefix + "第一行\n" + prefix + "第二行");
    }
    XmaxLogger::write(LogCategory::Media, XMAX_LOG_INFO, [](auto) {
        std::string text;
        for (int i = 0; i < 4000; ++i)
            text += "摄像头";
        return text;
    });
    auto records = drain();
    CHECK(records.size() == 1 && std::strlen(records[0].message) < sizeof(records[0].message));
    CHECK(std::string(records[0].message).find("[truncated]") != std::string::npos);
    CHECK(!json(std::string(records[0].message)).dump().empty()); // Throws on a split UTF-8 code point.
    XmaxLogger::write(LogCategory::API, XMAX_LOG_INFO,
                      [](auto) { return std::string("one\r\ninjected\0text", 18); });
    CHECK(messages(drain()).find('\r') == std::string::npos);
}
static void redaction() {
    XmaxLogger::configure(XMAX_LOG_ALL, XMAX_LOG_ENGLISH);
    const auto key = XmaxLogger::protect_secret("API_KEY_SENTINEL_92817");
    const auto token = XmaxLogger::protect_secret("RTC_TOKEN_SENTINEL_42317");
    XmaxLogger::write(LogCategory::RTC, XMAX_LOG_ERROR, [](auto) {
        return "Failure API_KEY_SENTINEL_92817 RTC_TOKEN_SENTINEL_42317\nAuthorization: Bearer "
               "UNKNOWN_SENTINEL\n"
               "api_key=OTHER_SENTINEL token=THIRD_SENTINEL\nhttps://cdn.test/a?signature=SIGNED_SENTINEL";
    });
    const auto text = messages(drain());
    for (const auto* secret : {"API_KEY_SENTINEL_92817", "RTC_TOKEN_SENTINEL_42317", "UNKNOWN_SENTINEL",
                               "OTHER_SENTINEL", "THIRD_SENTINEL", "SIGNED_SENTINEL"})
        CHECK(text.find(secret) == std::string::npos);
    const auto body = XmaxLogger::failure_body(
        R"({"message":"API_KEY_SENTINEL_92817 failed","credentials":{"accessKeyId":"HIDDEN"},"nested":{"room_token":"HIDDEN2"},"prompt":"PRIVATE_PROMPT","data":{"value":"PAYLOAD"}})");
    CHECK(body.find("API_KEY_SENTINEL_92817") == std::string::npos &&
          body.find("HIDDEN") == std::string::npos);
    CHECK(body.find("PRIVATE_PROMPT") == std::string::npos && body.find("PAYLOAD") == std::string::npos);
    CHECK(XmaxLogger::failure_body("<html>SECRET</html>").find("SECRET") == std::string::npos);
    CHECK(XmaxLogger::failure_body(R"(["OPAQUE_SECRET"])").find("OPAQUE_SECRET") == std::string::npos);
    CHECK(XmaxLogger::failure_body(R"({"unknownPayload":"OPAQUE_SECRET"})").find("OPAQUE_SECRET") ==
          std::string::npos);
    CHECK(XmaxLogger::failure_body(R"({"error":"{\"token\":\"NESTED_SECRET\"}"})").find("NESTED_SECRET") ==
          std::string::npos);
    CHECK(XmaxLogger::failure_body(std::string(65537, 'a')).find("omitted") != std::string::npos);
    const auto overlapping = XmaxLogger::protect_secret("token");
    const auto punctuation = XmaxLogger::protect_secret("EXOTIC space,quoted\"value");
    const auto overlap =
        XmaxLogger::redact("room_token=UNREGISTERED_SECRET\nAPI-Key=EXOTIC space,quoted\"value");
    CHECK(overlap.find("UNREGISTERED_SECRET") == std::string::npos);
    CHECK(overlap.find("EXOTIC") == std::string::npos && overlap.find("quoted") == std::string::npos);
    const auto malformed = XmaxLogger::redact(std::string("invalid \xff UTF8"));
    CHECK(!json(malformed).dump().empty());
}
struct DiagnosticHttp : Http {
    HttpResponse response{200, R"({"success":true,"data":{"token":"SUCCESS_PAYLOAD_SENTINEL"}})"};
    bool fail = false;
    HttpResponse request(const HttpRequest&, const Cancel&) override {
        if (fail)
            throw Error(XMAX_NETWORK_ERROR, "WinHTTP 12007: DNS lookup failed");
        return response;
    }
};
static void api_diagnostics() {
    XmaxLogger::configure(XMAX_LOG_BUSINESS, XMAX_LOG_ENGLISH);
    auto http = std::make_shared<DiagnosticHttp>();
    ApiService api({"API_KEY_SENTINEL_92817", "x2.1", 15000}, http);
    auto result = api.request("GET", "/sample?api_key=QUERY_SENTINEL", nullptr, [] { return false; });
    CHECK(result["token"] == "SUCCESS_PAYLOAD_SENTINEL");
    auto text = messages(drain());
    CHECK(text.find("GET /sample") != std::string::npos && text.find("Status: 200") != std::string::npos);
    CHECK(text.find("Duration:") != std::string::npos &&
          text.find("SUCCESS_PAYLOAD_SENTINEL") == std::string::npos);
    CHECK(text.find("QUERY_SENTINEL") == std::string::npos);
    http->response = {
        503,
        R"({"success":false,"message":"API_KEY_SENTINEL_92817: backend unavailable","room_token":"TOKEN_SENTINEL"})"};
    expect_error(XMAX_API_ERROR, [&] { api.request("GET", "/failed", nullptr, [] { return false; }); });
    auto records = drain();
    CHECK(records.size() == 1 && records[0].level == XMAX_LOG_ERROR);
    text = messages(records);
    CHECK(text.find("503") != std::string::npos && text.find("backend unavailable") != std::string::npos);
    CHECK(text.find("API_KEY_SENTINEL_92817") == std::string::npos &&
          text.find("TOKEN_SENTINEL") == std::string::npos);
    http->response = {200, R"({"success":false,"message":"business rejection"})"};
    expect_error(XMAX_API_ERROR, [&] { api.request("POST", "/business", nullptr, [] { return false; }); });
    CHECK(messages(drain()).find("business rejection") != std::string::npos);
    http->fail = true;
    expect_error(XMAX_NETWORK_ERROR, [&] { api.request("GET", "/network", nullptr, [] { return false; }); });
    text = messages(drain());
    CHECK(text.find("12007") != std::string::npos && text.find("Request Failed") != std::string::npos);
}
static void rtc_statistics() {
    XmaxLogger::configure(XMAX_LOG_PERFORMANCE, XMAX_LOG_ENGLISH);
    xmax_event e{};
    e.type = XMAX_EVENT_STATISTICS;
    e.width = 1920;
    e.height = 1024;
    e.fps = 29;
    e.bitrate_kbps = 1100;
    e.packet_loss_percent = 2;
    e.e2e_ms = -1;
    e.quality = -1;
    RtcStatsLogger::video(e, 31, 30);
    auto text = messages(drain());
    CHECK(text.find("Capture Frame Rate: 31 fps") != std::string::npos);
    CHECK(text.find("Encode Frame Rate: 30 fps") != std::string::npos);
    e.direction = 1;
    RtcStatsLogger::video(e, -1, 28);
    text = messages(drain());
    CHECK(text.find("Decode Frame Rate: 28 fps") != std::string::npos &&
          text.find("End-to-End Delay: —") != std::string::npos);
    e.type = XMAX_EVENT_PERFORMANCE;
    e.code = 1;
    RtcStatsLogger::event(e);
    auto records = drain();
    CHECK(records.size() == 1 && records[0].level == XMAX_LOG_WARNING);
    auto now = Clock::time_point{};
    RealtimeTiming timing([&] { return now; });
    timing.begin();
    now += std::chrono::microseconds(1250);
    timing.record(RealtimeTiming::submission);
    timing.record(RealtimeTiming::subscription);
    timing.record(RealtimeTiming::first_frame);
    CHECK(drain().empty());
    timing.finish();
    records = drain();
    CHECK(records.size() == 1 && records.front().options == XMAX_LOG_PERFORMANCE);
    text = messages(records);
    CHECK(std::string(records.front().category) == "Timing");
    CHECK(text.find("[Xmax][Timing] Realtime Generation Startup Timing") != std::string::npos);
    CHECK(text.find("Local Stream Preparation: 1.") != std::string::npos);
    CHECK(text.find("Start Signal Submission:") != std::string::npos);
    CHECK(text.find("Remote Stream Subscription:") != std::string::npos);
    CHECK(text.find("First Frame Arrival:") != std::string::npos);
    CHECK(text.find("Session Creation") == std::string::npos);

    XmaxLogger::configure(XMAX_LOG_BUSINESS, XMAX_LOG_CHINESE);
    timing.begin();
    timing.finish();
    CHECK(drain().empty());
    XmaxLogger::configure(XMAX_LOG_PERFORMANCE, XMAX_LOG_CHINESE);
    timing.begin();
    timing.record(RealtimeTiming::first_frame);
    now += std::chrono::milliseconds(40);
    timing.finish();
    CHECK(messages(drain()).find("首帧到达：40.0 ms") != std::string::npos);
    timing.begin();
    timing.failure(Error(XMAX_CANCELLED, "cancelled"));
    CHECK(drain().empty());
    const auto secret = XmaxLogger::protect_secret("TIMING_SECRET_SENTINEL");
    timing.begin();
    timing.record(RealtimeTiming::session);
    now += std::chrono::milliseconds(23);
    timing.failure(Error(XMAX_API_ERROR, "Failed TIMING_SECRET_SENTINEL"));
    text = messages(drain());
    CHECK(text.find("实时生成启动未完成耗时") != std::string::npos);
    CHECK(text.find("├─ 准备本地流") < text.find("├─ 创建会话"));
    CHECK(text.find("├─ 创建会话") != std::string::npos);
    CHECK(text.find("已耗时：23.0 ms") != std::string::npos && text.find("停留阶段：创建会话") != std::string::npos);
    CHECK(text.find("失败原因：") != std::string::npos && text.find(*secret) == std::string::npos);
    CHECK(text.find("RTC 入房") == std::string::npos);
    const auto token = XmaxLogger::protect_secret("RTC_ERROR_TOKEN_SENTINEL");
    const auto error = RtcStatsLogger::error_message(109, "Token expired: RTC_ERROR_TOKEN_SENTINEL");
    CHECK(error.find("109") != std::string::npos && error.find("Token expired") != std::string::npos);
    CHECK(error.find("RTC_ERROR_TOKEN_SENTINEL") == std::string::npos);
}
/**
 * Verifies that remote video intervals reach the listener without increasing startup totals.
 */
static void remote_video_timing() {
    using namespace std::chrono_literals;
    XmaxLogger::configure(XMAX_LOG_PERFORMANCE, XMAX_LOG_CHINESE);
    auto now = Clock::time_point{};
    xmax_realtime_timing received{};
    RealtimeTiming timing(
        [&] { return now; },
        [&](const xmax_realtime_timing& value, const Error*) { received = value; }
    );
    const auto remote = timing.bind_remote();
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    now += 40ms;
    remote->published(now);
    remote->published(now + 1ms);
    remote->subscribed(now, now + 2ms);
    now += 2ms;
    timing.record(RealtimeTiming::first_frame);
    now += 18ms;
    remote->frame(now, false);
    CHECK(remote->pending());
    now += 55ms;
    remote->frame(now, true);
    CHECK(!remote->pending());
    remote->frame(now + 1ms, true);
    timing.finish();
    auto records = drain();
    CHECK(records.size() == 1 && records.front().options == XMAX_LOG_PERFORMANCE);
    auto text = messages(records);
    CHECK(text.find("等待远端发布：40.0 ms") != std::string::npos);
    CHECK(text.find("发起远端订阅：2.0 ms") != std::string::npos);
    CHECK(text.find("首个解码帧到达：18.0 ms") != std::string::npos);
    CHECK(text.find("当前任务首帧确认：55.0 ms") != std::string::npos);
    const auto snapshot = timing.snapshot();
    CHECK(snapshot.remote_stream_wait_ms == 42 && snapshot.first_frame_ms == 73 && snapshot.total_ms == 115);
    CHECK(received.remote_publication_wait_ms == 40 && received.remote_subscription_request_ms == 2);
    CHECK(received.first_decoded_frame_ms == 18 && received.task_first_frame_confirmation_ms == 55);
    CHECK(received.remote_subscription_reused == 0);

    // Agora may retain a binding across tasks. Ignore arrivals predating the new start.
    XmaxLogger::configure(XMAX_LOG_PERFORMANCE, XMAX_LOG_ENGLISH);
    now += 10s;
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    timing.record(RealtimeTiming::first_frame);
    remote->frame(now - 1ms, true);
    now += 12ms;
    remote->frame(now, true);
    timing.finish();
    text = messages(drain());
    CHECK(text.find("Remote Publication Wait: 0.0 ms") != std::string::npos);
    CHECK(text.find("Remote Subscription Request: Already Subscribed") != std::string::npos);
    CHECK(text.find("First Decoded Frame Arrival: 12.0 ms") != std::string::npos);
    CHECK(text.find("Current Task First Frame Confirmation: 0.0 ms") != std::string::npos);
    CHECK(received.remote_subscription_reused == 1 && received.remote_subscription_request_ms < 0);
    CHECK(received.first_decoded_frame_ms == 12 && received.task_first_frame_confirmation_ms == 0);

    // A TRTC callback can arrive during the synchronous renderer binding.
    remote->unsubscribed();
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    remote->frame(now + 1ms, std::nullopt);
    remote->subscribed(now, now + 2ms);
    now += 2ms;
    timing.record(RealtimeTiming::first_frame);
    timing.finish();
    text = messages(drain());
    CHECK(text.find("Remote Subscription Request: 2.0 ms") != std::string::npos);
    CHECK(text.find("First Decoded Frame Arrival: 0.0 ms") != std::string::npos);
    CHECK(text.find("Current Task First Frame Confirmation") == std::string::npos);
    CHECK(received.first_decoded_frame_ms == 0 && received.task_first_frame_confirmation_ms < 0);

    remote->unpublished();
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    timing.failure(Error(XMAX_TIMEOUT, "Publication timed out"));
    text = messages(drain());
    CHECK(text.find("Remote Video Details") == std::string::npos);
    CHECK(text.find("Pending Stage: Remote Stream Subscription") != std::string::npos);
    CHECK(received.remote_subscription_reused < 0 && received.first_decoded_frame_ms < 0);
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    timing.cancel();
    CHECK(!remote->pending() && drain().empty());

    // The listener receives the same measurements with all logging disabled.
    XmaxLogger::configure(XMAX_LOG_NONE, XMAX_LOG_CHINESE);
    timing.begin();
    timing.record(RealtimeTiming::subscription);
    CHECK(remote->pending());
    now += 30ms;
    remote->published(now);
    remote->subscribed(now, now + 3ms);
    now += 3ms;
    timing.record(RealtimeTiming::first_frame);
    now += 4ms;
    remote->frame(now, false);
    now += 5ms;
    remote->frame(now, true);
    timing.finish();
    CHECK(received.remote_publication_wait_ms == 30 && received.remote_subscription_request_ms == 3);
    CHECK(received.first_decoded_frame_ms == 4 && received.task_first_frame_confirmation_ms == 5);
    CHECK(received.remote_subscription_reused == 0 && received.total_ms == 42);
    CHECK(drain().empty());
}

struct DiagnosticStorageHttp : Http {
    bool fail = false;
    HttpResponse request(const HttpRequest& input, const Cancel&) override {
        if (input.url.find("/cos/sts") != std::string::npos) {
            const json credentials{{"accessKeyId", "COS_ID_SENTINEL"},
                                   {"secretAccessKey", "COS_SECRET_SENTINEL"},
                                   {"sessionToken", "COS_TOKEN_SENTINEL"}};
            const json data{{"bucket", "demo-123"},
                            {"region", "ap-test"},
                            {"prefix", "uploads/"},
                            {"credentials", credentials}};
            return {200, json{{"success", true}, {"data", data}}.dump()};
        }
        if (fail)
            throw Error(XMAX_NETWORK_ERROR, "WinHTTP 12030: COS_SECRET_SENTINEL COS_TOKEN_SENTINEL");
        return {200, "", {{"ETag", "etag"}}};
    }
};
static void storage_diagnostics() {
    XmaxLogger::configure(XMAX_LOG_BUSINESS, XMAX_LOG_ENGLISH);
    auto http = std::make_shared<DiagnosticStorageHttp>();
    auto api =
        std::make_shared<ApiService>(Config{"STORAGE_API_KEY_SENTINEL", "x2.1", 15000}, http);
    XmaxStorageManager storage(api);
    const uint8_t bytes[]{1, 2, 3};
    storage.upload_data(bytes, sizeof(bytes), "image.png", "image/png", false);
    auto text = messages(drain());
    CHECK(text.find("[Xmax][Storage]") != std::string::npos && text.find("HTTP 200") != std::string::npos);
    for (const auto* secret :
         {"STORAGE_API_KEY_SENTINEL", "COS_ID_SENTINEL", "COS_SECRET_SENTINEL", "COS_TOKEN_SENTINEL"})
        CHECK(text.find(secret) == std::string::npos);
    http->fail = true;
    try {
        storage.upload_data(bytes, sizeof(bytes), "image.png", "image/png", false);
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == XMAX_NETWORK_ERROR);
        CHECK(std::string(error.what()).find("12030") != std::string::npos);
        CHECK(std::string(error.what()).find("COS_SECRET_SENTINEL") == std::string::npos);
    }
    text = messages(drain());
    CHECK(text.find("12030") != std::string::npos);
    CHECK(text.find("COS_SECRET_SENTINEL") == std::string::npos &&
          text.find("COS_TOKEN_SENTINEL") == std::string::npos);
}
static void lifecycle_and_signal_privacy() {
    XmaxLogger::configure(XMAX_LOG_ALL, XMAX_LOG_ENGLISH);
    auto http = std::make_shared<FakeHttp>();
    struct PublishingRtc final : FakeRtc {
        void subscribe_remote_video(
            const Cancel& cancel,
            Clock::time_point deadline
        ) override {
            const auto& timing = callbacks.remote_timing;
            CHECK(timing && timing->pending());
            timing->published(Clock::now());
            const auto start = Clock::now();
            timing->subscribed(
                start,
                Clock::now()
            );
            timing->frame(
                Clock::now(),
                true
            );
            FakeRtc::subscribe_remote_video(
                cancel,
                deadline
            );
        }
    };
    auto rtc = std::make_shared<PublishingRtc>();
    auto api =
        std::make_shared<ApiService>(Config{"API_KEY_SENTINEL_92817", "x2.1", 15000}, http);
    {
        XmaxRealtimeManager session(api, [rtc] { return rtc; });
        session.prepare({1920, 1024, 30});
        session.start("PRIVATE_PROMPT_SENTINEL", "https://ref.test/a?token=REFERENCE_SENTINEL", false, false);
        session.update("UPDATED_PRIVATE_PROMPT", "", false);
        session.disconnect(true);
    }
    const auto text = messages(drain());
    for (const auto* expected : {"[Xmax][Media]", "[Xmax][Realtime]", "[Xmax][Stream]", "[Xmax][Room]",
                                 "[Xmax][API]", "Realtime Generation Startup Timing", "Remote Video Details",
                                 "First Decoded Frame Arrival", "Current Task First Frame Confirmation"})
        CHECK(text.find(expected) != std::string::npos);
    for (const auto* secret : {"PRIVATE_PROMPT_SENTINEL", "UPDATED_PRIVATE_PROMPT", "REFERENCE_SENTINEL",
                               "API_KEY_SENTINEL_92817"})
        CHECK(text.find(secret) == std::string::npos);

    // The manager forwards the same details through its existing timing event without any logs.
    XmaxLogger::configure(XMAX_LOG_NONE, XMAX_LOG_ENGLISH);
    XmaxRealtimeManager session(api, [] { return std::make_shared<PublishingRtc>(); });
    session.prepare({1920, 1024, 30});
    session.start("offline", "", false, false);
    xmax_event_info info{};
    unsigned completed = 0;
    while (session.poll(info)) {
        if (info.event.type != XMAX_EVENT_TIMING)
            continue;
        const auto& timing = info.timing;
        if (timing.total_ms < 0) {
            CHECK(timing.remote_publication_wait_ms < 0 && timing.remote_subscription_reused < 0);
            continue;
        }
        CHECK(timing.remote_publication_wait_ms >= 0 && timing.remote_subscription_request_ms >= 0);
        CHECK(timing.first_decoded_frame_ms >= 0 && timing.task_first_frame_confirmation_ms >= 0);
        CHECK(timing.remote_subscription_reused == 0 && timing.total_ms == info.event.total_ms);
        ++completed;
    }
    session.disconnect(true);
    CHECK(completed == 1 && drain().empty());
}
static void concurrency_and_bounded_queue() {
    XmaxLogger::configure(XMAX_LOG_ALL, XMAX_LOG_ENGLISH);
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back([] {
            for (int j = 0; j < 100; ++j)
                XmaxLogger::write(LogCategory::Stream, XMAX_LOG_DEBUG, [](auto) { return "concurrent"; });
        });
    for (auto& thread : threads)
        thread.join();
    auto records = drain();
    CHECK(records.size() == 256);
    for (size_t i = 1; i < records.size(); ++i)
        CHECK(records[i].sequence == records[i - 1].sequence + 1);
    XmaxLogger::write(LogCategory::API, XMAX_LOG_ERROR,
                      [](auto) -> std::string { throw std::runtime_error("format failure"); });
    CHECK(drain().empty());
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        while (!stop)
            XmaxLogger::write(LogCategory::API, XMAX_LOG_INFO, [](auto) { return "toggle"; });
    });
    for (int i = 0; i < 50; ++i)
        XmaxLogger::configure(i % 2 ? XMAX_LOG_ALL : XMAX_LOG_NONE, XMAX_LOG_CHINESE);
    XmaxLogger::configure(XMAX_LOG_NONE, XMAX_LOG_ENGLISH);
    stop = true;
    writer.join();
    CHECK(drain().empty());
}
int main() {
    try {
        defaults_and_filtering();
        categories_localization_and_bounds();
        redaction();
        api_diagnostics();
        rtc_statistics();
        remote_video_timing();
        storage_diagnostics();
        lifecycle_and_signal_privacy();
        concurrency_and_bounded_queue();
        std::cout << "Logger filtering, localization, privacy, API/RTC diagnostics, lifecycle and "
                     "concurrency passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
