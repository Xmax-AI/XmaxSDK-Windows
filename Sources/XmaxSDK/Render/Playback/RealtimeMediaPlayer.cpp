#include "Render/Playback/RealtimeMediaPlayer.hpp"
#include "Foundation/Media/Audio/AudioRenderer.hpp"
#include <algorithm>
#include <cmath>

namespace xmax::detail {
using namespace std::chrono_literals;

RealtimeMediaPlayer::RealtimeMediaPlayer(Enqueue enqueue)
    : enqueue_(std::move(enqueue)), clock_([this] { run(); }) {}

RealtimeMediaPlayer::~RealtimeMediaPlayer() {
    shutdown();
}

void RealtimeMediaPlayer::shutdown() {
    {
        std::lock_guard lock(gate_);
        stopping_ = true;
        ++revision_;
        wake_.notify_all();
    }
    if (clock_.joinable()) clock_.join();
    if (speaker_.joinable()) speaker_.join();
}

void RealtimeMediaPlayer::flush() {
    ++revision_;
    through_ = delivered_ = 0;
    pending_.clear();
    wake_.notify_all();
}

void RealtimeMediaPlayer::bind(uint64_t stream) {
    std::lock_guard lock(gate_);
    stream_ = stream;
    timeline_.reset();
    latest_.reset();
    flush();
}

float RealtimeMediaPlayer::monitor() {
    std::lock_guard lock(gate_);
    return volume_;
}

void RealtimeMediaPlayer::monitor(float value) {
    require(std::isfinite(value) && value >= 0 && value <= 1,
            XMAX_INVALID_ARGUMENT, "Volume must be between 0 and 1");
    std::lock_guard lock(gate_);
    if (stopping_) return;
    if (value > 0 && !speaker_.joinable()) speaker_ = std::thread([this] { speaker(); });
    if (value == 0 && volume_ > 0) ++revision_;
    volume_ = value;
    wake_.notify_all();
}

void RealtimeMediaPlayer::offset(int milliseconds) {
    std::lock_guard lock(gate_);
    // Only a change to the audio deadlines invalidates staged samples.
    if (timeline_.offset(milliseconds)) flush();
}

void RealtimeMediaPlayer::submit(const PlaybackPacket& packet) {
    std::lock_guard lock(gate_);
    if (stopping_ || !stream_ || stream_ != packet->stream_id) return;
    const auto now = playback_now_us();
    const auto resets = timeline_.resets();
    timeline_.push(packet, now);
    if (timeline_.resets() != resets) {
        latest_.reset();
        flush();
    }
    wake_.notify_all();
}

std::shared_ptr<Frame> RealtimeMediaPlayer::take_video() {
    std::lock_guard lock(gate_);
    if (latest_ && playback_now_us() - presented_ >= 500000) latest_.reset();
    return std::exchange(latest_, {});
}

// Render each range once. WASAPI requests samples ahead of their audible time.
// Without a usable device, the host clock advances the exact same cursor.
void RealtimeMediaPlayer::prepare(int16_t* output, int count, int rate, int channels, int64_t when) {
    if (output) std::fill_n(output, count * channels, int16_t{});
    // A newly opened endpoint can overlap a host-clock slice. Never render those samples twice.
    if (!timeline_.pending_audio()) return;
    const auto earliest = !through_ || when - through_ > 30000 ? timeline_.audio_start() : through_;
    if (when + 2000 < earliest) {
        const int skip = int(std::min<int64_t>(count, std::llround((earliest - when) * rate / 1000000.)));
        when += int64_t(skip) * 1000000 / rate;
        count -= skip;
        if (output) output += skip * channels;
    }
    const int64_t start = when;
    for (int done = 0; done < count && timeline_.pending_audio();) {
        const int frames = std::min(rate / 100, count - done);
        when = start + int64_t(done) * 1000000 / rate;
        auto packet = std::make_shared<RemoteMediaFrame>();
        packet->stream_id = stream_;
        packet->presentation_time = {when, 1000000};
        packet->duration = {frames, rate};
        auto& audio = packet->audio;
        audio.sample_rate = uint32_t(rate);
        audio.channels = 2;
        audio.samples_per_channel = uint32_t(frames);
        audio.data.resize(size_t(frames) * 4);
        auto* pcm = reinterpret_cast<int16_t*>(audio.data.data());
        timeline_.render(pcm, frames, rate, 2, when);
        if (output) {
            for (int i = 0; i < frames; ++i) {
                if (channels == 1) {
                    *output++ = int16_t(std::lround((int(pcm[2*i]) + pcm[2*i+1]) * .5f * volume_));
                } else {
                    *output++ = int16_t(std::lround(pcm[2*i] * volume_));
                    *output++ = int16_t(std::lround(pcm[2*i+1] * volume_));
                }
            }
        }
        done += frames;
        through_ = start + (int64_t(done) * 1000000 + rate / 2) / rate;
        if (pending_.size() < 48) pending_.push_back(std::move(packet));
    }
}

void RealtimeMediaPlayer::run() {
    std::unique_lock lock(gate_);
    while (!stopping_) {
        wake_.wait(lock, [&] {
            return stopping_ || timeline_.pending_video() || timeline_.pending_audio() || !pending_.empty();
        });
        if (stopping_) break;
        const auto now = playback_now_us();
        // Maintain continuity across speaker mute, device changes and failed opens.
        if (timeline_.pending_audio() && through_ <= now) {
            const auto next = through_ ? through_ : timeline_.audio_start();
            if (next <= now) prepare(nullptr, 480, 48000, 2, now - next < 30000 ? next : now);
        }
        while (!pending_.empty() && pending_.front()->presentation_time.value <= now) {
            auto frame = std::move(pending_.front());
            pending_.pop_front();
            const auto time = frame->presentation_time.value;
            frame->discontinuous = !delivered_ || delivered_rate_ != frame->audio.sample_rate ||
                                   std::abs(time - delivered_) > 2000;
            delivered_rate_ = frame->audio.sample_rate;
            delivered_ = time + int64_t(frame->audio.samples_per_channel) * 1000000 / delivered_rate_;
            enqueue_(std::move(frame));
        }
        if (auto due = timeline_.video(now)) {
            latest_ = due->video;
            presented_ = now;
            auto packet = std::make_shared<RemoteMediaFrame>();
            packet->type = XMAX_MEDIA_VIDEO;
            packet->stream_id = stream_;
            packet->video = latest_;
            packet->presentation_time = {now, 1000000};
            packet->discontinuous = false;
            enqueue_(std::move(packet));
        }
        wake_.wait_for(lock, 3ms);
    }
}

void RealtimeMediaPlayer::speaker() {
    std::unique_lock lock(gate_);
    while (!stopping_) {
        wake_.wait(lock, [&] { return stopping_ || (volume_ > 0 && stream_ && timeline_.has_audio()); });
        if (stopping_) break;
        auto revision = revision_;
        lock.unlock();
        try {
            auto device = AudioRenderer::open();
            auto check = Clock::now() + 1s;
            for (;;) {
                device->write([&](int16_t* dest, int count, int rate, int channels, int64_t when) {
                    std::lock_guard guard(gate_);
                    if (revision != revision_) return false;
                    prepare(dest, count, rate, channels, when);
                    return true;
                });
                if (Clock::now() >= check) {
                    if (!device->still_default()) break;
                    check = Clock::now() + 1s;
                }
                std::unique_lock guard(gate_);
                if (!wake_.wait_for(guard, 4ms, [&] { return revision != revision_; })) continue;
                if (stopping_ || !volume_ || !stream_ || !timeline_.has_audio()) break;
                revision = revision_;
                guard.unlock();
                device->clear();
            }
        } catch (...) {
            // Route discovery and retries cannot block video or the host-clock fallback.
            std::unique_lock guard(gate_);
            wake_.wait_for(guard, 1s, [&] { return revision != revision_; });
        }
        lock.lock();
    }
}
} // namespace xmax::detail
