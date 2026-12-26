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
#include <array>
#include <mutex>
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
 * Reuses released pixel planes across threads within one capture or local delivery session.
 */
class FrameBufferPool {
public:

    /**
     * Takes an exact-size plane, allocating outside the lock if no matching plane is idle.
     *
     * @param[in] bytes The full byte count the caller will overwrite.
     *
     * @return Exclusive storage whose previous contents must not be read.
     */
    std::vector<uint8_t> acquire(
        size_t bytes
    );

    /**
     * Returns an unused plane without retaining the frame or its metadata.
     *
     * @param[in] plane The storage relinquished by its last owner.
     */
    void release(
        std::vector<uint8_t> plane
    ) noexcept;

private:

    /**
     * Serializes checkout and return of idle planes.
     */
    std::mutex mutex_;

    /**
     * Idle planes for capture, scaling, rotation and preview, bounded by both count and total capacity.
     */
    std::array<std::vector<uint8_t>, 12> idle_;

    /**
     * The combined capacity of idle planes in bytes.
     */
    size_t retained_ = 0;
};

/**
 * Owns video pixels and their layout; external views borrow storage without transferring ownership.
 */
struct Frame {

    /**
     * Creates a frame without allocating pixel storage.
     */
    Frame() = default;

    /**
     * Copies pixels into independently owned storage.
     */
    Frame(
        const Frame&
    ) = default;

    /**
     * Transfers the pixels and their return destination.
     */
    Frame(
        Frame&&
    ) noexcept = default;

    /**
     * Replaces the frame with an independent copy.
     */
    Frame& operator=(
        const Frame&
    ) = default;

    /**
     * Replaces the frame with transferred storage.
     */
    Frame& operator=(
        Frame&&
    ) noexcept = default;

    /**
     * Returns owned planes to the originating pool if it is still active.
     */
    ~Frame();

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
     * The originating pool. Retaining a frame does not keep the session's cache alive.
     */
    std::weak_ptr<FrameBufferPool> buffers;

    /**
     * The video plane storage, with plane count and layout determined by pixel format.
     */
    std::vector<uint8_t> planes[3];

    /**
     * The row stride of each plane, in bytes rather than pixels.
     */
    size_t strides[3]{};

    /**
     * Prepares an output plane for a complete overwrite, without preserving its prior contents.
     *
     * @param[in] plane The zero-based output plane index.
     * @param[in] bytes The exact number of bytes to write, including any padding.
     */
    void prepare_plane(
        size_t plane,
        size_t bytes
    );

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
     * @param[in] pool Optional storage for the independent copy of the active rows.
     *
     * @return A frame owning its pixels independently of the source planes.
     */
    static Frame copy(
        const xmax_video_frame& source,
        const std::weak_ptr<FrameBufferPool>& pool = {}
    );
};

/**
 * Rotates an owned camera frame in clockwise quarter turns.
 *
 * @param[in] frame The BGRA or NV12 frame with its source row strides.
 * @param[in] degrees The clockwise angle. Only 90, 180 and 270 change the pixels.
 *
 * @return A tightly packed rotated frame or the unchanged input.
 */
Frame rotate_camera_frame(
    Frame frame,
    unsigned degrees
);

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
