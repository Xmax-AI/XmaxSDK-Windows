//
//  TestSupport.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Json.hpp"
#include "Foundation/Network/HttpTransport.hpp"
#include "Foundation/RTC/RtcManaging.hpp"
#include "Service/Realtime/RealtimeSessionConnection.hpp"
#include "Media/Audio/MicrophoneCaptureController.hpp"
#include "Stream/Room/RoomMessageDecoder.hpp"
#include <algorithm>
#include <mutex>
#include <thread>
using namespace xmax::detail;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            throw std::runtime_error(std::string("Line ") + std::to_string(__LINE__) + ": " + #x);           \
    } while (0)
template <class F> void expect_error(xmax_result code, F f) {
    try {
        f();
        throw std::runtime_error("Expected SDK error");
    } catch (const Error& e) {
        CHECK(e.code == code);
    }
}
struct FakeHttp : Http {
    std::mutex mutex;
    std::vector<std::string> calls;
    std::vector<HttpRequest> requests;
    bool model_id = false;
    std::atomic<bool> malformed{false}, heartbeat_failure{false}, close_failure{false};
    HttpResponse request(const HttpRequest& input, const Cancel&) override {
        if (input.on_send)
            input.on_send();
        const auto& method = input.method;
        const auto path = input.url.substr(input.url.find("/open/api/v1") + 12);
        const auto response = [](json data) -> HttpResponse {
            return {200, json{{"success", true}, {"data", std::move(data)}}.dump()};
        };
        std::lock_guard<std::mutex> lock(mutex);
        calls.push_back(method + " " + path);
        requests.push_back(input);
        if (method == "POST" && path == "/client-event/relay") {
            auto body = json::parse(input.body);
            return response({{"xid", body["data"]["xid"]}, {"accepted", true}});
        }
        if (method == "POST") {
            json value{{"sessionUid", "session-1"},
                       {"modelExtra",
                        {{"rtc_app_id", agora_app_id},
                         {"room_id", "room"},
                         {"rtc_user_id", "user"},
                         {"room_token", "token"},
                         {"rtc_bot_id", "bot"}}}};
            if (model_id) value["modelUid"] = "model-1";
            if (malformed)
                value["modelExtra"].erase("room_token");
            return response(value);
        }
        if (method == "PUT")
            return response({{"sessionUid", "session-1"}, {"status", heartbeat_failure ? "CLOSED" : "ACTIVE"}});
        if (method == "DELETE" && close_failure)
            throw Error(XMAX_NETWORK_ERROR, "Close unavailable");
        return response(json::object());
    }
    int count(const std::string& call) {
        std::lock_guard<std::mutex> lock(mutex);
        return int(std::count(calls.begin(), calls.end(), call));
    }
};
struct FakeRtc : RtcManaging {
    void initialize_engine(const std::string&, VideoEncodingConfiguration config, bool) override {
        encoding = config;
    }
    xmax::RtcProvider provider() const noexcept override { return xmax::RtcProvider::agora; }
    std::atomic<int> joins{0}, leaves{0}, pushes{0};
    std::atomic<bool> joined{false}, block_join{false};
    int remote_delay_ms = 0;
    std::mutex mutex;
    std::vector<std::string> messages;
    RtcEventListener callbacks;
    bool auto_ack = true;
    RoomMessageDecoder decoder;
    VideoEncodingConfiguration encoding{};
    float remote_volume = -1;
    bool audio_published = false;
    bool observing_media = false;
    std::vector<ExternalAudioPacket> audio_packets;
    void publish_local_audio(bool enabled) override { audio_published = enabled; }
    void push_external_audio_frame(const ExternalAudioPacket& packet) override {
        std::lock_guard<std::mutex> lock(mutex);
        audio_packets.push_back(packet);
    }
    void join_room(const RtcRoomJoinConfiguration&, bool publish_audio, RtcEventListener cb,
              const Cancel& cancel) override {
        callbacks = std::move(cb);
        audio_published = publish_audio;
        ++joins;
        joined = true;
        while (block_join && !cancel())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        require(!cancel(), XMAX_CANCELLED, "Join cancelled");
        if (callbacks.publishing)
            callbacks.publishing();
    }
    void send_room_message(const std::string& s) override {
        std::optional<json> message;
        {
            std::lock_guard<std::mutex> lock(mutex);
            messages.push_back(s);
            message = decoder.decode("local", s);
        }
        if (auto_ack && message && message->contains("xid") && callbacks.message)
            callbacks.message("bot", json{{"event", "xid_ack"}, {"xid", (*message)["xid"]}, {"count", 1}}.dump());
    }
    void push_external_video_frame(const Frame&) override { ++pushes; }
    void display_result() {
        if (!callbacks.frame) return;
        Frame frame;
        frame.width = frame.height = 4;
        frame.strides[0] = 16;
        frame.planes[0].assign(64, 0xff);
        callbacks.frame(std::move(frame));
    }
    void subscribe_remote_video(const Cancel& cancel, Clock::time_point deadline) override {
        const auto until = Clock::now() + std::chrono::milliseconds(remote_delay_ms);
        while (Clock::now() < until && !cancel()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(!cancel(), XMAX_CANCELLED, "Cancelled");
        require(Clock::now() < deadline, XMAX_TIMEOUT, "Realtime generation start timed out");
        display_result();
    }
    void set_remote_audio_volume(float value) override { remote_volume = value; }
    void observe_remote_media(bool enabled) override { observing_media = enabled; }
    void configure_video_encoding(VideoEncodingConfiguration value) override { encoding = value; }
    void leave_room() noexcept override { audio_published = false; ++leaves; }
    int messages_count() {
        std::lock_guard<std::mutex> lock(mutex);
        return int(messages.size());
    }
};

struct FakeMicrophoneInput {
    struct Device {
        std::string id;
        MicrophoneCapture::Packet packet;
        MicrophoneCapture::Level level;
        bool active = false;

        void sample(int64_t timestamp, int volume) {
            if (active) {
                level(volume);
                packet({std::vector<int16_t>(480, 123), timestamp});
            }
        }
    };

    struct Capture final : MicrophoneCapture {
        std::shared_ptr<Device> device;
        explicit Capture(std::shared_ptr<Device> device) : device(std::move(device)) {}
        ~Capture() override { device->active = false; }
        void activate() noexcept override { device->active = true; }
        bool running() const noexcept override { return true; }
    };

    std::vector<std::shared_ptr<Device>> devices;

    MicrophoneFactory factory() {
        return [this](const std::string& id, auto packet, auto level, auto) {
            require(id != "missing", XMAX_MEDIA_ERROR, "Microphone is unavailable");
            auto device = std::make_shared<Device>(Device{id, std::move(packet), std::move(level)});
            devices.push_back(device);
            return std::make_unique<Capture>(std::move(device));
        };
    }
};
