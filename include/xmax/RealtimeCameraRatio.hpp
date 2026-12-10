//
//  RealtimeCameraRatio.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "xmax.h"

namespace xmax {

/** Camera aspect ratios resolved using the selected realtime model. */
enum class RealtimeCameraRatio {
    /** 16:9 output. */
    ratio_16_9 = XMAX_CAMERA_RATIO_16_9,
    /** 9:16 output. */
    ratio_9_16 = XMAX_CAMERA_RATIO_9_16,
    /** 1:1 output. */
    ratio_1_1 = XMAX_CAMERA_RATIO_1_1,
    /** 3:4 output. */
    ratio_3_4 = XMAX_CAMERA_RATIO_3_4,
    /** 4:3 output. */
    ratio_4_3 = XMAX_CAMERA_RATIO_4_3
};
} // namespace xmax
