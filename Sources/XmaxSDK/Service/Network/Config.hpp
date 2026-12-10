//
//  Config.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Service/Realtime/RealtimeModel.hpp"

namespace xmax::detail {

/**
 * The copied API credentials, model identifier, and HTTP timeout.
 */
struct Config {

    /**
     * The copied API credentials; never write them to unredacted logs.
     */
    std::string key;

    /**
     * The realtime model identifier; defaults to x2.1.
     */
    std::string model = "x2.1";

    /**
     * The HTTP request timeout, in milliseconds.
     */
    uint32_t timeout_ms = 15000;

    /**
     * The general and realtime API environment, defaulting to China.
     */
    xmax_environment environment = XMAX_ENVIRONMENT_CHINA;

    /** Exact server ID when it differs from the locally supported model. */
    std::string requested_model_id{};

    /** Keep the server ID separate from the model used for local media sizing. */
    void select_model(const std::string& id) {
        for (const auto& known : realtime_models) {
            if (id == known.identifier) {
                model = id;
                requested_model_id.clear();
                return;
            }
        }
        model = "x2.1";
        requested_model_id = id;
    }

    /**
     * Resolves the API root for the environment.
     *
     * @param[in] realtime True selects the realtime-session endpoint; false selects the general API.
     */
    std::string base_url(
        bool realtime = false
    ) const;
};
} // namespace xmax::detail
