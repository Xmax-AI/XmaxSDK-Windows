//
//  RoomJoinConfiguration.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/RTC/RtcProvider.hpp"
#include <variant>

namespace xmax::detail {

/**
 * Short-lived Agora room authorization.
 */
struct AgoraCredentials {

    /**
     * Channel access token.
     */
    std::string token;
};

/**
 * Short-lived VeRTC room authorization.
 */
struct VeRtcCredentials {

    /**
     * Room access token.
     */
    std::string token;
};

/**
 * TRTC authorizations for a string-ID room.
 */
struct TrtcCredentials {

    /**
     * User login signature.
     */
    std::string user_sig;

    /**
     * String room entry authorization.
     */
    std::string private_map_key;
};

/**
 * Native room identity and mutually exclusive provider credentials.
 */
struct RtcRoomJoinConfiguration {

    /**
     * RTC application, independent of the Xmax account.
     */
    std::string app_id;

    /**
     * Room identifier. Preserve leading zeros.
     */
    std::string room;

    /**
     * Publishing RTC account.
     */
    std::string user;

    /**
     * Secret values must never be logged.
     */
    std::variant<AgoraCredentials, VeRtcCredentials, TrtcCredentials> credentials;

    /**
     * Returns the transport implied by the typed credentials.
     */
    RtcProvider provider() const {
        if (std::holds_alternative<VeRtcCredentials>(credentials))
            return RtcProvider::vertc;
        if (std::holds_alternative<TrtcCredentials>(credentials))
            return RtcProvider::trtc;
        return RtcProvider::agora;
    }

    /**
     * Returns the current room token for token-based services.
     */
    const std::string& room_token() const {
        if (auto* agora = std::get_if<AgoraCredentials>(&credentials))
            return agora->token;
        return std::get<VeRtcCredentials>(credentials).token;
    }
};
} // namespace xmax::detail
