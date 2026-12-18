//
//  WindowsMicrophoneEffects.hpp
//  XmaxSDK
//

#pragma once
#include "Foundation/Errors/Error.hpp"
#include "Foundation/Media/Audio/WindowsRecordingEndpoint.hpp"
#include <ks.h>
#include <ksmedia.h>
#include <memory>
#include <mmdeviceapi.h>

namespace xmax::detail::microphone {

// Each attempt creates its own event and COM client. WASAPI doesn't allow reinitializing a client
// after a failed Initialize, and some drivers reject communications mode only at Start.
template <class Open> auto open_with_fallback(Open open) {
    try {
        return open(true);
    } catch (const Error& error) {
        if (error.code != XMAX_MEDIA_ERROR)
            throw;
    }
    return open(false);
}

inline void request_communications(IAudioClient& client) {
    Microsoft::WRL::ComPtr<IAudioClient2> audio;
    check_microphone(client.QueryInterface(IID_PPV_ARGS(&audio)), "Query communications audio client");
    AudioClientProperties properties{};
    properties.cbSize = sizeof(properties);
    properties.eCategory = AudioCategory_Communications;
    check_microphone(audio->SetClientProperties(&properties), "Request microphone communications processing");
}

// Bind only when the default speaker changes. Reapplying the same endpoint
// during a call can discard a driver's learned echo path.
template <typename Control>
bool select_reference(Control& control, const wchar_t* requested, std::wstring& bound) {
    if (!requested || !*requested || bound == requested) return !bound.empty();
    if (SUCCEEDED(control.SetEchoCancellationRenderEndpoint(requested))) {
        bound = requested;
        return true;
    }
    if (!bound.empty()) {
        control.SetEchoCancellationRenderEndpoint(nullptr);
        bound.clear();
    }
    return false;
}

class SpeakerReference {
  public:
    void attach(IAudioClient& client) {
#if defined(__IAcousticEchoCancellationControl_INTERFACE_DEFINED__)
        if (FAILED(client.GetService(IID_PPV_ARGS(&control_))) || !control_) return;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&devices_)))) return;
        refresh();
#else
        (void)client;
#endif
    }

    void refresh() {
#if defined(__IAcousticEchoCancellationControl_INTERFACE_DEFINED__)
        if (!control_ || !devices_) return;
        Microsoft::WRL::ComPtr<IMMDevice> endpoint;
        if (FAILED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint)) || !endpoint) return;
        LPWSTR id = nullptr;
        if (FAILED(endpoint->GetId(&id))) return;
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(id, CoTaskMemFree);
        select_reference(*control_.Get(), id, bound_);
#endif
    }

    bool bound() const { return !bound_.empty(); }

  private:
    std::wstring bound_;
#if defined(__IAcousticEchoCancellationControl_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<IAcousticEchoCancellationControl> control_;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices_;
#endif
};

enum class EchoState { Unknown, NotReported, Off, On };

#if defined(__IAudioEffectsManager_INTERFACE_DEFINED__)
// A communications stream can have no AEC, a read-only effect, or a switchable effect.
// Only the reported state of the capture stream counts as confirmation.
template <class Effects> EchoState configure_echo(Effects& manager, bool enable) noexcept {
    for (;;) {
        AUDIO_EFFECT* effects = nullptr;
        UINT32 count = 0;
        const auto hr = manager.GetAudioEffects(&effects, &count);
        const std::unique_ptr<AUDIO_EFFECT, decltype(&CoTaskMemFree)> owner(effects, CoTaskMemFree);
        if (FAILED(hr) || (count && !effects))
            return EchoState::Unknown;
        const AUDIO_EFFECT* echo = nullptr;
        for (UINT32 i = 0; i < count; ++i) {
            if (IsEqualGUID(effects[i].id, AUDIO_EFFECT_TYPE_ACOUSTIC_ECHO_CANCELLATION)) {
                echo = &effects[i];
                break;
            }
        }
        if (!echo)
            return EchoState::NotReported;
        if (echo->state == AUDIO_EFFECT_STATE_ON)
            return EchoState::On;
        if (!enable || !echo->canSetState)
            return EchoState::Off;
        // State and writability can change between calls. Read back even on failure, never retry.
        manager.SetAudioEffectState(echo->id, AUDIO_EFFECT_STATE_ON);
        enable = false;
    }
}
#endif

inline EchoState configure_stream(IAudioClient& client, bool communications) noexcept {
#if defined(__IAudioEffectsManager_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<IAudioEffectsManager> effects;
    if (SUCCEEDED(client.GetService(IID_PPV_ARGS(&effects))) && effects)
        return configure_echo(*effects.Get(), communications);
#else
    (void)client;
    (void)communications;
#endif
    return EchoState::Unknown;
}

} // namespace xmax::detail::microphone
