#include "Foundation/Media/Audio/AudioRenderer.hpp"

#ifdef _WIN32
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

namespace xmax::detail {
namespace {
using Microsoft::WRL::ComPtr;

void check(HRESULT status) {
    if (FAILED(status))
        throw Error(XMAX_MEDIA_ERROR, "Cannot access audio output (HRESULT " +
                    std::to_string(static_cast<uint32_t>(status)) + ")");
}

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Apartment() { if (status != RPC_E_CHANGED_MODE) check(status); }
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

std::string endpoint_id(IMMDevice* endpoint) {
    LPWSTR id = nullptr;
    check(endpoint->GetId(&id));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(id, CoTaskMemFree);
    int count = WideCharToMultiByte(CP_UTF8, 0, id, -1, nullptr, 0, nullptr, nullptr);
    require(count > 1, XMAX_MEDIA_ERROR, "Empty render endpoint identifier");
    std::string text(size_t(count), '\0');
    WideCharToMultiByte(CP_UTF8, 0, id, -1, text.data(), count, nullptr, nullptr);
    text.pop_back();
    return text;
}

class WasapiRenderer final : public AudioRenderer {
    Apartment com_;
    ComPtr<IMMDeviceEnumerator> devices_;
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> renderer_;
    ComPtr<IAudioClock> clock_;
    std::string id_;
    UINT32 buffer_ = 0;
    int rate_ = 0, channels_ = 0;
    UINT64 frequency_ = 0;
    int64_t written_ = 0;
    AudioPresentationClock presentation_;
    bool started_ = false;

  public:
    explicit WasapiRenderer(const std::string& id) {
        check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&devices_)));
        ComPtr<IMMDevice> endpoint;
        if (id.empty()) {
            check(devices_->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint));
        } else {
            int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, nullptr, 0);
            require(length > 1, XMAX_INVALID_ARGUMENT, "Invalid render device id");
            std::wstring text(size_t(length), L'\0');
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, text.data(), length);
            check(devices_->GetDevice(text.c_str(), &endpoint));
            ComPtr<IMMEndpoint> type;
            check(endpoint.As(&type));
            EDataFlow flow{};
            check(type->GetDataFlow(&flow));
            require(flow == eRender, XMAX_INVALID_ARGUMENT, "Expected a playback device, not a microphone");
        }
        id_ = endpoint_id(endpoint.Get());
        check(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, &client_));
        WAVEFORMATEX* mix = nullptr;
        check(client_->GetMixFormat(&mix));
        std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(mix, CoTaskMemFree);
        rate_ = int(mix->nSamplesPerSec);
        channels_ = std::min(2, int(mix->nChannels));
        require(rate_ >= 8000 && rate_ <= 192000 && channels_ > 0, XMAX_MEDIA_ERROR, "Unsupported render format");
        WAVEFORMATEX pcm{};
        pcm.wFormatTag = WAVE_FORMAT_PCM;
        pcm.nSamplesPerSec = DWORD(rate_);
        pcm.nChannels = WORD(channels_);
        pcm.wBitsPerSample = 16;
        pcm.nBlockAlign = WORD(2 * channels_);
        pcm.nAvgBytesPerSec = pcm.nSamplesPerSec * pcm.nBlockAlign;
        check(client_->Initialize(AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                400000, 0, &pcm, nullptr));
        check(client_->GetBufferSize(&buffer_));
        check(client_->GetService(IID_PPV_ARGS(&renderer_)));
        if (SUCCEEDED(client_->GetService(IID_PPV_ARGS(&clock_))) && clock_)
            if (FAILED(clock_->GetFrequency(&frequency_))) frequency_ = 0;
    }

    ~WasapiRenderer() override {
        if (started_) { client_->Stop(); client_->Reset(); }
    }

    std::string id() const override { return id_; }

    bool still_default() const override {
        ComPtr<IMMDevice> current;
        return SUCCEEDED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, &current)) &&
               id_ == endpoint_id(current.Get());
    }

    bool write(const Fill& fill) override {
        UINT32 padding = 0;
        check(client_->GetCurrentPadding(&padding));
        if (padding >= buffer_) return true;
        const auto count = buffer_ - padding;
        if (count < UINT32(rate_ / 250)) return true;
        const int64_t now = playback_now_us();
        int64_t delay = int64_t(padding) * 1000000 / rate_;
        bool measured = false;
        UINT64 position = 0, qpc = 0;
        // Device position and QPC describe the same instant. On underrun the
        // device can advance past written frames, so fall back to padding.
        if (written_ && frequency_ && clock_->GetPosition(&position, &qpc) == S_OK) {
            const auto elapsed = int64_t(std::llround(double(position) * 1000000. / frequency_));
            const auto age = now - int64_t(qpc / 10);
            auto projected = written_ * 1000000 / rate_ - elapsed;
            if (age >= 0 && age < 50000) projected -= age;
            if (projected >= 0 && std::abs(projected - delay) < 25000) {
                delay = projected;
                measured = true;
            } else if (!padding) {
                written_ = int64_t(double(position) * rate_ / frequency_);
            }
        }
        BYTE* bytes = nullptr;
        check(renderer_->GetBuffer(count, &bytes));
        const auto first = presentation_.schedule(now, delay, count, rate_);
        if (!fill(reinterpret_cast<int16_t*>(bytes), int(count), rate_, channels_, first, measured)) {
            renderer_->ReleaseBuffer(0, 0);
            return false;
        }
        check(renderer_->ReleaseBuffer(count, 0));
        if (!started_) { check(client_->Start()); started_ = true; }
        written_ += count;
        return true;
    }
};
} // namespace

std::unique_ptr<AudioRenderer> AudioRenderer::open(const std::string& id) {
    return std::make_unique<WasapiRenderer>(id);
}
} // namespace xmax::detail
#else
namespace xmax::detail {
std::unique_ptr<AudioRenderer> AudioRenderer::open(const std::string&) {
    throw Error(XMAX_UNSUPPORTED, "No playback device backend on this platform");
}
} // namespace xmax::detail
#endif
