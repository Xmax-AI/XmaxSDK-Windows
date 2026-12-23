#pragma once
#include "Render/Playback/PlaybackTimeline.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace xmax::detail {

// One timeline per result. The clock worker publishes due video and pre-gain
// audio to the bounded delivery queue. Only the speaker worker touches WASAPI.
class RealtimeMediaPlayer {
  public:
    using Enqueue = std::function<void(std::shared_ptr<RemoteMediaFrame>)>;
    explicit RealtimeMediaPlayer(Enqueue enqueue);
    ~RealtimeMediaPlayer();
    void bind(uint64_t stream);
    void submit(const PlaybackPacket& packet);
    void monitor(float volume);
    float monitor();
    void offset(int milliseconds);
    std::shared_ptr<Frame> take_video();
    void shutdown();

  private:
    void run();
    void speaker();
    void prepare(int16_t* output, int count, int rate, int channels, int64_t when);
    void flush();
    std::mutex gate_;
    std::condition_variable wake_;
    PlaybackTimeline timeline_;
    Enqueue enqueue_;
    std::deque<std::shared_ptr<RemoteMediaFrame>> pending_;
    std::shared_ptr<Frame> latest_;
    uint64_t stream_ = 0, revision_ = 0;
    int64_t through_ = 0, delivered_ = 0, presented_ = 0;
    uint32_t delivered_rate_ = 0;
    float volume_ = 0;
    bool stopping_ = false;
    std::thread clock_, speaker_;
};
} // namespace xmax::detail
