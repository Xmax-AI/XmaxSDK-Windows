#pragma once
#include "Render/Playback/PlaybackTimeline.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace xmax::detail {

struct OutputOptions {
    int target = XMAX_AUDIO_TARGET_NONE;
    std::string device;
    float volume = 1;
    int offset = 0;
    bool video = true;
    bool uses_device() const {
        return target == XMAX_AUDIO_TARGET_DEFAULT || target == XMAX_AUDIO_TARGET_DEVICE;
    }
};

// Pulling a frame never waits for a device or invokes user code. The audio worker
// alone owns WASAPI resources. Device I/O and endpoint discovery run outside gate_.
class RealtimeMediaOutput {
  public:
    explicit RealtimeMediaOutput(OutputOptions options, bool local = false);
    ~RealtimeMediaOutput();
    void update(OutputOptions options);
    void bind(uint64_t stream);
    void submit(const PlaybackPacket& packet, int64_t now);
    void close();
    PlaybackPacket video();
    void render(xmax_media_audio_request& request);
    xmax_media_output_stats stats() const;
    void local_volume(float value);
  private:
    void run();
    void reset_locked();
    mutable std::mutex gate_;
    std::condition_variable wake_;
    PlaybackTimeline timeline_;
    OutputOptions options_;
    bool closed_ = false, failed_ = false, measured_ = false;
    uint64_t stream_ = 0, revision_ = 0;
    std::string device_;
    std::thread worker_;
};

// One per render controller. Each destination has its own cursor and memory budget.
class RealtimeMediaPlayer {
  public:
    void bind(uint64_t stream);
    void submit(const PlaybackPacket& packet);
    void add(const std::shared_ptr<RealtimeMediaOutput>& output);
    void close_outputs();
    void local(bool enabled, float gain);
    bool local_enabled() const;
    bool listening() const;
    PlaybackPacket local_video();
  private:
    mutable std::mutex gate_;
    uint64_t stream_ = 0;
    float volume_ = 0;
    std::shared_ptr<RealtimeMediaOutput> local_;
    std::vector<std::weak_ptr<RealtimeMediaOutput>> outputs_;
};
} // namespace xmax::detail
