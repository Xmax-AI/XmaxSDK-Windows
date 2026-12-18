#pragma once
#include "Foundation/Common.hpp"

namespace xmax::detail {

inline int64_t playback_now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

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
