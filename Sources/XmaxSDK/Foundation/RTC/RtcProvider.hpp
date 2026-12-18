//
//  RtcProvider.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Common.hpp"
#include "xmax/RtcProvider.hpp"
#include <optional>

namespace xmax::detail {

/**
 * Decodes a caller selection. An absent selection is distinct from an explicit default.
 */
inline std::optional<RtcProvider> parse_provider(
    const char* id
) {
    if (!id)
        return {};
    for (auto provider : {RtcProvider::agora, RtcProvider::trtc, RtcProvider::vertc})
        if (std::string_view(id) == provider_identifier(provider))
            return provider;
    throw Error(
        XMAX_INVALID_ARGUMENT,
        "Unsupported RTC provider"
    );
}

/**
 * Reports the compiled adapter set without initializing any engine.
 */
bool rtc_available(
    RtcProvider provider
) noexcept;

} // namespace xmax::detail
