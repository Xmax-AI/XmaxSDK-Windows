//
//  rtc_provider_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/NativeRtcManager.hpp"
#include "Foundation/RTC/RtcFactory.hpp"
#include "Foundation/RTC/TRTC/TrtcVideoBuffer.hpp"
#include "Service/Realtime/RealtimeSessionService.hpp"
#include "Stream/Encoding/EncodingController.hpp"
#include "Stream/Room/MessageCodec.hpp"
#include "Stream/Room/RoomMessageSender.hpp"
#include "TestSupport.hpp"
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
                    extra["rtc_app_id"] = realtime_rtc_app_id;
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
                    parse_connection({{"sessionUid", "s"}, {"modelExtra", malformed}}, provider, true);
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

    using NativeRtcManager::publication;
    using NativeRtcManager::video;

    void initialize(const RtcRoomJoinConfiguration&, VideoEncodingConfiguration) override {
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
 * Checks the provider-specific confirmation rules with borrowed decoder planes and SEI bytes.
 */
void decoded_video_confirmation() {
    std::atomic<bool> lease{false};
    for (const auto& binding : {RtcRoomJoinConfiguration{"app", "room", "user", VeRtcCredentials{}},
                                RtcRoomJoinConfiguration{"app", "room", "user", TrtcCredentials{}}}) {
        std::vector<bool> confirmed;
        std::vector<VideoFrameMetadata> metadata;
        TestEngine engine(lease);
        engine.transport = binding.provider();
        RtcEventListener listener;
        listener.frame = [&](Frame frame) {
            confirmed.push_back(frame.generation_confirmed);
            metadata.push_back(std::move(frame.metadata));
        };
        engine.select_remote_user("bot");
        engine.join_room(binding, {}, false, std::move(listener), running);
        engine.set_video_task("task-live?os=windows");
        engine.publication("bot", "stream", true, true);
        engine.subscribe_remote_video(running, Clock::now() + 1s);

        uint8_t pixels[24]{};
        xmax_video_frame frame{};
        frame.width = frame.height = 4;
        frame.strides[0] = 4;
        frame.strides[1] = frame.strides[2] = 2;
        frame.planes[0] = pixels;
        frame.planes[1] = pixels + 16;
        frame.planes[2] = pixels + 20;
        const uint8_t old[] = "task-old?frameId=0";
        const uint8_t active[] = "task-live?frameId=19";
        engine.video(frame);
        engine.video(frame, old, sizeof(old) - 1);
        engine.video(frame, active, sizeof(active) - 1);
        if (engine.transport == RtcProvider::vertc) {
            CHECK(metadata.size() == 3 && metadata[2].task_id == "task-live" && metadata[2].frame_id == 19);
            engine.video(frame);
            engine.set_video_task("task-next?os=windows");
            engine.video(frame, active, sizeof(active) - 1);
            CHECK((confirmed == std::vector<bool>{false, false, true, true, false}));
        } else {
            CHECK((confirmed == std::vector<bool>{true, true, true}));
            for (const auto& packet : metadata)
                CHECK(packet.task_id.empty() && !packet.frame_id);
        }
    }
}

void lifecycle() {
    std::atomic<bool> lease{false};
    TestEngine engine(lease);
    expect_error(XMAX_INVALID_STATE, [&] { TestEngine blocked(lease); });
    engine.select_remote_user("bot");
    engine.set_remote_audio_volume(0.5f);
    int lost = 0;
    RtcEventListener listener;
    listener.video_unpublished = [&] { ++lost; };
    engine.join_room({}, {}, false, std::move(listener), running);
    CHECK(engine.level == 50);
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
    for (auto provider : {RtcProvider::agora, RtcProvider::trtc, RtcProvider::vertc}) {
        auto create = rtc_factory(provider);
        if (!rtc_available(provider)) {
            expect_error(XMAX_UNSUPPORTED, [&] { create(); });
            continue;
        }
        auto adapter = create();
        CHECK(adapter->provider() == provider);
        adapter->set_remote_audio_volume(0);
        if (provider != RtcProvider::agora && std::getenv("XMAX_TEST_RTC_ENGINES")) {
            // Initialize real external inputs, cancelling before any room credentials are used.
            RtcRoomJoinConfiguration binding{};
            binding.app_id = "1400000000";
            if (provider == RtcProvider::vertc)
                binding.credentials = VeRtcCredentials{};
            else
                binding.credentials = TrtcCredentials{};
            int checks = 0;
            expect_error(XMAX_CANCELLED, [&] {
                adapter->join_room(binding, {{1280, 704, 30}, 500, 2500}, false, {},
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
        session_protocol();
        credentials();
        signaling();
        media();
        decoded_video_confirmation();
        lifecycle();
        std::cout << "RTC provider tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
