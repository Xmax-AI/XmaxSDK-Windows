//
//  local_video_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "Foundation/Media/QuickTimeEdit.hpp"
#include "Media/Audio/FileAudioPacketizer.hpp"
#include "TestSupport.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>

using namespace std::chrono_literals;

struct Playback {
    std::atomic<int> seeks{0};
    std::atomic<bool> released{false};
    std::atomic<int> audio_seeks{0};
    std::atomic<bool> audio_released{false};
};

struct TestReader final : VideoFileReader {
    std::shared_ptr<Playback> state;
    FileTrack track;
    int cursor = 0;

    TestReader(std::shared_ptr<Playback> value, FileTrack selected, bool has_audio = true)
        : state(std::move(value)), track(selected) {
        duration_us = 159500;
        if (track == FileTrack::Video)
            format = {640, 360, 60};
        else if (has_audio)
            channels = 1;
    }

    ~TestReader() override {
        (track == FileTrack::Video ? state->released : state->audio_released) = true;
    }

    void rewind() override {
        ++(track == FileTrack::Video ? state->seeks : state->audio_seeks);
        cursor = 0;
    }

    bool read(FileSample& out) override {
        out = {};
        if (track == FileTrack::Audio) {
            if (!channels || cursor++)
                return false;
            out.pcm.assign(1920, 1024);
            return true;
        }
        if (cursor == 4)
            return false;
        out.time_us = cursor * 40000;
        out.video.width = format.width;
        out.video.height = format.height;
        out.video.strides[0] = 4 * format.width;
        out.video.planes[0].assign(format.width * format.height * 4, uint8_t(10 + cursor * 2));
        ++cursor;
        return true;
    }
};

struct Fixture {
    std::shared_ptr<FakeHttp> http = std::make_shared<FakeHttp>();
    std::shared_ptr<FakeRtc> rtc = std::make_shared<FakeRtc>();
    std::shared_ptr<Playback> playback = std::make_shared<Playback>();
    std::unique_ptr<XmaxRealtimeManager> manager;

    Fixture() {
        Config config;
        config.key = "offline-test";
        config.model = "x2.2-flash";
        manager = std::make_unique<XmaxRealtimeManager>(std::make_shared<ApiService>(config, http),
            [value = rtc] { return value; });
    }
    void open(bool loop, bool audio, bool has_audio = true) {
        manager->create_local_video_stream("clip.mp4", loop, audio,
            [=, state = playback](const std::string& file, FileTrack track) {
                CHECK(file == "clip.mp4" && (audio || track == FileTrack::Video));
                return std::make_unique<TestReader>(state, track, has_audio);
            });
    }
    bool received_audio() {
        std::lock_guard<std::mutex> guard(rtc->mutex);
        return !rtc->audio_packets.empty();
    }
};

template<class F> void wait_for(F check) {
    const auto deadline = Clock::now() + 4s;
    while (!check()) {
        CHECK(Clock::now() < deadline);
        std::this_thread::sleep_for(5ms);
    }
}

namespace {

std::string field(uint64_t number, size_t width = 4) {
    std::string data(width, '\0');
    for (size_t i = 0; i < width; ++i) {
        data[width - i - 1] = static_cast<char>(number & 255);
        number >>= 8;
    }
    return data;
}

std::string atom(const std::string& name, const std::string& payload) {
    return field(8 + payload.size()) + name + payload;
}

std::string header(uint32_t scale, bool wide) {
    return field(wide ? 0x01000000 : 0) + std::string(wide ? 16 : 8, '\0') +
           field(scale) + field(20ULL * scale, wide ? 8 : 4);
}

std::string track(const std::string& kind, uint32_t scale, const std::string& list,
                  uint32_t first = 0, bool wide = false) {
    const auto ctts = first ? atom("ctts", field(0) + field(1) + field(1) + field(first)) : "";
    const auto media = atom("mdhd", header(scale, wide)) + atom("hdlr", field(0) + field(0) + kind) +
                       atom("minf", atom("stbl", ctts));
    const auto edits = list.empty() ? "" : atom("edts", atom("elst", list));
    return atom("trak", edits + atom("mdia", media));
}

std::optional<QuickTimeEdit> parse_edit(const std::string& data, FileTrack kind = FileTrack::Audio) {
    std::istringstream stream(data);
    return QuickTimeEdit::read(stream, kind);
}

void movie_track_edits() {
    const auto segment = field(4000) + field(2112) + field(0x10000);
    const auto audio = track("soun", 44100, field(0) + field(1) + segment);
    const auto video = track("vide", 15360,
        field(0) + field(1) + field(4000) + field(1024) + field(0x10000), 1024);
    const auto body = atom("mvhd", header(1000, false)) + video + audio;
    const auto movie = atom("mdat", "payload") + field(1) + "moov" + field(16 + body.size(), 8) + body;
    const auto a = parse_edit(movie);
    CHECK(a && a->start_us == 0 && a->end_us == 4000000 && a->media_us == 47891);
    CHECK(a->offset_us(0) == -47891 && a->offset_us(-47891) == 0);
    CHECK(a->offset_us(300000) == 0);
    CHECK(VideoFileReader::sample_position(a->offset_us(0)) == -2299);
    const auto v = parse_edit(movie, FileTrack::Video);
    CHECK(v && v->first_us == 66667 && v->offset_us(66666) == -66667 && v->offset_us(0) == 0);

    const auto leading = field(0x01000000) + field(2) + field(200, 8) + field(UINT64_MAX, 8) +
                         field(0x10000) + field(4000, 8) + field(1024, 8) + field(0x10000);
    const auto delayed = parse_edit(atom("moov", atom("mvhd", header(1000, true)) +
        track("vide", 15360, leading, 1024, true)), FileTrack::Video);
    CHECK(delayed && delayed->start_us == 200000 && delayed->end_us == 4200000);
    CHECK(delayed->offset_us(66666) == 133333 && delayed->offset_us(0) == 200000);
    CHECK(delayed->offset_us(200000) == 0 && delayed->offset_us(266666) == -66667);

    const auto movie_header = atom("mvhd", header(1000, false));
    const auto unsupported = [&](const std::string& list) {
        return !parse_edit(atom("moov", movie_header + track("soun", 44100, list)));
    };
    CHECK(unsupported(""));
    CHECK(unsupported(field(0) + field(2) + segment + segment));
    CHECK(unsupported(field(0) + field(1) + field(4000) + field(0) + field(0x8000)));
    CHECK(unsupported(field(0) + field(1) + field(4000)));
    CHECK(unsupported(field(0) + field(1) + field(4000) + field(1000000) + field(0x10000)));
    CHECK(!parse_edit(atom("moov", movie_header + track("soun", 0, field(0) + field(1) + segment))));
    CHECK(!parse_edit(atom("moov", body + audio)));
    CHECK(!parse_edit(movie.substr(0, movie.size() - 1)));
    CHECK(!parse_edit(field(1) + "moov" + field(UINT64_MAX, 8)));
    CHECK(!parse_edit(atom("moov", field(4) + "trak")));
}

} // namespace

static void padded_decoder_surface() {
    constexpr size_t pitch = 2048;
    const FileVideoLayout layout{1920, 1088, 0, 0, 1920, 1080};
    std::vector<uint8_t> bytes(pitch * 1088 * 3 / 2, 0xee);
    bytes[1079 * pitch + 1919] = 42;
    bytes[1088 * pitch] = 81;
    bytes[(1088 + 539) * pitch + 1919] = 93;
    auto frame = layout.copy_nv12(bytes.data(), bytes.size(), pitch);
    CHECK(frame.width == 1920 && frame.height == 1080);
    CHECK(frame.planes[0].back() == 42 && frame.planes[1].front() == 81 && frame.planes[1].back() == 93);
    expect_error(XMAX_MEDIA_ERROR, [&] { layout.copy_nv12(bytes.data(), pitch * 1080 * 3 / 2, pitch); });
}

static void audio_sample_positions() {
    struct Reader final : VideoFileReader {
        size_t index = 0;
        Reader() { channels = 2; }
        void rewind() override { index = 0; }
        bool read(FileSample& out) override {
            if (index == 3)
                return false;
            // Each buffer contains 5 ms of stereo PCM. The last overlaps its predecessor by 2.5 ms.
            constexpr int64_t times[] = {-2500, 7500, 10000};
            out.time_us = times[index];
            out.pcm.resize(480);
            for (size_t i = 0; i < 240; ++i) {
                out.pcm[2 * i] = int16_t(1000 * (index + 1) + i);
                out.pcm[2 * i + 1] = int16_t(out.pcm[2 * i] + 1000);
            }
            ++index;
            return true;
        }
    } reader;
    FileAudioPacketizer packets(reader);
    ExternalAudioPacket packet;
    const Cancel active = [] { return false; };
    CHECK(!packets.next(packet, [] { return true; }));
    CHECK(packets.next(packet, active));
    CHECK(packet.samples.size() == 480 && packet.samples[0] == 1620 && packet.samples[119] == 1739);
    CHECK(packet.samples[120] == 0 && packet.samples[359] == 0 && packet.samples[360] == 2500);
    CHECK(packets.next(packet, active));
    CHECK(packet.samples[0] == 2620 && packet.samples[119] == 2739 && packet.samples[120] == 3620);
    CHECK(packet.samples[239] == 3739 && packet.samples[240] == 0 && packet.samples.back() == 0);
    CHECK(packets.next(packet, active));
    CHECK(std::all_of(packet.samples.begin(), packet.samples.end(), [](auto s) { return s == 0; }));
}

static void audio_delivery_deadlines() {
    ExternalVideoController output;
    output.prepare({640, 360, 30}, 5, true);
    int delivered = 0;
    output.start([](const Frame&) {}, [&](const ExternalAudioPacket&) { ++delivered; });
    const ExternalAudioPacket packet{std::vector<int16_t>(480, 100), 0};
    output.push_file_audio(packet, 4, Clock::time_point::max());
    output.push_file_audio(packet, 5, Clock::time_point::min());
    CHECK(delivered == 0);
    output.push_file_audio(packet, 5, Clock::time_point::max());
    CHECK(delivered == 1);
    output.stop();
    output.push_file_audio(packet, 5, Clock::time_point::max());
    CHECK(delivered == 1);
}

static void audio_loop_timing() {
    Fixture f;
    f.open(true, true);
    f.manager->start("test", "", false, false);
    wait_for([&] {
        std::lock_guard<std::mutex> guard(f.rtc->mutex);
        return f.rtc->audio_packets.size() >= 25;
    });
    f.manager->disconnect(true);
    const auto& packets = f.rtc->audio_packets;
    CHECK(packets.size() >= 25);
    const auto first = packets.front().timestamp_us;
    bool heard_audio = false, heard_silence = false;
    for (size_t i = 0; i < packets.size(); ++i) {
        const auto& packet = packets[i];
        CHECK(packet.samples.size() == 480);
        const auto elapsed = packet.timestamp_us - first;
        CHECK(elapsed % 10000 == 0);
        if (i)
            CHECK(packet.timestamp_us > packets[i - 1].timestamp_us);
        heard_audio |= packet.samples[0] == 1024;
        heard_silence |= packet.samples[0] == 0;
    }
    CHECK(heard_audio && heard_silence && f.playback->audio_seeks >= 2);
}

static void preview_and_playback() {
    Fixture f;
    auto& manager = *f.manager;
    f.open(true, true);
    CHECK(manager.state_snapshot().state == XMAX_READY && f.http->calls.empty());
    const auto format = manager.format();
    CHECK(format.width == 640 && format.height == 360 && format.fps == 30);
    auto first = manager.acquire_local_frame();
    CHECK(first && first->planes[0][0] == 10 && !manager.requesting());
    expect_error(XMAX_INVALID_STATE, [&] { manager.push(first->view()); });
    expect_error(XMAX_INVALID_STATE, [&] { f.open(false, false); });
    wait_for([&] { return f.playback->seeks >= 2 && f.playback->audio_seeks >= 2; });
    CHECK(f.rtc->pushes == 0 && !f.received_audio());
    manager.connect();
    const auto connected = f.playback->seeks.load();
    wait_for([&] { return f.playback->seeks > connected; });
    CHECK(f.rtc->publications == 0 && f.rtc->pushes == 0 && !f.received_audio());
    manager.start("prompt", "", false, false);
    wait_for([&] { return f.rtc->pushes >= 3 && f.received_audio(); });
    CHECK(f.rtc->audio_published && f.rtc->joins == 1 && f.rtc->publications == 1);
    manager.disconnect(false);
    CHECK(manager.state_snapshot().state == XMAX_READY && !f.playback->released);
    const auto seeks = f.playback->seeks.load();
    const auto audio_seeks = f.playback->audio_seeks.load();
    const auto uploaded = f.rtc->pushes.load();
    const auto packets = f.rtc->audio_packets.size();
    wait_for([&] { return f.playback->seeks > seeks && f.playback->audio_seeks > audio_seeks; });
    CHECK(manager.acquire_local_frame());
    CHECK(f.rtc->pushes == uploaded && f.rtc->audio_packets.size() == packets);
    manager.start("again", "", false, false);
    wait_for([&] { return f.rtc->pushes > uploaded; });
    manager.disconnect(true);
    CHECK(f.playback->released && f.playback->audio_released && manager.state_snapshot().state == XMAX_IDLE);
}

static void end_of_file_and_silent_track() {
    for (bool include : {false, true}) {
        Fixture f;
        f.open(false, include, false);
        f.manager->start("test", "", false, false);
        std::shared_ptr<Frame> last;
        wait_for([&] {
            last = f.manager->acquire_local_frame();
            return last && last->timestamp_us > 240000;
        });
        CHECK(f.playback->seeks == 0 && last->planes[0][0] == 16);
        CHECK(f.rtc->audio_published == include && f.received_audio() == include);
        f.manager->disconnect(true);
    }
}

static void generation_after_preview_ends() {
    Fixture f;
    f.manager->connect();
    f.open(false, true);
    CHECK(f.manager->state_snapshot().state == XMAX_CONNECTED);
    wait_for([&] {
        const auto frame = f.manager->acquire_local_frame();
        return frame && frame->timestamp_us > 240000 && frame->planes[0][0] == 16;
    });
    CHECK(f.rtc->pushes == 0 && !f.received_audio());
    for (int attempt = 1; attempt <= 2; ++attempt) {
        const auto before = f.rtc->pushes.load();
        f.manager->start("test", "", false, false);
        wait_for([&] { return f.rtc->pushes > before; });
        CHECK(f.rtc->joins == attempt && f.rtc->publications == attempt);
        CHECK(f.playback->seeks == 0 && f.playback->audio_seeks == 1 && !f.received_audio());
        f.manager->disconnect(false);
    }
    f.manager->disconnect(true);
}

static void startup_failure() {
    Fixture f;
    expect_error(XMAX_MEDIA_ERROR, [&] {
        f.manager->create_local_video_stream("bad", true, true,
            [](const std::string&, FileTrack) -> std::unique_ptr<VideoFileReader> {
                throw Error(XMAX_MEDIA_ERROR, "bad file");
            });
    });
    CHECK(f.manager->state_snapshot().state == XMAX_IDLE);
    expect_error(XMAX_MEDIA_ERROR, [&] {
        f.manager->create_local_video_stream("bad-audio", true, true,
            [&](const std::string&, FileTrack track) -> std::unique_ptr<VideoFileReader> {
                if (track == FileTrack::Audio)
                    throw Error(XMAX_MEDIA_ERROR, "bad audio");
                return std::make_unique<TestReader>(f.playback, track);
            });
    });
    CHECK(f.manager->state_snapshot().state == XMAX_IDLE && f.playback->released);
    f.playback->released = false;
    f.open(true, false);
    f.manager->disconnect(true);
    CHECK(f.playback->released);
}

#ifdef _WIN32
static void real_file() {
    const auto file = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()
        / "Materials/videos/use-cases/character-swapping.mp4";
    Fixture f;
    auto& manager = *f.manager;
    manager.create_local_video_stream(file.u8string(), false, true);
    auto first = manager.acquire_local_frame();
    CHECK(first && first->format == XMAX_BGRA && first->width < first->height && manager.format().fps <= 30);
    manager.start("test", "", false, false);
    wait_for([&] { return f.rtc->pushes >= 5 && f.received_audio(); });
    auto next = manager.acquire_local_frame();
    CHECK(next && next->timestamp_us > first->timestamp_us);
    manager.disconnect(true);
}
#endif

int main() {
    try {
        movie_track_edits();
        padded_decoder_surface();
        audio_sample_positions();
        audio_delivery_deadlines();
        audio_loop_timing();
        preview_and_playback();
        end_of_file_and_silent_track();
        generation_after_preview_ends();
        startup_failure();
#ifdef _WIN32
        real_file();
#endif
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
