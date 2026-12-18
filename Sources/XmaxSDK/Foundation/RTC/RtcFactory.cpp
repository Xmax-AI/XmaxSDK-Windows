//
//  RtcFactory.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/RtcFactory.hpp"
#if defined(_MSC_VER) && (defined(XMAX_WITH_TRTC) || defined(XMAX_WITH_VERTC))
#include <windows.h>
#include <filesystem>
#endif

namespace xmax::detail {

/**
 * Creates an Agora transport with an exclusive engine lease.
 */
std::shared_ptr<RtcManaging> make_agora_rtc();

/**
 * Creates a Tencent TRTC transport.
 */
std::shared_ptr<RtcManaging> make_trtc_rtc();

/**
 * Creates a Volcengine transport.
 */
std::shared_ptr<RtcManaging> make_ve_rtc();

namespace {

/**
 * Factory function for a compiled transport.
 */
using Creator = std::shared_ptr<RtcManaging> (*)();

#if defined(_MSC_VER) && (defined(XMAX_WITH_TRTC) || defined(XMAX_WITH_VERTC))
/**
 * Resolves delayed imports beside the SDK even when the host loads it by absolute path.
 */
std::filesystem::path runtime_path(
    RtcProvider provider
) {
    static const int anchor = 0;
    HMODULE module{};
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&anchor), &module
        ))
        return {};
    std::wstring path(
        32768,
        L'\0'
    );
    const auto length = GetModuleFileNameW(module, path.data(), DWORD(path.size()));
    if (!length || length >= path.size())
        return {};
    path.resize(length);
    return std::filesystem::path(path).parent_path() /
           (provider == RtcProvider::trtc ? L"liteav.dll" : L"VolcEngineRTC.dll");
}

/**
 * Keeps the chosen DLL loaded for the lifetime of its delayed imports.
 */
template <RtcProvider Provider>
void load_runtime() {
    static const auto library = [] {
        auto handle = LoadLibraryExW(
            runtime_path(Provider).c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
        );
        require(
            handle != nullptr, XMAX_UNSUPPORTED,
            std::string("Cannot load RTC runtime: ") + provider_identifier(Provider)
        );
        return handle;
    }();
    (void)library;
}
#endif

/**
 * Resolves a build capability without starting a native engine.
 */
Creator creator(
    RtcProvider provider
) noexcept {
    switch (provider) {
#ifdef XMAX_WITH_AGORA
    case RtcProvider::agora:
        return make_agora_rtc;
#endif
#ifdef XMAX_WITH_TRTC
    case RtcProvider::trtc:
        return make_trtc_rtc;
#endif
#ifdef XMAX_WITH_VERTC
    case RtcProvider::vertc:
        return make_ve_rtc;
#endif
    default:
        return nullptr;
    }
}
} // namespace

bool rtc_available(
    RtcProvider provider
) noexcept {
    if (!creator(provider))
        return false;
#if defined(_MSC_VER) && (defined(XMAX_WITH_TRTC) || defined(XMAX_WITH_VERTC))
    if (provider != RtcProvider::agora) {
        try {
            return std::filesystem::is_regular_file(runtime_path(provider));
        } catch (...) {
            return false;
        }
    }
#endif
    return true;
}

bool rtc_available() noexcept {
    return rtc_available(RtcProvider::agora) || rtc_available(RtcProvider::trtc) ||
           rtc_available(RtcProvider::vertc);
}

RtcFactory rtc_factory(
    RtcProvider provider
) {
    return [provider] {
        auto create = creator(provider);
        require(create != nullptr, XMAX_UNSUPPORTED, "Requested RTC provider is not included in this SDK");
#if defined(_MSC_VER) && (defined(XMAX_WITH_TRTC) || defined(XMAX_WITH_VERTC))
        if (provider == RtcProvider::trtc)
            load_runtime<RtcProvider::trtc>();
        if (provider == RtcProvider::vertc)
            load_runtime<RtcProvider::vertc>();
#endif
        return create();
    };
}

std::shared_ptr<RtcManaging> make_rtc() {
    return rtc_factory(RtcProvider::agora)();
}
} // namespace xmax::detail
