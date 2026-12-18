//
//  RtcFactory.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/RTC/RtcManaging.hpp"

namespace xmax::detail {

/**
 * Binds the selected provider to all subsequent connections of one controller.
 */
RtcFactory rtc_factory(
    RtcProvider provider
);

} // namespace xmax::detail
