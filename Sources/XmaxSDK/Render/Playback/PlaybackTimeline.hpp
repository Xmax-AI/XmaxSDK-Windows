// Shared time for the preview, local monitoring and playback listener. All times here are microseconds.
#pragma once
#include "Foundation/Media/RemoteMediaFrame.hpp"
#include <deque>
#include <optional>

namespace xmax::detail {

using PlaybackPacket = std::shared_ptr<const RemoteMediaFrame>;

struct PlaybackMetrics {
    uint64_t concealed_frames = 0, resets = 0;
    int64_t audio_us = -1, buffered_us = 0;
};

// No sleeping or device calls. The owner serializes ingress, rendering and presentation.
// A device asks for the PCM that will be heard at a particular local monotonic time.
class PlaybackTimeline {
  public:
    explicit PlaybackTimeline(int offset_ms = 0) { offset(offset_ms); }
    void reset();
    // Returns true when the previous audio schedule is invalidated.
    bool offset(int ms);
    void push(PlaybackPacket packet, int64_t now);
    PlaybackPacket video(int64_t now);
    int64_t render(int16_t* dest, int frames, int rate, int channels, int64_t first_audible);
    PlaybackMetrics metrics(int64_t now) const;
    int64_t audio_start() const {
        return start_ + (audio_.front().pts - origin_) + (offset_us_ > 0 ? offset_us_ : 0);
    }
    uint64_t resets() const { return stats_.resets; }
    bool pending_audio() const { return !audio_.empty(); }
    bool pending_video() const { return !video_.empty(); }
    bool has_audio() const { return have_audio_; }
    size_t video_count() const { return video_.size(); }
    size_t audio_count() const { return audio_.size(); }
  private:
    struct Queued { PlaybackPacket frame; int64_t pts; int64_t end = 0; };
    struct LateRun {
        int count = 0;
        int64_t first = 0, best_lead = 0;
    };
    LateRun late_audio_, late_video_;
    int64_t added_buffer_ = 0;
    double submitted_until_ = -1;
    void observe_arrival(bool video, int64_t pts, int64_t now);
    std::deque<Queued> video_, audio_;
    PlaybackMetrics stats_;
    size_t video_bytes_ = 0, audio_bytes_ = 0;
    bool anchored_ = false, have_audio_ = false;
    int64_t origin_ = 0, start_ = 0, offset_us_ = 0, last_video_ = -1;
    std::optional<double> cursor_, next_source_;
    int64_t last_source_ = -1, last_duration_ = 0;
    double source_correction_ = 0;
    double ratio_ = 1, previous_gain_ = 0;
    int64_t device_anchor_ = 0, device_until_ = 0;
    double media_anchor_ = 0;
    int64_t media_at(int64_t now) const { return origin_ + (now - start_); }
    int64_t audio_at(int64_t now) const;
    void pop_video();
    void pop_audio();
};

} // namespace xmax::detail
