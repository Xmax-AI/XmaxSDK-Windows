#include "Render/Playback/PlaybackTimeline.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace xmax::detail {
namespace {
constexpr int64_t initial_buffer = 80000;
constexpr size_t video_limit = 128 * 1024 * 1024;
constexpr size_t audio_limit = 8 * 1024 * 1024;
constexpr int64_t jump_limit = 2000000;
constexpr int64_t fade_us = 2000;

int64_t duration(const AudioFrame& audio) {
    return (int64_t(audio.samples_per_channel) * 1000000 + audio.sample_rate / 2) / audio.sample_rate;
}
double sample(const AudioFrame& a, uint32_t index, int channel, int channels) {
    int16_t pcm[2]{};
    std::memcpy(pcm, a.data.data() + size_t(index) * a.channels * 2, a.channels * 2);
    if (a.channels == 1) return pcm[0];
    return channels == 1 ? (int(pcm[0]) + pcm[1]) * .5 : pcm[channel];
}
} // namespace

void PlaybackTimeline::reset() {
    video_.clear();
    audio_.clear();
    video_bytes_ = audio_bytes_ = 0;
    if (anchored_) ++stats_.resets;
    anchored_ = have_audio_ = false;
    late_audio_ = late_video_ = {};
    added_buffer_ = 0;
    submitted_until_ = -1;
    next_source_.reset();
    last_source_ = -1;
    source_correction_ = 0;
    last_video_ = -1;
    stats_.audio_us = stats_.video_us = -1;
    stats_.have_residual = false;
    cursor_.reset();
    previous_gain_ = 0;
    ratio_ = 1;
}

void PlaybackTimeline::offset(int ms) {
    if (ms * 1000LL == offset_us_) return;
    const bool video_only = offset_us_ <= 0 && ms <= 0;
    offset_us_ = ms * 1000LL;
    late_video_ = {};
    stats_.have_residual = false;
    // Moving a video deadline must not reset the PCM cursor, drift or gain.
    if (video_only) return;
    late_audio_ = {};
    submitted_until_ = -1;
    // Keep queued source frames. A configuration change invalidates only the mapping to
    // samples already submitted to this destination, never the other destinations.
    cursor_.reset();
    previous_gain_ = 0;
}

void PlaybackTimeline::pop_video() {
    video_bytes_ -= video_.front().frame->byte_size();
    video_.pop_front();
}
void PlaybackTimeline::pop_audio() {
    audio_bytes_ -= audio_.front().frame->byte_size();
    audio_.pop_front();
}

void PlaybackTimeline::observe_arrival(bool video, int64_t pts, int64_t now) {
    // A constant delay in one track (e.g. decoding or beauty processing) can
    // exceed the startup buffer. Clock-rate correction alone cannot fix that.
    // Rebase both tracks together only for sustained lateness, never one hiccup.
    constexpr int64_t extra_limit = 250000;
    if (added_buffer_ >= extra_limit || (video && !have_audio_)) return;
    auto& run = video ? late_video_ : late_audio_;
    const auto lead = pts - media_at(now) + std::max<int64_t>(0, video ? -offset_us_ : offset_us_);
    // Audio must arrive before the device's write deadline, not just before it is heard.
    if (lead >= (video ? 0 : 40000)) {
        run = {};
        return;
    }
    if (!run.count || now - run.first > 500000) run = {0, now, lead};
    run.best_lead = std::max(run.best_lead, lead);
    if (++run.count < 4 || now - run.first < 30000) return;
    const auto extra = std::min(extra_limit - added_buffer_, initial_buffer - run.best_lead);
    start_ += extra;
    added_buffer_ += extra;
    late_audio_ = late_video_ = {};
    // Never play a block twice if the old device queue already contained it.
    if (cursor_) submitted_until_ = std::max(submitted_until_, *cursor_);
    cursor_.reset();
    previous_gain_ = 0;
    stats_.have_residual = false;
    ++stats_.resets;
}

void PlaybackTimeline::push(PlaybackPacket packet, int64_t now) {
    const bool video = packet->type == XMAX_MEDIA_VIDEO;
    // Keep the source clock, including holes that a sample-count-only clock can conceal.
    int64_t pts = video ? packet->video->timestamp_us : packet->audio.render_time_ms * 1000;
    if (pts > std::numeric_limits<int64_t>::max() / 4) return;
    if (pts <= 0) {
        pts = anchored_ ? media_at(now) + initial_buffer : now;
        if (!video && next_source_ && std::abs(*next_source_ - double(pts)) <= 100000)
            pts = int64_t(std::llround(*next_source_));
    }
    if (anchored_ && std::abs(pts - media_at(now)) > jump_limit) reset();
    if (!anchored_) {
        anchored_ = true;
        origin_ = pts;
        start_ = now + initial_buffer;
    }
    const auto bytes = packet->byte_size();
    if (video) {
        if (bytes > video_limit || pts <= last_video_ || (!video_.empty() && pts <= video_.back().pts)) {
            ++stats_.skipped_video;
            return;
        }
        // Thin a long negative-offset queue instead of evicting every frame before it is due.
        const int64_t slots = std::clamp<int64_t>(video_limit / std::max<size_t>(bytes, 1), 3, 180);
        const auto interval = (initial_buffer + (have_audio_ ? std::max<int64_t>(0, -offset_us_) : 0)) /
                              (slots - 2);
        if (!video_.empty() && pts - video_.back().pts < interval) {
            ++stats_.skipped_video;
            return;
        }
        while (!video_.empty() && (video_.size() >= 180 || video_bytes_ + bytes > video_limit)) {
            pop_video();
            ++stats_.skipped_video;
        }
        observe_arrival(true, pts, now);
        video_bytes_ += bytes;
        video_.push_back({std::move(packet), pts});
    } else {
        if (bytes > audio_limit) return;
        // Millisecond RTC stamps jitter even with a complete PCM stream. Keep
        // adjacent sample blocks contiguous. Slowly absorb sustained source-rate
        // error, but preserve an actual gap instead of compressing missing time.
        const auto stamp = pts;
        double correction = 0;
        if (next_source_) {
            const double error = double(pts) - *next_source_;
            const bool batch = stamp == last_source_ && std::abs(error) <= 100000;
            const auto step_error = stamp - last_source_ - last_duration_;
            const bool continuous = std::abs(error) <= 5000 ||
                (std::abs(error) <= 20000 && std::abs(step_error) <= last_duration_ / 2);
            if (batch || continuous) {
                pts = int64_t(std::llround(*next_source_));
                // Ignore +/-3 ms quantization. Limit source correction to 1%.
                const double phase = batch ? 0. : error - std::clamp(error, -3000., 3000.);
                const double target = std::clamp(phase / 1000000., -.01, .01);
                correction = source_correction_ + .08 * (target - source_correction_);
            } else {
                if (!audio_.empty() && pts <= audio_.back().pts) return;
                next_source_.reset();
            }
        }
        if (!audio_.empty() && pts <= audio_.back().pts) return;
        last_source_ = stamp;
        last_duration_ = duration(packet->audio);
        source_correction_ = correction;
        const double period = packet->audio.samples_per_channel * 1000000. / packet->audio.sample_rate;
        next_source_ = next_source_.value_or(double(pts)) + period * (1. + correction);
        while (!audio_.empty() && (audio_.size() >= 2048 || audio_bytes_ + bytes > audio_limit))
            pop_audio();
        observe_arrival(false, pts, now);
        audio_bytes_ += bytes;
        audio_.push_back({std::move(packet), pts, int64_t(std::llround(*next_source_))});
        have_audio_ = true;
    }
}

int64_t PlaybackTimeline::audio_at(int64_t now) const {
    if (!cursor_ || now > device_until_ + 100000)
        return media_at(now) - std::max<int64_t>(0, offset_us_);
    return int64_t(std::llround(media_anchor_ + double(now - device_anchor_) * ratio_));
}

PlaybackPacket PlaybackTimeline::video(int64_t now) {
    if (video_.empty()) return {};
    const auto deadline = have_audio_ ? audio_at(now) + offset_us_ : media_at(now);
    PlaybackPacket result;
    while (!video_.empty() && video_.front().pts <= deadline) {
        if (result) ++stats_.skipped_video;
        result = video_.front().frame;
        last_video_ = video_.front().pts;
        pop_video();
    }
    if (result) {
        stats_.video_us = last_video_;
        stats_.have_residual = cursor_ && now <= device_until_ + 100000;
        stats_.residual_us = last_video_ - deadline;
    }
    return result;
}

int64_t PlaybackTimeline::render(int16_t* dest, int frames, int rate, int channels,
                                 float volume, int64_t first_audible) {
    std::fill_n(dest, size_t(frames) * channels, int16_t{0});
    if (!anchored_ || !have_audio_) return -1;
    // Compare the sample cursor to the media time at the *device* deadline, not the
    // time of this write. A late first write therefore skips obsolete audio.
    const auto ideal = media_at(first_audible) - std::max<int64_t>(0, offset_us_);
    if (!cursor_ || std::abs(double(ideal) - *cursor_) > 60000) {
        if (cursor_) ++stats_.resets;
        cursor_ = double(ideal);
        previous_gain_ = 0;
        ratio_ = 1;
    }
    const double drift = double(ideal) - *cursor_;
    const double target = 1 + std::clamp(drift / 2000000., -.003, .003);
    ratio_ += (target - ratio_) * .05;
    const double step = ratio_ * 1000000. / rate;
    media_anchor_ = *cursor_;
    device_anchor_ = first_audible;
    device_until_ = first_audible + int64_t(frames) * 1000000 / rate;
    for (int i = 0; i < frames; ++i, *cursor_ += step) {
        const double at = *cursor_;
        if (at < submitted_until_) continue;
        while (!audio_.empty() && (at >= audio_.front().end ||
               (audio_.size() > 1 && at >= audio_[1].pts))) pop_audio();
        if (audio_.empty() || at < audio_.front().pts) {
            if (at >= origin_) ++stats_.concealed_frames;
            previous_gain_ = 0;
            continue;
        }
        const auto& a = audio_.front().frame->audio;
        const auto end = audio_.front().end;
        const double pos = (at - audio_.front().pts) * a.samples_per_channel / (end - audio_.front().pts);
        const auto index = std::min(uint32_t(pos), a.samples_per_channel - 1);
        const double fraction = std::min(1., pos - index);
        const auto* following = audio_.size() > 1 && std::abs(audio_[1].pts - end) <= 1
                              ? &audio_[1].frame->audio : nullptr;
        previous_gain_ = std::min(1., previous_gain_ + step / fade_us);
        double gain = volume * previous_gain_;
        if (!following && end - at < fade_us) gain *= (end - at) / fade_us;
        for (int ch = 0; ch < channels; ++ch) {
            const double s = sample(a, index, ch, channels);
            const double next = index + 1 < a.samples_per_channel ? sample(a, index + 1, ch, channels)
                              : following ? sample(*following, 0, ch, channels) : s;
            dest[i * channels + ch] = int16_t(std::lround((s + (next - s) * fraction) * gain));
        }
    }
    return int64_t(std::llround(media_anchor_));
}

PlaybackMetrics PlaybackTimeline::metrics(int64_t now) const {
    auto result = stats_;
    if (cursor_) result.audio_us = audio_at(now);
    if (!audio_.empty())
        result.buffered_us = std::max<int64_t>(0, audio_.back().end - audio_at(now));
    return result;
}
} // namespace xmax::detail
