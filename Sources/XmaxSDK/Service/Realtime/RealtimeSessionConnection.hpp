//
//  RealtimeSessionConnection.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/RTC/RoomJoinConfiguration.hpp"
#include <string_view>

namespace xmax::detail {

/**
 * The required Agora application ID.
 */
inline constexpr char agora_app_id[] = "5588dfe2e7874bd08ea28f4968ec2d40";

/**
 * The default VeRTC application ID.
 */
inline constexpr char vertc_app_id[] = "69a177e226e9b90176a86b96";

/**
 * The default TRTC application ID.
 */
inline constexpr char trtc_app_id[] = "1600126360";

/**
 * Returns the provider's built-in application ID before session creation.
 *
 * @param[in] provider The resolved transport for this connection.
 */
inline constexpr std::string_view default_rtc_app_id(
    RtcProvider provider
) noexcept {
    switch (provider) {
    case RtcProvider::agora:
        return agora_app_id;
    case RtcProvider::vertc:
        return vertc_app_id;
    case RtcProvider::trtc:
        return trtc_app_id;
    }
    return {};
}

/**
 * Session binding, including the result identity used by media and signaling.
 */
struct RtcSessionConnection : RtcRoomJoinConfiguration {

    /**
     * The service's result publisher, when provided.
     */
    std::string bot;

    /**
     * Creates an empty record for a disconnected session.
     */
    RtcSessionConnection() = default;

    /**
     * Creates an Agora connection with a separate result publisher.
     */
    RtcSessionConnection(
        std::string app,
        std::string channel,
        std::string account,
        std::string token,
        std::string result
    )
        : RtcRoomJoinConfiguration{std::move(app), std::move(channel), std::move(account), AgoraCredentials{std::move(token)}},
          bot(std::move(result)) {
    }
};
} // namespace xmax::detail
