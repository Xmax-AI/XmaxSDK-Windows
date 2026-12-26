//
//  VideoFrameScaler.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"

namespace xmax::detail {

/**
 * Copies and resizes the source into an owned frame.
 *
 * @param[in] source The pixel planes borrowed for this call.
 * @param[in] format The target width and height in pixels.
 * @param[in] normalize_chroma Whether to interleave I420 chroma into NV12.
 * @param[in] crop_to_fit Whether to crop the center to the target aspect ratio before scaling.
 *     Pass false to scale the entire source rectangle.
 * @param[in] buffers The camera pool for scaled planes, empty for independently allocated output.
 */
Frame copy_scaled_video_frame(
    const xmax_video_frame& source,
    xmax_video_format format,
    bool normalize_chroma,
    bool crop_to_fit = true,
    const std::weak_ptr<FrameBufferPool>& buffers = {}
);

} // namespace xmax::detail
