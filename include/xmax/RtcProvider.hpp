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
#include "RealtimeModel.hpp"
#include "error.hpp"
#include <string_view>
#include <vector>

namespace xmax {

/**
 * The RTC transport selected for the lifetime of a realtime controller.
 */
enum class RtcProvider {

    /**
     * Tencent Cloud TRTC.
     */
    trtc,

    /**
     * Agora RTC.
     */
    agora,

    /**
     * Volcengine RTC.
     */
    vertc
};

/**
 * Returns the wire identifier used to request a provider when creating a session.
 */
inline const char* provider_identifier(
    RtcProvider provider
) {
    switch (provider) {
    case RtcProvider::trtc:
        return "trtc";
    case RtcProvider::agora:
        return "agora";
    case RtcProvider::vertc:
        return "vertc";
    }
    throw error(
        XMAX_INVALID_ARGUMENT,
        "Unsupported RTC provider"
    );
}

/**
 * Returns the providers included in this SDK, with the model default first when available.
 */
inline std::vector<RtcProvider> supported_rtc_providers(
    std::string_view model
) {
    std::vector<RtcProvider> result;
    const auto add = [&](RtcProvider provider) {
        if (xmax_rtc_provider_available(provider_identifier(provider)))
            result.push_back(provider);
    };
    if (model == "x2.0")
        add(RtcProvider::vertc);
    add(
        RtcProvider::agora
    );
    add(
        RtcProvider::trtc
    );
    if (model != "x2.0")
        add(RtcProvider::vertc);
    return result;
}

/**
 * Lists installed providers for a built-in model.
 */
inline std::vector<RtcProvider> supported_rtc_providers(
    RealtimeModel model
) {
    return supported_rtc_providers(model_identifier(model));
}
} // namespace xmax
