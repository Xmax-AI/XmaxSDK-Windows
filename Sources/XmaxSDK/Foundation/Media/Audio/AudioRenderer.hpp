#pragma once
#include "Foundation/Common.hpp"
#include <algorithm>

namespace xmax::detail {

inline int64_t playback_now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

// Predict the next block from samples already submitted. A WASAPI clock
// observation and a padding estimate can disagree by several device periods.
// Slew small errors so switching sources cannot jump the video deadline.
class AudioPresentationClock {
  public:
    int64_t schedule(int64_t now, int64_t delay, uint32_t frames, int rate) {
        constexpr int64_t discontinuity_us = 50000;
        constexpr int64_t tolerance_us = 2000;
        constexpr int64_t max_slew_us = 400;
        const int64_t observed = now + delay;
        const auto error = observed - next_;
        auto first = observed;
        if (next_ && next_ >= now - tolerance_us && error > -discontinuity_us && error < discontinuity_us) {
            first = next_ + std::clamp(error / 16, -max_slew_us, max_slew_us);
        }
        // A new endpoint, an underrun or a large clock step re-anchors immediately.
        next_ = first + (int64_t(frames) * 1000000 + rate / 2) / rate;
        return first;
    }

  private:
    int64_t next_ = 0;
};

// Owned and used on a single audio thread. An empty id follows the default render endpoint.
class AudioRenderer {
  public:
    using Fill = std::function<bool(int16_t*, int, int, int, int64_t, bool)>;
    virtual ~AudioRenderer() = default;
    virtual bool write(const Fill& fill) = 0;
    virtual bool still_default() const = 0;
    virtual std::string id() const = 0;
    static std::unique_ptr<AudioRenderer> open(const std::string& id);
};

} // namespace xmax::detail
