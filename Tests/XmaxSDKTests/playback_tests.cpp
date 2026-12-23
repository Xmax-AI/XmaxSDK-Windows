#include "Render/Playback/RealtimeMediaPlayer.hpp"
#include "Foundation/Media/Audio/AudioRenderer.hpp"
#include "Render/Video/RemoteMediaFrameDispatcher.hpp"
#include "TestSupport.hpp"
#include <cmath>
#include <cstring>
#include <iostream>
#include <string_view>
#include <algorithm>

namespace {
constexpr int64_t first = 1000000;

PlaybackPacket sound(int i, int rate = 48000) {
    auto frame = std::make_shared<RemoteMediaFrame>();
    frame->stream_id = 7;
    auto& audio = frame->audio;
    audio.render_time_ms = first / 1000 + i * 10;
    audio.sample_rate = rate;
    audio.samples_per_channel = rate / 100;
    audio.channels = 1;
    audio.data.resize(2 * audio.samples_per_channel);
    for (uint32_t j = 0; j < audio.samples_per_channel; ++j) {
        int16_t value = int16_t(4000 + i % 1000);
        std::memcpy(audio.data.data() + 2 * j, &value, 2);
    }
    return frame;
}

PlaybackPacket image(int64_t time) {
    auto frame = std::make_shared<RemoteMediaFrame>();
    frame->stream_id = 7;
    frame->type = XMAX_MEDIA_VIDEO;
    frame->video = std::make_shared<Frame>();
    frame->video->timestamp_us = time;
    frame->video->planes[0].resize(16);
    return frame;
}

void timing(int initial_delay, bool gap) {
    PlaybackTimeline timeline;
    int16_t data[960];
    int samples = 0;
    for (int i = 0; i < 600; ++i) {
        int64_t now = i * 10000;
        if (!gap || i < 100 || i >= 104) timeline.push(sound(i), now);
        timeline.push(image(first + now), now);
        if (i < initial_delay) continue;
        const auto pts = timeline.render(data, 480, 48000, 2, now);
        auto video = timeline.video(now);
        if (i < 8) { CHECK(!video); continue; }
        CHECK(video && video->video->timestamp_us == pts);
        if (gap && i >= 108 && i < 112) {
            CHECK(data[480] == 0);
        } else {
            CHECK(data[480] == 4000 + i - 8 && data[481] == data[480]);
            ++samples;
        }
    }
    CHECK(samples > 560);
    CHECK(timeline.metrics(6000000).concealed_frames == (gap ? 1920u : 0u));
}

void clock_drift(int ppm, int offset_ms) {
    // Ten simulated minutes. The device consumes 44.1 kHz stereo, the source
    // is 48 kHz mono. Track the delivered video error relative to the playhead.
    PlaybackTimeline timeline(offset_ms);
    int16_t pcm[882];
    std::vector<int64_t> errors;
    int64_t next_video = 0;
    int next_audio = 0;
    for (int tick = 0; tick < 60000; ++tick) {
        const int64_t now = int64_t(tick) * (1000000 + ppm) / 100;
        while (next_audio * 10000LL <= now) {
            timeline.push(sound(next_audio), next_audio * 10000LL);
            ++next_audio;
        }
        while (next_video <= now) {
            timeline.push(image(first + next_video), next_video);
            next_video += 33333;
        }
        const auto pts = timeline.render(pcm, 441, 44100, 2, now);
        auto video = timeline.video(now);
        if (tick < 100) continue;
        CHECK(pcm[440] > 0 && pcm[440] == pcm[441]);
        CHECK(std::abs(pts - (first + now - 80000 - std::max(offset_ms, 0) * 1000LL)) < 2000);
        if (video) errors.push_back(std::abs(video->video->timestamp_us - pts - offset_ms * 1000LL));
    }
    CHECK(errors.size() > 17500);
    std::sort(errors.begin(), errors.end());
    CHECK(errors.back() <= 33333);
    CHECK(timeline.metrics(600000000).resets == 0);
    std::cout << ppm << " ppm, " << offset_ms << " ms offset: P95 residual "
              << errors[errors.size() * 95 / 100] << " us\n";
}

// A burst of processing or RTC buffering can leave either track consistently
// behind its peer. A shared playout deadline must recover without a fixed skew.
void delayed_track(bool audio_late, bool transient) {
    PlaybackTimeline timeline;
    int16_t pcm[960];
    int audible = 0, frames = 0;
    int64_t maximum_error = 0;
    for (int tick = 0; tick < 600; ++tick) {
        int lag = transient ? (tick == 200 ? 14 : 0) : 14;
        int audio_index = tick - (audio_late ? lag : 0);
        int video_index = tick - (audio_late ? 0 : lag);
        const auto now = tick * 10000LL;
        if (audio_index >= 0) timeline.push(sound(audio_index), now);
        if (video_index >= 0 && video_index % 3 == 0)
            timeline.push(image(first + video_index * 10000LL), now);
        timeline.render(pcm, 480, 48000, 2, now + 30000);
        auto video = timeline.video(now);
        if (tick < 100) continue;
        if (pcm[480]) ++audible;
        if (video) {
            ++frames;
            int64_t error = video->video->timestamp_us - timeline.metrics(now).audio_us;
            maximum_error = std::max(maximum_error, std::abs(error));
        }
    }
    std::cout << (audio_late ? "Audio" : "Video") << " late, audible blocks " << audible
              << ", due frames " << frames << ", max error " << maximum_error << " us\n";
    CHECK(audible >= 498 && frames >= 160 && maximum_error < 30000);
    CHECK(timeline.metrics(6000000).resets == (transient ? 0u : 1u));
}

void rtc_jitter(int drift_per_block) {
    PlaybackTimeline timeline;
    int16_t pcm[960];
    int jitter[] = {0, 1, 3, 1, 0, -1, -3, -1};
    int quiet = 0;
    for (int i = 0; i < 2500; ++i) {
        auto packet = std::make_shared<RemoteMediaFrame>(*sound(i));
        packet->audio.render_time_ms += jitter[i % 8] + int64_t(i) * drift_per_block / 1000;
        const int64_t now = int64_t(i) * (10000 + drift_per_block);
        timeline.push(packet, now);
        timeline.render(pcm, 480, 48000, 2, now + 30000);
        if (i > 10 && std::any_of(pcm, pcm + 960, [](auto v) { return v == 0; })) ++quiet;
    }
    auto stats = timeline.metrics(2500LL * (10000 + drift_per_block));
    std::cout << "RTC jitter, us drift/block " << drift_per_block
              << ", quiet blocks " << quiet << ", concealed " << stats.concealed_frames << "\n";
    CHECK(quiet == 0 && stats.concealed_frames == 0 && stats.resets == 0);
    CHECK(stats.buffered_us >= 65000 && stats.buffered_us <= 95000);
}

void presentation_clock() {
    AudioPresentationClock clock;
    int64_t now = 1000000;
    auto last = clock.schedule(now, 35000, 480, 48000);
    CHECK(last == now + 35000);
    for (int i = 0; i < 200; ++i) {
        now += 10000;
        auto first_sample = clock.schedule(now, i % 2 ? 20000 : 50000, 480, 48000);
        CHECK(std::abs(first_sample - last - 10000) <= 400);
        last = first_sample;
    }
    now += 150000;
    CHECK(clock.schedule(now, 0, 441, 44100) == now);
    CHECK(clock.schedule(now + 10000, 85000, 441, 44100) == now + 95000);
    CHECK(clock.schedule(now + 20000, 85000, 441, 44100) == now + 105000);
}

void video_adjustment_continuity() {
    PlaybackTimeline adjusted, control;
    int16_t a[960], b[960];
    for (int i = 0; i < 160; ++i) {
        const auto now = i * 10000LL;
        if (i == 30) adjusted.offset(-25);
        if (i == 70) adjusted.offset(-15);
        if (i == 120) adjusted.offset(0);
        for (auto* track : {&adjusted, &control}) {
            track->push(sound(i), now);
            track->push(image(first + now), now);
        }
        CHECK(adjusted.render(a, 480, 48000, 2, now) ==
              control.render(b, 480, 48000, 2, now));
        CHECK(std::memcmp(a, b, sizeof(a)) == 0);
        auto frame = adjusted.video(now);
        auto reference = control.video(now);
        if (i == 50 || i == 90 || i == 145) {
            CHECK(frame && reference);
            const int64_t lag = i == 50 ? 30000 : i == 90 ? 20000 : 0;
            CHECK(reference->video->timestamp_us - frame->video->timestamp_us == lag);
        }
    }
}

void exact_audio_tail() {
    for (int rate : {44100, 48000}) {
        PlaybackTimeline timeline;
        int16_t pcm[960]{};
        timeline.push(sound(0), 0);
        const int half = rate / 200;
        timeline.render(pcm, half, rate, 2, 80000);
        CHECK(timeline.pending_audio());
        timeline.render(pcm, rate / 100 - half, rate, 2, 80000 + half * 1000000LL / rate);
        CHECK(!timeline.pending_audio() && timeline.audio_count() == 0);
        CHECK(!timeline.offset(-20));
        CHECK(timeline.offset(40));
        CHECK(!timeline.offset(40));
        CHECK(timeline.offset(0));
    }
}

void change_offset() {
    PlaybackTimeline timeline;
    int16_t pcm[960]{};
    for (int tick = 0; tick < 400; ++tick) {
        const int offset = tick < 100 ? 0 : tick < 200 ? 100 : tick < 300 ? -100 : 0;
        const auto now = tick * 10000LL;
        timeline.offset(offset);
        timeline.push(sound(tick), now);
        timeline.push(image(first + now), now);
        auto pts = timeline.render(pcm, 480, 48000, 2, now);
        auto frame = timeline.video(now);
        if (tick % 100 < 25) continue;
        CHECK(frame && pcm[480] != 0);
        CHECK(frame->video->timestamp_us - pts == offset * 1000LL);
    }
}

void video_and_batched_pcm() {
    PlaybackTimeline video_only(-300);
    for (int i = 0; i < 500; ++i) video_only.push(image(first + i * 10000), i * 10000);
    CHECK(video_only.video_count() <= 180);
    CHECK(video_only.video(5100000)->video->timestamp_us == first + 4990000);
    video_only.push(image(first + 5100000), 5100000);
    CHECK(!video_only.video(6000000)); // Never revive stale frames after a stall.
    video_only.reset();
    CHECK(!video_only.video(6500000));
    PlaybackTimeline batched;
    batched.push(sound(0), 0);
    batched.push(sound(0), 10000);
    CHECK(batched.audio_count() == 2);
    batched.push(sound(550), 20000);
    CHECK(batched.audio_count() == 1 && batched.metrics(20000).resets == 1);
}

} // namespace

// Opt-in Windows check. Submit only silent samples to the default render endpoint.
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--device") {
            using namespace std::chrono_literals;
            auto renderer = AudioRenderer::open();
            int writes = 0;
            for (int i = 0; i < 30; ++i) {
                if (i == 15) renderer->clear();
                renderer->write([&](int16_t* pcm, int frames, int, int channels, int64_t time) {
                    CHECK(time > 0);
                    std::fill_n(pcm, frames * channels, int16_t{});
                    ++writes;
                    return true;
                });
                std::this_thread::sleep_for(5ms);
            }
            CHECK(writes >= 3);
            renderer.reset();

            std::atomic<int> audio{0}, video{0};
            RealtimeMediaPlayer player([&](auto packet) {
                if (packet->video) ++video;
                else ++audio;
            });
            player.bind(7);
            const auto start = Clock::now();
            for (int i = 0; i < 180; ++i) {
                std::this_thread::sleep_until(start + i * 10ms);
                if (i == 20 || i == 120) player.monitor(1);
                if (i == 90) player.monitor(0);
                if (i == 50) player.offset(40);
                if (i == 80) player.offset(-20);
                auto silent = std::make_shared<RemoteMediaFrame>(*sound(i));
                std::fill(silent->audio.data.begin(), silent->audio.data.end(), 0);
                player.submit(silent);
                if (i % 3 == 0) player.submit(image(first + i * 10000));
            }
            player.bind(0);
            CHECK(audio > 120 && video > 40 && !player.take_video());
            std::cout << "Silent WASAPI writes=" << writes << " audio callbacks=" << audio
                      << " video callbacks=" << video << std::endl;
            return 0;
        }
        timing(0, false);
        timing(10, false);
        timing(0, true);
        clock_drift(100, 100);
        clock_drift(-100, -100);
        delayed_track(false, false);
        delayed_track(true, false);
        delayed_track(true, true);
        rtc_jitter(0);
        rtc_jitter(10);
        rtc_jitter(-10);
        presentation_clock();
        video_adjustment_continuity();
        exact_audio_tail();
        change_offset();
        video_and_batched_pcm();
        std::cout << "Shared playback timing passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
