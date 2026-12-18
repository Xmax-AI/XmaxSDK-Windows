//
//  EncodingController.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Stream/Encoding/EncodingBitratePolicy.hpp"
#include "Stream/Quality/QualityController.hpp"
#include "Foundation/RTC/RtcManaging.hpp"

namespace xmax::detail {

/**
 * Resolves bitrate and degradation settings, committing overrides only after native configuration succeeds.
 */
class EncodingController {

  public:

    explicit EncodingController(uint32_t minimum_pixels) : minimum_pixels_(minimum_pixels) {}

    /** Selects the transport-specific adaptation policy before configuring the uplink. */
    void provider(RtcProvider provider) { provider_ = provider; }

    /** Resolves the selected model's uplink dimensions and frame rate for a quality level. */
    xmax_video_format format(xmax_video_format baseline, int level) const {
        auto value = quality_format(baseline, level, false, minimum_pixels_);
        if (provider_ == RtcProvider::trtc) {
            value.width = baseline.width;
            value.height = baseline.height;
        }
        return value;
    }

    /**
     * Resolves uplink encoding for a quality level.
     *
     * @param[in] baseline The baseline media encoding format.
     * @param[in] level The target quality level, in [1, 5].
     *
     * @return The level's dimensions, frame rate, bitrate limits, and degradation preference.
     */
    VideoEncodingConfiguration resolve(
        xmax_video_format baseline,
        int level
    ) const {
        const auto resolved = format(baseline, level);
        const auto budget = bitrate(provider_ == RtcProvider::trtc ? baseline : resolved);
        const int maximum = value_.maximum_bitrate_kbps == 0
                                ? budget.second
                                : value_.maximum_bitrate_kbps;
        const int minimum =
            value_.minimum_bitrate_kbps < 0 ? std::min(500, maximum) : value_.minimum_bitrate_kbps;
        require(
            minimum <= maximum,
            XMAX_INVALID_ARGUMENT,
            "Minimum bitrate exceeds maximum bitrate"
        );
        return {resolved, minimum, maximum, value_.preference, mirrored_};
    }

    /**
     * Validates and applies overrides, restoring previous values if native configuration fails.
     *
     * @param[in] value The bitrate limits and degradation preference.
     * @param[in] baseline The baseline encoding format; dimensions are 0 before media preparation.
     * @param[in] level The current uplink level.
     * @param[in] rtc The joined RTC backend, or null when disconnected.
     */
    void configure(
        xmax_encoding_config value,
        xmax_video_format baseline,
        int level,
        RtcManaging* rtc
    ) {
        validate(value);
        const auto previous = value_;
        value_ = value;
        try {
            if (rtc)
                rtc->configure_video_encoding(resolve(baseline, level));
        } catch (...) {
            value_ = previous;
            throw;
        }
    }

    /** Checks encoding limits before a media binding is changed. */
    static void validate(xmax_encoding_config value) {
        require(
            value.minimum_bitrate_kbps >= -1 && value.minimum_bitrate_kbps <= 100000 &&
                value.maximum_bitrate_kbps >= 0 && value.maximum_bitrate_kbps <= 100000 &&
                (value.maximum_bitrate_kbps == 0 || value.minimum_bitrate_kbps < 0 ||
                 value.minimum_bitrate_kbps <= value.maximum_bitrate_kbps) &&
                value.preference >= XMAX_ENCODER_AUTO && value.preference <= XMAX_ENCODER_MAINTAIN_QUALITY,
            XMAX_INVALID_ARGUMENT,
            "Invalid video encoding configuration"
        );

    }

    /**
     * Returns automatic bitrate limits with a preference for maintaining the frame rate.
     */
    static constexpr xmax_encoding_config defaults() {
        return {
            sizeof(xmax_encoding_config),
            -1,
            0,
            XMAX_ENCODER_MAINTAIN_FRAMERATE
        };
    }

    /** Returns the current encoder overrides. */
    xmax_encoding_config config() const { return value_; }

    /**
     * Applies uplink encoding mirroring, restoring the previous value if native updates fail.
     *
     * @param[in] enabled Whether to horizontally mirror the published video.
     * @param[in] baseline The current media's baseline encoding format.
     * @param[in] level The current uplink quality level.
     * @param[in] rtc The active RTC backend, or null when disconnected.
     */
    void mirror(
        bool enabled,
        xmax_video_format baseline,
        int level,
        RtcManaging* rtc
    ) {
        if (mirrored_ == enabled)
            return;
        const auto previous = mirrored_;
        mirrored_ = enabled;
        try {
            if (rtc)
                rtc->configure_video_encoding(resolve(
                    baseline,
                    level
                ));
        } catch (...) {
            mirrored_ = previous;
            throw;
        }
    }

  private:
    /** TRTC retains its initial dimensions and bitrate during adaptation. */
    RtcProvider provider_ = RtcProvider::agora;


    const uint32_t minimum_pixels_;

    /**
     * The uplink mirror setting for the current and next connection.
     */
    bool mirrored_ = false;

    /**
     * The unspecified minimum bitrate defaults to min(500, maximum bitrate), in kbps.
     */
    xmax_encoding_config value_ = defaults();
};
} // namespace xmax::detail
