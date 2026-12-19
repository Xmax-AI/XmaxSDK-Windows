#include "Render/Playback/RealtimeMediaPlayer.hpp"
#include "Foundation/Media/Audio/AudioRenderer.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace xmax::detail {
namespace {
void validate(const OutputOptions& o) {
    require(o.target >= XMAX_AUDIO_TARGET_NONE && o.target <= XMAX_AUDIO_TARGET_CUSTOM &&
            (o.video || o.target != XMAX_AUDIO_TARGET_NONE) &&
            (o.target == XMAX_AUDIO_TARGET_DEVICE) == !o.device.empty() &&
            std::isfinite(o.volume) && o.volume >= 0 && o.volume <= 1 &&
            o.offset >= -5000 && o.offset <= 5000, XMAX_INVALID_ARGUMENT, "Invalid playback configuration");
}
} // namespace

RealtimeMediaOutput::RealtimeMediaOutput(OutputOptions options, bool local)
    : timeline_(options.video ? options.offset : 0), options_(std::move(options)) {
    validate(options_);
    if (options_.uses_device()) {
        // Explicit output creation must report an invalid destination synchronously.
        if (!local) AudioRenderer::open(options_.device);
        worker_ = std::thread([this] { run(); });
    }
}

RealtimeMediaOutput::~RealtimeMediaOutput() {
    close();
    if (worker_.joinable()) worker_.join();
}

void RealtimeMediaOutput::reset_locked() {
    ++revision_;
    timeline_.reset();
    measured_ = failed_ = false;
    device_.clear();
    wake_.notify_all();
}

void RealtimeMediaOutput::bind(uint64_t stream) {
    std::lock_guard lock(gate_);
    if (closed_) return;
    stream_ = stream;
    reset_locked();
}

void RealtimeMediaOutput::close() {
    std::lock_guard lock(gate_);
    if (closed_) return;
    closed_ = true;
    stream_ = 0;
    reset_locked();
}

void RealtimeMediaOutput::local_volume(float value) {
    std::lock_guard lock(gate_);
    options_.volume = value;
}

void RealtimeMediaOutput::update(OutputOptions options) {
    validate(options);
    std::unique_lock lock(gate_);
    require(!closed_, XMAX_INVALID_STATE, "Output closed");
    const bool switched = options.target != options_.target || options.device != options_.device;
    if (switched && options.uses_device()) {
        lock.unlock();
        AudioRenderer::open(options.device);
        lock.lock();
        require(!closed_, XMAX_INVALID_STATE, "Output closed");
        if (!worker_.joinable()) worker_ = std::thread([this] { run(); });
    }
    if (switched || options.video != options_.video) reset_locked();
    if (options.offset != options_.offset || options.video != options_.video) {
        timeline_.offset(options.video ? options.offset : 0);
        // Revision invalidates queued audio and reopens WASAPI. Non-positive
        // offsets only change video timing, even when restored to zero.
        if (!switched && options.video == options_.video && options.video &&
            (options.offset > 0 || options_.offset > 0)) {
            ++revision_;
            wake_.notify_all();
        }
    }
    options_ = std::move(options);
}

void RealtimeMediaOutput::submit(const PlaybackPacket& packet, int64_t now) {
    std::lock_guard lock(gate_);
    if (closed_ || !stream_ || stream_ != packet->stream_id) return;
    if (packet->video ? !options_.video : options_.target == XMAX_AUDIO_TARGET_NONE) return;
    bool first = !timeline_.has_audio();
    timeline_.push(packet, now);
    if (first && timeline_.has_audio()) wake_.notify_one();
}

PlaybackPacket RealtimeMediaOutput::video() {
    std::lock_guard lock(gate_);
    return closed_ ? nullptr : timeline_.video(playback_now_us());
}

void RealtimeMediaOutput::render(xmax_media_audio_request& r) {
    require(r.data && r.sample_rate >= 8000 && r.sample_rate <= 192000 && r.channels >= 1 && r.channels <= 2 &&
            r.frames > 0 && r.frames <= r.sample_rate / 10 && r.capacity >= 2 * r.frames * r.channels &&
            uintptr_t(r.data) % alignof(int16_t) == 0 && r.first_sample_delay_us >= 0 &&
            r.first_sample_delay_us <= 1000000, XMAX_INVALID_ARGUMENT, "Invalid PCM request");
    std::lock_guard lock(gate_);
    require(!closed_ && options_.target == XMAX_AUDIO_TARGET_CUSTOM && revision_ == r.revision,
            XMAX_INVALID_STATE, "Stale audio request or wrong output type");
    measured_ = r.measured != 0;
    r.presentation_us = timeline_.render(reinterpret_cast<int16_t*>(r.data), int(r.frames), int(r.sample_rate),
        int(r.channels), options_.volume, playback_now_us() + r.first_sample_delay_us);
}

xmax_media_output_stats RealtimeMediaOutput::stats() const {
    std::lock_guard lock(gate_);
    const auto metrics = timeline_.metrics(playback_now_us());
    xmax_media_output_stats result{};
    result.struct_size = sizeof(result);
    result.closed = closed_;
    result.device_error = failed_;
    result.measured_clock = measured_;
    result.active = timeline_.ready();
    result.stream_id = stream_;
    result.revision = revision_;
    result.audio_us = metrics.audio_us;
    result.video_us = metrics.video_us;
    result.buffered_us = metrics.buffered_us;
    result.has_residual = metrics.have_residual;
    result.residual_us = metrics.residual_us;
    result.skipped_video = metrics.skipped_video;
    result.concealed_frames = metrics.concealed_frames;
    result.resets = metrics.resets;
    std::memcpy(result.device_id, device_.data(), std::min(device_.size(), sizeof(result.device_id) - 1));
    return result;
}

void RealtimeMediaOutput::run() {
    using namespace std::chrono_literals;
    std::unique_lock lock(gate_);
    while (!closed_) {
        wake_.wait(lock, [&] { return closed_ || (options_.uses_device() && timeline_.has_audio()); });
        if (closed_) return;
        const auto revision = revision_;
        const auto requested = options_.device;
        lock.unlock();
        try {
            auto device = AudioRenderer::open(requested);
            {
                std::lock_guard guard(gate_);
                if (revision == revision_) {
                    device_ = device->id();
                    failed_ = false;
                }
            }
            auto next_check = Clock::now() + 1s;
            for (;;) {
                if (!device->write([&](int16_t* dest, int count, int rate, int channels, int64_t when, bool measured) {
                    std::lock_guard guard(gate_);
                    if (revision != revision_) return false;
                    measured_ = measured;
                    timeline_.render(dest, count, rate, channels, options_.volume, when);
                    return true;
                })) break;
                if (requested.empty() && Clock::now() >= next_check) {
                    if (!device->still_default()) break;
                    next_check = Clock::now() + 1s;
                }
                std::unique_lock guard(gate_);
                if (wake_.wait_for(guard, 4ms, [&] { return revision != revision_; })) break;
            }
        } catch (...) {
            // Retain the explicit ID. Never leak meeting audio to the default speakers.
            std::unique_lock guard(gate_);
            if (revision == revision_) {
                failed_ = true;
                measured_ = false;
                device_.clear();
                wake_.wait_for(guard, 1s, [&] { return revision != revision_; });
            }
        }
        lock.lock();
    }
}

void RealtimeMediaPlayer::bind(uint64_t stream) {
    std::lock_guard lock(gate_);
    stream_ = stream;
    if (local_) local_->bind(stream);
    if (!stream && !volume_) local_.reset();
    for (auto& weak : outputs_)
        if (auto route = weak.lock()) route->bind(stream);
}

void RealtimeMediaPlayer::add(const std::shared_ptr<RealtimeMediaOutput>& output) {
    std::lock_guard lock(gate_);
    outputs_.erase(std::remove_if(outputs_.begin(), outputs_.end(),
        [](const auto& route) { return route.expired(); }), outputs_.end());
    output->bind(stream_);
    outputs_.push_back(output);
}

void RealtimeMediaPlayer::close_outputs() {
    std::lock_guard lock(gate_);
    for (auto& weak : outputs_)
        if (auto route = weak.lock()) route->close();
    outputs_.clear();
    local_.reset();
    volume_ = 0;
}

void RealtimeMediaPlayer::local(bool enabled, float gain) {
    std::lock_guard lock(gate_);
    volume_ = enabled ? gain : 0;
    // Start a clock only when monitoring is first requested. Once active, mute
    // changes gain alone so dragging the volume through zero never jumps video.
    if (!enabled) local_.reset();
    if (volume_ && !local_) {
        local_ = std::make_shared<RealtimeMediaOutput>(
            OutputOptions{XMAX_AUDIO_TARGET_DEFAULT, {}, gain, 0, true}, true);
        local_->bind(stream_);
    }
    if (local_) local_->local_volume(volume_);
}

bool RealtimeMediaPlayer::local_enabled() const {
    std::lock_guard lock(gate_);
    return local_ != nullptr;
}

bool RealtimeMediaPlayer::listening() const {
    std::lock_guard lock(gate_);
    return local_ || std::any_of(outputs_.begin(), outputs_.end(),
        [](const auto& route) { return !route.expired(); });
}

void RealtimeMediaPlayer::submit(const PlaybackPacket& packet) {
    std::lock_guard lock(gate_);
    const auto now = playback_now_us();
    if (local_) local_->submit(packet, now);
    for (auto& weak : outputs_)
        if (auto route = weak.lock()) route->submit(packet, now);
}

PlaybackPacket RealtimeMediaPlayer::local_video() {
    std::lock_guard lock(gate_);
    auto frame = local_ ? local_->video() : nullptr;
    if (frame && XmaxLogger::is_enabled(XMAX_LOG_PERFORMANCE)) {
        const auto s = local_->stats();
        // Timing only. No endpoint identifiers, pixels, or samples in diagnostics.
        XmaxLogger::write(LogCategory::Render, XMAX_LOG_DEBUG, [&](auto) {
            return std::string("Local playback valid=") + std::to_string(s.has_residual) +
                   " skew_us=" + std::to_string(s.residual_us) +
                   " measured=" + std::to_string(s.measured_clock) +
                   " buffered_us=" + std::to_string(s.buffered_us) +
                   " concealed=" + std::to_string(s.concealed_frames) +
                   " skipped=" + std::to_string(s.skipped_video) +
                   " resets=" + std::to_string(s.resets);
        }, XMAX_LOG_PERFORMANCE);
    }
    return frame;
}
} // namespace xmax::detail
