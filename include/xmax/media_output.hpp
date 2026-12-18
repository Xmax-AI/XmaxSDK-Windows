#pragma once
#include "media_frame.hpp"

namespace xmax {

/** An independent playback destination. Application code can poll video at render cadence. */
class media_output : public detail::owner<xmax_media_output, xmax_media_output_release> {
  public:
    using owner::owner;

    /** Reconfigure this output only. */
    void update(const xmax_media_output_options& options) {
        check(xmax_media_output_update(get(), &options));
    }

    /** Acquires the latest due frame. An empty owner means no new picture is due. */
    media_frame acquire_video() {
        xmax_media_frame frame = nullptr;
        check(xmax_media_output_acquire_video(get(), &frame));
        return media_frame(frame);
    }

    /** Pulls PCM from a custom destination using a device-relative presentation deadline. */
    void render_audio(xmax_media_audio_request& request) {
        check(xmax_media_output_render_audio(get(), &request));
    }

    /** Returns a snapshot of the playback timeline and device state. */
    xmax_media_output_stats statistics() const {
        xmax_media_output_stats result{};
        result.struct_size = sizeof(result);
        check(xmax_media_output_get_stats(get(), &result));
        return result;
    }
};
} // namespace xmax
