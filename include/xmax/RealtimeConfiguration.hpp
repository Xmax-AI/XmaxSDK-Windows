//
//  RealtimeConfiguration.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "RealtimeModel.hpp"
#include "RtcProvider.hpp"
#include <optional>

namespace xmax {

/**
 * The model and initial quality-adaptation policy for an individual realtime controller.
 */
struct RealtimeConfiguration {

    /**
     * Uses the default Windows model with adaptive quality enabled.
     */
    RealtimeConfiguration() = default;

    /**
     * Uses the model's default transport without overriding the session request.
     */
    RealtimeConfiguration(
        RealtimeModel selected,
        bool adaptive = true
    )
        : model(selected), is_adaptive_quality_enabled(adaptive) {
    }

    /**
     * Binds the controller to the selected transport for all connections.
     */
    RealtimeConfiguration(
        RealtimeModel selected,
        RtcProvider transport,
        bool adaptive = true
    )
        : model(selected), is_adaptive_quality_enabled(adaptive), provider(transport) {
    }

    /**
     * The model used by this realtime controller.
     */
    RealtimeModel model{}; // Preserve the X2.1 default for existing integrations.

    /**
     * Whether connections adapt uplink and downlink quality automatically. Disabled connections start at
     * L1 without reading or writing quality history; manual level changes remain available.
     */
    bool is_adaptive_quality_enabled = true;

    /**
     * Leaving the provider unset lets the SDK use the model default.
     */
    std::optional<RtcProvider> provider;
};
} // namespace xmax
