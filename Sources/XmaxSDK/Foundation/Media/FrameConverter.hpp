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

namespace xmax::detail {

/**
 * Converts borrowed pixels directly into owned BGRA storage before the source planes are recycled.
 *
 * @param[in] source The pixel view with byte strides and accessible plane sizes.
 * @return A packed BGRA frame with the source dimensions and timestamp.
 */
Frame bgra_frame(
    const xmax_video_frame& source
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
