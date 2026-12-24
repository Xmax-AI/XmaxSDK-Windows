//
//  VideoFrame.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Common.hpp"
#include <optional>
#include <string>

namespace xmax::detail {

/**
 * Identifies a submitted input or a decoded result carrying the same video metadata.
 */
struct VideoFrameMetadata {

    /**
     * The signaling task ID, empty when the frame carries no valid task identity.
     */
    std::string task_id;

    /**
     * The input sequence number within the task, if supplied by the sender.
     */
    std::optional<int64_t> frame_id;
};

/**
 * Owns video pixels and their layout; external views borrow storage without transferring ownership.
 */
struct Frame {

    /**
     * The pixel format determining plane count and layout.
     */
    xmax_pixel_format format = XMAX_BGRA;

    /**
     * The video width, in pixels.
     */
    uint32_t width = 0;

    /**
     * The video height, in pixels.
     */
    uint32_t height = 0;

    /**
     * The strictly increasing monotonic timestamp, in microseconds, within one input binding.
     */
    int64_t timestamp_us = 0;

    /**
     * The horizontal presentation-mirror flag; pixels and publication direction are unchanged.
     */
    bool presentation_mirrored = false;

    /**
     * Whether this result can confirm startup. Transports without frame metadata use pixel readiness.
     */
    bool generation_confirmed = true;

    /**
     * The identity of this frame, independent of any earlier startup confirmation.
     */
    VideoFrameMetadata metadata;

    // H.273 color tags on decoded RTC pixels. Value 2 means unspecified.
    uint8_t color_primaries = 2;
    uint8_t color_transfer = 2;

    /**
     * The video plane storage, with plane count and layout determined by pixel format.
     */
    std::vector<uint8_t> planes[3];

    /**
     * The row stride of each plane, in bytes rather than pixels.
     */
    size_t strides[3]{};

    /**
     * Returns a borrowed pixel-layout view without extending storage lifetime.
     *
     * @return A read-only pixel view valid until this frame is modified or destroyed.
     */
    xmax_video_frame view() const;

    /**
     * Validates an external frame view and copies its active rows into owned storage.
     *
     * @param[in] source The read-only view to validate and copy; each plane must declare its complete
     * accessible size.
     *
     * @return A frame owning its pixels independently of the source planes.
     */
    static Frame copy(
        const xmax_video_frame& source
    );
};

// Rotates owned BGRA or NV12 pixels clockwise by a right angle.
Frame rotate_camera_frame(Frame frame, unsigned degrees);

/**
 * Validates video layout dimensions and frame rate independently of generation model limits.
 *
 * @param[in] f Even dimensions in [2, 8192] and a positive nominal frame rate.
 */
void validate_format(
    xmax_video_format f
);

/**
 * Validates pixel format, plane pointers, byte strides, accessible sizes, and dimensions.
 *
 * @param[in] s The read-only frame view; pixel storage remains valid during validation.
 */
void validate_frame(
    const xmax_video_frame& s
);
} // namespace xmax::detail
