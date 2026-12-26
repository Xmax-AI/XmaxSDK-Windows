//
//  rtc_provider_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/Audio/AudioRenderer.hpp"
#include "Foundation/RTC/NativeRtcManager.hpp"
#include "Foundation/RTC/RtcFactory.hpp"
#include "Foundation/RTC/TRTC/TrtcVideoBuffer.hpp"
#include "Service/Realtime/RealtimeSessionService.hpp"
#include "Stream/Encoding/EncodingController.hpp"
#include "Stream/Room/MessageCodec.hpp"
#include "Stream/Room/RoomMessageSender.hpp"
#include "TestSupport.hpp"
#include <algorithm>
#include <cstdlib>
#include <future>
#include <iostream>

using xmax::RtcProvider;
using namespace std::chrono_literals;

namespace {
const Cancel running = [] { return false; };

struct SessionHttp final : Http {
    json create_request;
    json extra;
    json renewal = json::object();
    std::atomic<int> deletes{0};
    std::atomic<int> heartbeats{0};

    HttpResponse request(const HttpRequest& input, const Cancel&) override {
        json data{{"sessionUid", "session-1"}, {"status", "ACTIVE"}};
        if (input.method == "POST") {
            create_request = json::parse(input.body);
            data["modelExtra"] = extra;
            data["userUid"] = "fallback";
        } else if (input.method == "PUT") {
            data["modelExtra"] = renewal;
            ++heartbeats;
        } else if (input.method == "DELETE") {
            ++deletes;
        }
        return {200, json{{"success", true}, {"data", data}}.dump()};
    }
};

/**
 * Checks application IDs before session creation and when the service rotates its credentials.
 */
void rtc_app_ids() {
    CHECK(default_rtc_app_id(RtcProvider::agora) == agora_app_id);
    for (auto provider : {RtcProvider::vertc, RtcProvider::trtc}) {
        const auto expected = provider == RtcProvider::vertc ? vertc_app_id : trtc_app_id;
        CHECK(default_rtc_app_id(provider) == expected);

        auto http = std::make_shared<SessionHttp>();
        Config config;
        config.key = "test";
        config.requested_provider = provider;
        http->extra = {{"provider", provider_identifier(provider)}, {"room_id", "room"},
                       {"rtc_user_id", "user"}, {"room_token", "token"}, {"user_sig", "signature"},
                       {"private_map_key_with_string_room_id", "private"}};
        for (auto environment : {XMAX_ENVIRONMENT_CHINA, XMAX_ENVIRONMENT_GLOBAL}) {
            config.environment = environment;
            for (const auto* model : {"x2.2", "x2.2-flash"}) {
                config.select_model(model);
                RealtimeSessionService service(std::make_shared<ApiService>(config, http));
                http->extra.erase("rtc_app_id");
                CHECK(service.create(running).room.app_id == expected);
                service.close();
                http->extra["rtc_app_id"] = expected;
                CHECK(service.create(running).room.app_id == expected);
                service.close();
            }

            RealtimeSessionService service(std::make_shared<ApiService>(config, http));
            http->extra["rtc_app_id"] = "1600126361";
            CHECK(service.create(running).room.app_id == "1600126361");
            service.bind_credentials([](const auto&) {});
            http->renewal = {{"rtc_app_id", expected}};
            expect_error(XMAX_SESSION_ERROR, [&] { service.heartbeat(running); });
            service.close();
            http->extra["rtc_app_id"] = " ";
            expect_error(XMAX_SESSION_ERROR, [&] { service.create(running); });
            service.close();
        }
    }
}

void session_protocol() {
    for (const auto provider : {RtcProvider::agora, RtcProvider::vertc, RtcProvider::trtc}) {
        for (bool request : {false, true}) {
            if (!request && provider == RtcProvider::trtc)
                continue;
            auto http = std::make_shared<SessionHttp>();
            Config config;
            config.key = "test";
            config.select_model(request                          ? "custom-id"
                                : provider == RtcProvider::vertc ? "x2.0"
                                                                 : "x2.2-flash");
            if (request)
                config.requested_provider = provider;
            CHECK(config.provider() == provider);
            json extra{{"provider", provider_identifier(provider)},
                       {"room_id", "00123"},
                       {"rtc_app_id", "1400000000"},
                       {"rtc_user_id", "user"},
                       {"rtc_bot_id", "bot"}};
            if (provider == RtcProvider::trtc) {
                extra["user_sig"] = "signature";
                extra["private_map_key_with_string_room_id"] = "private";
            } else {
                extra["room_token"] = "token";
                if (provider == RtcProvider::agora)
                    extra["rtc_app_id"] = agora_app_id;
                else {
                    extra["provider"] = "VeRTC";
                    extra["bot_name"] = "ve-bot";
                    if (request)
                        extra["user_id"] = "ve-user";
                }
            }
            http->extra = request ? json(extra.dump()) : extra;
            RealtimeSessionService service(std::make_shared<ApiService>(config, http));
            const auto& room = service.create(running).room;
            CHECK(http->create_request.at("model") == config.server_model());
            CHECK(http->create_request.contains("provider") == request);
            if (request)
                CHECK(http->create_request.at("provider") == provider_identifier(provider));
            CHECK(room.provider() == provider && room.room == "00123");
            CHECK(room.bot == (provider == RtcProvider::vertc ? "ve-bot" : "bot"));
            CHECK(room.user ==
                  (provider == RtcProvider::vertc ? (request ? "ve-user" : "fallback") : "user"));
            if (provider == RtcProvider::trtc) {
                const auto& auth = std::get<TrtcCredentials>(room.credentials);
                CHECK(auth.user_sig == "signature" && auth.private_map_key == "private");
                auto malformed = extra;
                malformed.erase("user_sig");
                expect_error(XMAX_SESSION_ERROR, [&] {
                    parse_connection(
                        {{"sessionUid", "s"}, {"modelExtra", malformed}},
                        provider,
                        true
                    );
                });
            } else
                CHECK(room.room_token() == "token");
            service.close();
            if (request) {
                extra["provider"] = "different";
                http->extra = extra;
                expect_error(XMAX_SESSION_ERROR, [&] { service.create(running); });
                service.close();
                CHECK(http->deletes == 2);
            }
        }
    }
}

void credentials() {
    auto http = std::make_shared<SessionHttp>();
    Config config;
    config.key = "test";
    config.requested_provider = RtcProvider::vertc;
    http->extra = {{"room_id", "room"}, {"rtc_app_id", "app"}, {"room_token", "first"}};
    RealtimeSessionService service(std::make_shared<ApiService>(config, http));
    service.create(running);
    std::promise<std::string> updated;
    auto value = updated.get_future();
    auto expire = service.bind_credentials([&](const auto& room) { updated.set_value(room.room_token()); });
    http->renewal = json{{"room_token", "second"}}.dump();
    service.heartbeat(running);
    CHECK(value.get() == "second");
    http->renewal = {{"room_id", "other"}};
    expect_error(XMAX_SESSION_ERROR, [&] { service.heartbeat(running); });
    service.close();

    service.create(running);
    std::promise<std::string> forced;
    auto token = forced.get_future();
    auto renew = service.bind_credentials([&](const auto& room) { forced.set_value(room.room_token()); });
    http->renewal = json::object();
    expire();
    const auto before = http->heartbeats.load();
    service.start_heartbeat(0, std::chrono::hours(1), [&](Error) { forced.set_value("failure"); });
    auto limit = Clock::now() + 2s;
    while (http->heartbeats == before && Clock::now() < limit)
        std::this_thread::sleep_for(1ms);
    CHECK(http->heartbeats == before + 1);
    CHECK(token.wait_for(20ms) == std::future_status::timeout);
    renew();
    CHECK(token.wait_for(2s) == std::future_status::ready);
    CHECK(token.get() == "first" && http->heartbeats == before + 2);
    service.close();
    renew();
}

struct VeSender final : FakeRtc {
    RtcProvider provider() const noexcept override {
        return RtcProvider::vertc;
    }
};

void signaling() {
    const json body{{"event", "start"}, {"prompt", std::string(1730, 'a') + "✨"}};
    for (auto provider : {RtcProvider::agora, RtcProvider::trtc}) {
        RoomMessageDecoder decoder;
        const auto parts = encode_message(body.dump(), "event-1", provider);
        CHECK(parts.size() > 1);
        std::optional<json> result;
        for (const auto& packet : parts) {
            const auto event = json::parse(packet).at("event");
            CHECK(event == (provider == RtcProvider::trtc ? "__trtc_chunk__" : "__agora_chunk__"));
            CHECK(packet.size() <= 1000);
            result = decoder.decode("sender", packet);
        }
        CHECK(result && *result == body);
    }
    RoomMessageSender sender;
    auto rtc = std::make_shared<VeSender>();
    const json large{{"data", std::string(40000, 'v')}};
    auto sent = sender.enqueue(rtc, large, running);
    CHECK(sent.wait_for(2s) == std::future_status::ready);
    sent.get();
    CHECK(rtc->messages.size() == 1 && json::parse(rtc->messages.front()) == large);
    expect_error(XMAX_INVALID_ARGUMENT,
                 [&] { encode_message(json(std::string(65536, 'v')).dump(), "id", RtcProvider::vertc); });
}

void trtc_pixel_packing() {
    std::vector<uint8_t> packed;
    for (auto format : {XMAX_NV12, XMAX_I420, XMAX_BGRA}) {
        for (unsigned width : {2u, 6u, 8u, 10u, 14u, 16u, 18u, 30u, 32u, 34u, 62u, 64u, 70u}) {
            Frame frame;
            frame.width = width;
            frame.height = 10;
            frame.format = format;
            for (unsigned p = 0; p < (format == XMAX_BGRA ? 1u : format == XMAX_NV12 ? 2u : 3u); ++p) {
                const auto active = format == XMAX_BGRA        ? width * 4
                                    : p && format == XMAX_I420 ? width / 2
                                                               : width;
                const auto rows = p == 0 ? frame.height : frame.height / 2;
                frame.strides[p] = active + 3 + 2 * p;
                auto& bytes = frame.planes[p];
                bytes.resize((rows - 1) * frame.strides[p] + active);
                for (size_t i = 0; i < bytes.size(); ++i)
                    bytes[i] = uint8_t(i * 73 + i / 7 + 53 * p);
            }
            const auto pixels = width * frame.height;
            for (bool mirror : {false, true}) {
                pack_trtc_video(frame, mirror, packed);
                CHECK(packed.size() == pixels * 3 / 2);
                for (unsigned y = 0; y < frame.height; y += 2) {
                    for (unsigned x = 0; x < width; x += 2) {
                        int b = 0, g = 0, r = 0;
                        for (unsigned dy = 0; dy < 2; ++dy) {
                            const auto* row = frame.planes[0].data() + (y + dy) * frame.strides[0];
                            for (unsigned dx = 0; dx < 2; ++dx) {
                                const auto src = mirror ? width - 1 - x - dx : x + dx;
                                int luma = row[src];
                                if (format == XMAX_BGRA) {
                                    const auto* color = row + 4 * src;
                                    b += color[0];
                                    g += color[1];
                                    r += color[2];
                                    luma = 16 + (25 * color[0] + 129 * color[1] + 66 * color[2] + 128) / 256;
                                }
                                CHECK(packed[(y + dy) * width + x + dx] == luma);
                            }
                        }
                        const auto index = y / 2 * (width / 2) + x / 2;
                        const auto src = mirror ? width / 2 - 1 - x / 2 : x / 2;
                        const auto u = packed[pixels + index];
                        const auto v = packed[pixels + pixels / 4 + index];
                        if (format == XMAX_BGRA) {
                            CHECK(u == (131584 + 112 * b - 74 * g - 38 * r) / 1024);
                            CHECK(v == (131584 - 18 * b - 94 * g + 112 * r) / 1024);
                        } else if (format == XMAX_NV12) {
                            const auto off = y / 2 * frame.strides[1] + 2 * src;
                            CHECK(u == frame.planes[1][off] && v == frame.planes[1][off + 1]);
                        } else {
                            CHECK(u == frame.planes[1][y / 2 * frame.strides[1] + src]);
                            CHECK(v == frame.planes[2][y / 2 * frame.strides[2] + src]);
                        }
                    }
                }
            }
        }
    }
}

void media() {
    EncodingController encoding(200000);
    encoding.provider(RtcProvider::trtc);
    const auto first = encoding.resolve({1280, 704, 30}, 1);
    const auto last = encoding.resolve({1280, 704, 30}, 5);
    CHECK(last.format.width == 1280 && last.format.height == 704 && last.format.fps < first.format.fps);
    CHECK(last.maximum_bitrate == first.maximum_bitrate);
    encoding.provider(RtcProvider::vertc);
    CHECK(encoding.resolve({1280, 704, 30}, 5).format.width == 640);

    Frame source;
    source.width = 4;
    source.height = 2;
    source.format = XMAX_NV12;
    source.strides[0] = source.strides[1] = 6;
    source.planes[0] = {1, 2, 3, 4, 0, 0, 5, 6, 7, 8, 0, 0};
    source.planes[1] = {9, 11, 10, 12, 0, 0};
    std::vector<uint8_t> result;
    pack_trtc_video(source, false, result);
    CHECK(result == std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
    pack_trtc_video(source, true, result);
    CHECK(result == std::vector<uint8_t>({4, 3, 2, 1, 8, 7, 6, 5, 10, 9, 12, 11}));
    source.format = XMAX_I420;
    source.planes[1] = {9, 10};
    source.planes[2] = {11, 12};
    source.strides[1] = source.strides[2] = 2;
    pack_trtc_video(source, false, result);
    CHECK(result == std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
    source.format = XMAX_BGRA;
    source.planes[0].assign(32, 255);
    source.strides[0] = 16;
    pack_trtc_video(source, false, result);
    CHECK(result[0] == 235 && result[8] == 128 && result[10] == 128);
}

struct TestEngine final : NativeRtcManager {
    RtcProvider provider() const noexcept override {
        return transport;
    }

    explicit TestEngine(std::atomic<bool>& lease) : NativeRtcManager(lease) {
    }

    ~TestEngine() override {
        leave_room();
    }

    using NativeRtcManager::audio;
    using NativeRtcManager::failed;
    using NativeRtcManager::publication;
    using NativeRtcManager::video;

    void initialize_engine(const std::string&) override {
    }

    void enter_room(const RtcRoomJoinConfiguration&) override {
        joined();
    }

    void publish(bool) override {
        published();
    }

    void send_room_message(const std::string&) override {
    }

    void push_external_video_frame(const Frame&) override {
    }

    void configure_video_encoding(VideoEncodingConfiguration) override {
    }

    void set_playback_volume(int percent) override {
        level = percent;
    }

    void receive_audio(const std::string& id, bool enabled) override {
        if (enabled)
            audio_ready.set_value(id);
    }

    void receive_video(const std::string& id, bool enabled) override {
        video_id = enabled ? id : "";
    }

    void close() noexcept override {
    }

    int level = -1;
    /** The provider whose decoded-frame contract the probe exercises. */
    RtcProvider transport = RtcProvider::agora;
    std::string video_id;
    std::promise<std::string> audio_ready;
};

/**
 * Checks BGRA output and provider-specific confirmation with padded I420 planes and SEI bytes.
 */
void decoded_video_confirmation() {
    std::atomic<bool> lease{false};
    for (const auto& binding : {RtcRoomJoinConfiguration{"app", "room", "user", VeRtcCredentials{}},
                                RtcRoomJoinConfiguration{"app", "room", "user", TrtcCredentials{}}}) {
        std::vector<bool> confirmed;
        std::vector<Frame> results;
        TestEngine engine(lease);
        engine.transport = binding.provider();
        RtcEventListener listener;
        const auto timing = std::make_shared<RtcRemoteVideoTiming>();
        listener.remote_timing = timing;
        listener.frame = [&](Frame frame) {
            confirmed.push_back(frame.generation_confirmed);
            results.push_back(std::move(frame));
        };
        engine.select_remote_user("bot");
        engine.join_room(binding, std::move(listener), running);
        engine.set_video_task("task-live?os=windows");
        timing->begin(Clock::now());
        engine.publication("bot", "stream", true, true);
        engine.subscribe_remote_video(running, Clock::now() + 1s);

        // The top-left pixel is white and the bottom-right pixel is red in limited-range I420.
        uint8_t luma[24]{};
        uint8_t u[8]{128, 128, 0, 0, 128, 90};
        uint8_t v[6]{128, 128, 0, 128, 240};
        luma[0] = 235;
        luma[21] = 81;
        xmax_video_frame frame{};
        frame.width = frame.height = 4;
        frame.timestamp_us = 123456;
        frame.strides[0] = 6;
        frame.strides[1] = 4;
        frame.strides[2] = 3;
        frame.planes[0] = luma;
        frame.planes[1] = u;
        frame.planes[2] = v;
        const uint8_t old[] = "task-old?frameId=0";
        const uint8_t active[] = "task-live?frameId=19";
        engine.video(frame);
        engine.video(frame, old, sizeof(old) - 1);
        CHECK(timing->pending() == (engine.transport == RtcProvider::vertc));
        engine.video(frame, active, sizeof(active) - 1);
        CHECK(!timing->pending());
        const auto metrics = timing->finish();
        CHECK(metrics.publication && metrics.subscription && metrics.decoded);
        CHECK(metrics.confirmation.has_value() == (engine.transport == RtcProvider::vertc));
        if (engine.transport == RtcProvider::vertc) {
            CHECK(results.size() == 3 && results[2].metadata.task_id == "task-live" &&
                  results[2].metadata.frame_id == 19);
            engine.video(frame);
            engine.set_video_task("task-next?os=windows");
            engine.video(frame, active, sizeof(active) - 1);
            CHECK((confirmed == std::vector<bool>{false, false, true, true, false}));
        } else {
            CHECK((confirmed == std::vector<bool>{true, true, true}));
            for (const auto& result : results)
                CHECK(result.metadata.task_id.empty() && !result.metadata.frame_id);
        }
        luma[0] = u[5] = v[4] = 0;
        for (const auto& result : results) {
            CHECK(result.format == XMAX_BGRA);
            CHECK(result.width == 4 && result.height == 4);
            if (engine.transport == RtcProvider::vertc)
                CHECK(result.timestamp_us == 123456);
            CHECK(result.strides[0] == 16 && result.planes[0].size() == 64);
            const auto& pixels = result.planes[0];
            CHECK(pixels[0] == 255 && pixels[1] == 255 && pixels[2] == 255 && pixels[3] == 255);
            CHECK(pixels[60] == 0 && pixels[61] == 0 && pixels[62] == 255 && pixels[63] == 255);
        }
    }
}

/**
 * Replays TRTC's pre-mix timestamp wrap while decoded video advances past the playback jump limit.
 */
void trtc_render_clock() {
    std::atomic<bool> lease{false};
    TestEngine engine(lease);
    engine.transport = RtcProvider::trtc;
    std::vector<int64_t> timestamps;
    RtcEventListener listener;
    listener.frame = [&](Frame frame) { timestamps.push_back(frame.timestamp_us / 1000); };
    listener.audio = [&](AudioFrame frame) { timestamps.push_back(frame.render_time_ms); };
    engine.select_remote_user("bot");
    engine.join_room({"app", "room", "user", TrtcCredentials{}}, std::move(listener), running);
    engine.publication("bot", "bot", true, true);
    engine.subscribe_remote_video(running, Clock::now() + 1s);
    engine.observe_remote_media(true);
    engine.subscribe_remote_audio(true);

    uint8_t pixels[6]{};
    xmax_video_frame video{};
    video.width = video.height = 2;
    video.strides[0] = 2;
    video.strides[1] = video.strides[2] = 1;
    video.planes[0] = pixels;
    video.planes[1] = pixels + 4;
    video.planes[2] = pixels + 5;
    int16_t samples[960]{};
    const auto before = playback_now_us() / 1000;
    video.timestamp_us = 2400000;
    for (const auto stamp : {95u, 4294967236u, 4294967276u, 1u, 2u}) {
        engine.video(video);
        engine.audio(samples, sizeof(samples), 48000, 1, stamp);
        video.timestamp_us += 40000;
    }
    const auto after = playback_now_us() / 1000;
    CHECK(timestamps.size() == 10);
    CHECK(std::is_sorted(timestamps.begin(), timestamps.end()));
    CHECK(timestamps.front() >= before && timestamps.back() <= after);
}

void lifecycle() {
    std::atomic<bool> lease{false};
    TestEngine engine(lease);
    expect_error(XMAX_INVALID_STATE, [&] { TestEngine blocked(lease); });
    engine.select_remote_user("bot");
    engine.set_remote_audio_volume(0.5f);
    int lost = 0;
    int published = 0;
    RtcEventListener listener;
    listener.published = [&] { ++published; };
    listener.video_unpublished = [&] { ++lost; };
    engine.join_room({}, std::move(listener), running);
    CHECK(engine.level == 50 && published == 0);
    engine.publish(false);
    CHECK(published == 1);
    engine.publication("other", "ignored", true, true);
    expect_error(XMAX_TIMEOUT, [&] { engine.subscribe_remote_video(running, Clock::now()); });
    engine.publication("bot", "video", true, true);
    engine.subscribe_remote_video(running, Clock::now() + 1s);
    CHECK(engine.video_id == "video");
    engine.subscribe_remote_audio(true);
    auto subscribed = engine.audio_ready.get_future();
    engine.publication("bot", "microphone", false, true);
    CHECK(subscribed.wait_for(2s) == std::future_status::ready && subscribed.get() == "microphone");
    engine.publication("bot", "video", true, false);
    CHECK(lost == 1);
    engine.unsubscribe_remote_video();
    engine.leave_room();
    CHECK(!lease);
    TestEngine failed_engine(lease);
    failed_engine.failed("initialize", -1);
    expect_error(XMAX_RTC_ERROR, [&] { failed_engine.join_room({}, {}, running); });
    CHECK(!lease);
    for (auto provider : {RtcProvider::agora, RtcProvider::trtc, RtcProvider::vertc}) {
        auto create = rtc_factory(provider);
        if (!rtc_available(provider)) {
            expect_error(XMAX_UNSUPPORTED, [&] { create(); });
            continue;
        }
        auto adapter = create();
        CHECK(adapter->provider() == provider);
        adapter->set_remote_audio_volume(0);
        if (std::getenv("XMAX_TEST_RTC_ENGINES")) {
            // Initialize real external inputs, cancelling before any room credentials are used.
            RtcRoomJoinConfiguration binding{};
            binding.app_id = default_rtc_app_id(provider);
            adapter->initialize_engine(binding.app_id);
            if (provider == RtcProvider::agora) {
                adapter->leave_room();
                std::cout << "Initialized and released agora before room entry\n";
                continue;
            }
            if (provider == RtcProvider::vertc)
                binding.credentials = VeRtcCredentials{};
            else
                binding.credentials = TrtcCredentials{};
            int checks = 0;
            expect_error(XMAX_CANCELLED, [&] {
                adapter->join_room(binding, {},
                                   [&] { return ++checks >= 2; });
            });
            CHECK(checks == 2);
            std::cout << "Initialized and released " << provider_identifier(provider)
                      << " before room entry\n";
        }
        adapter->leave_room();
    }
}
} // namespace

int main() {
    try {
        rtc_app_ids();
        session_protocol();
        credentials();
        signaling();
        trtc_pixel_packing();
        media();
        decoded_video_confirmation();
        trtc_render_clock();
        lifecycle();
        std::cout << "RTC provider tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
