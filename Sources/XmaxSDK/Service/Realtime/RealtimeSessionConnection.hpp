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

namespace xmax::detail {

/**
 * The Agora application used by the realtime service.
 */
inline constexpr char realtime_rtc_app_id[] = "5588dfe2e7874bd08ea28f4968ec2d40";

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
