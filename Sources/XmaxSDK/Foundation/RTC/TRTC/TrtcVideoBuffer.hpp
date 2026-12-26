//
//  TrtcVideoBuffer.hpp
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
 * Packs a video frame with optional horizontal mirroring into contiguous I420 for TRTC.
 *
 * @param[in] frame The even-sized BGRA, NV12 or I420 frame with readable source strides.
 * @param[in] mirror Whether to reverse each row of the output planes.
 * @param[out] buffer The packed Y, U and V planes, reusing storage when possible.
 */
void pack_trtc_video(
    const Frame& frame,
    bool mirror,
    std::vector<uint8_t>& buffer
);
} // namespace xmax::detail
