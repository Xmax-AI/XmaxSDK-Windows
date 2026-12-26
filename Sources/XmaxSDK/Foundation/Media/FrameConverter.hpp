//
//  FrameConverter.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"
#include <cstddef>

namespace xmax::detail {

/**
 * Copies camera RGB32 rows into tightly packed BGRA, replacing the unused fourth byte with 255.
 *
 * @param[in] source The first logical row of the locked image.
 * @param[in] pitch The signed byte distance to the next row, at least four bytes per pixel in magnitude.
 * @param[out] destination Independent storage for width times height BGRA pixels.
 * @param[in] width The number of active pixels per row.
 * @param[in] height The number of rows.
 */
void copy_camera_rgb32(
    const uint8_t* source,
    ptrdiff_t pitch,
    uint8_t* destination,
    uint32_t width,
    uint32_t height
) noexcept;

/**
 * Converts borrowed pixels directly into owned BGRA storage before the source planes are recycled.
 *
 * @param[in] source The pixel view with byte strides and accessible plane sizes.
 * @param[in] buffers The originating camera pool, if the converted pixels belong to a capture session.
 *
 * @return A packed BGRA frame with the source dimensions and timestamp.
 */
Frame bgra_frame(
    const xmax_video_frame& source,
    const std::weak_ptr<FrameBufferPool>& buffers = {}
);

/**
 * Converts or copies a supported frame to owned BGRA pixels.
 *
 * @param[in] source The valid source frame; its pixels must remain valid until this synchronous call
 * returns.
 *
 * @return An independently owned BGRA frame preserving source dimensions and timestamp.
 */
Frame bgra_frame(
    const Frame& source
);

} // namespace xmax::detail
