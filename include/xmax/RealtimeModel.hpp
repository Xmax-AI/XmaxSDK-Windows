//
//  RealtimeModel.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "xmax.h"
#include <iterator>

namespace xmax {

/**
 * The realtime generation models supported by XmaxSDK.
 */
enum class RealtimeModel {

    /** Deprecated. Use x2_2 for new integrations. */
    x2_1 [[deprecated("X2.1 will be phased out. Use RealtimeModel::x2_2 instead.")]] = 0,

    /** Deprecated. Use x2_2_flash for new integrations. */
    x2_1_flash [[deprecated("X2.1 Flash will be phased out. Use RealtimeModel::x2_2_flash instead.")]] = 1,

    /** The X2.2 realtime generation model. */
    x2_2 = 2,

    /** The X2.2 Flash realtime generation model. */
    x2_2_flash = 3
};

namespace detail {
// Indexed by the stable RealtimeModel values, including both deprecated entries.
struct ModelDescription {
    const char* identifier;
    const char* display_name;
    bool flash;
};

inline constexpr ModelDescription realtime_models[]{
    {"x2.1", "X2.1", false},
    {"x2.1-flash", "X2.1-Flash", true},
    {"x2.2", "X2.2", false},
    {"x2.2-flash", "X2.2-Flash", true}
};

inline constexpr ModelDescription describe_model(RealtimeModel model) noexcept {
    const auto index = static_cast<unsigned>(model);
    return index < std::size(realtime_models) ? realtime_models[index] : ModelDescription{"", "", false};
}
} // namespace detail

/**
 * Returns the server model identifier as a string with static lifetime.
 *
 * @param[in] model The supported SDK model.
 *
 * @return Unknown enum values return an empty string and must be rejected by creation APIs.
 */
inline constexpr const char* model_identifier(
    RealtimeModel model
) noexcept {
    return detail::describe_model(model).identifier;
}

/**
 * Returns supported video formats and defaults without creating a client or network session.
 *
 * @param[in] model The supported realtime model.
 *
 * @return The capability snapshot; unknown values return an empty identifier and zero formats.
 */
inline constexpr xmax_model_info model_capabilities(
    RealtimeModel model
) noexcept {
    xmax_model_info info{};
    info.struct_size = sizeof(info);
    const auto description = detail::describe_model(model);
    info.identifier = description.identifier;
    info.display_name = description.display_name;
    if (!info.identifier[0])
        return info;
    if (!description.flash) {
        info.supported_formats[0] = {1920, 1080, 30};
        info.supported_formats[1] = {1080, 1920, 30};
        info.supported_formats[2] = {1408, 1408, 30};
        info.supported_formats[3] = {1152, 1536, 30};
        info.supported_formats[4] = {1536, 1152, 30};
        info.default_camera_format = info.supported_formats[0];
        info.maximum_input_pixels = 2100000;
    } else {
        info.supported_formats[0] = {704, 1280, 30};
        info.supported_formats[1] = {1280, 704, 30};
        info.supported_formats[2] = {960, 960, 30};
        info.supported_formats[3] = {1024, 768, 30};
        info.supported_formats[4] = {768, 1024, 30};
        info.default_camera_format = info.supported_formats[1];
        info.maximum_input_pixels = 960 * 960;
    }
    info.format_count = 5;
    info.minimum_input_pixels = 200000;
    info.input_size_alignment = 32;
    info.default_frame_rate = 30;
    return info;
}
} // namespace xmax
