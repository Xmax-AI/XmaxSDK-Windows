//
//  RealtimeSession.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Service/Realtime/RealtimeSessionConnection.hpp"

namespace xmax::detail {

/**
 * The server-session identifier and validated RTC connection information.
 */
struct RealtimeSession {

    /**
     * The server-session identifier used for keepalive, closing, and failure rollback.
     */
    std::string id;

    /**
     * The RTC connection information allocated by the session.
     */
    RtcSessionConnection room;

    /**
     * The optional assigned model instance identifier used for HTTP command relay.
     */
    std::string model_id;
};
} // namespace xmax::detail
