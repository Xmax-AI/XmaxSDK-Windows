//
//  windows_platform_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>
#include <xmax/xmax.h>
#include "Foundation/Media/Camera/WindowsCameraError.hpp"
#include "Foundation/Media/Camera/WindowsCameraActivity.hpp"
#include "Media/Audio/MicrophoneCaptureController.hpp"
#include "Media/Audio/WindowsMicrophoneEffects.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include <atomic>
#include <cmath>
#include <thread>
#define CHECK(value)                                                                                         \
    do {                                                                                                     \
        if (!(value))                                                                                        \
            throw std::runtime_error(#value);                                                                \
    } while (0)

static void verify_camera_errors() {
    using xmax::detail::camera_device_error;
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_BUSY)) == XMAX_CAMERA_IN_USE);
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)) == XMAX_CAMERA_IN_USE);
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_DEVICE_IN_USE)) == XMAX_CAMERA_IN_USE);
    CHECK(camera_device_error(MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED) == XMAX_CAMERA_IN_USE);
    CHECK(camera_device_error(E_ACCESSDENIED) == XMAX_CAMERA_PERMISSION_DENIED);
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_ACCESS_DISABLED_BY_POLICY)) == XMAX_CAMERA_PERMISSION_DENIED);
    CHECK(camera_device_error(MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED) == XMAX_CAMERA_DISCONNECTED);
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED)) == XMAX_CAMERA_DISCONNECTED);
    CHECK(camera_device_error(HRESULT_FROM_WIN32(ERROR_NO_SUCH_DEVICE)) == XMAX_CAMERA_DISCONNECTED);
    CHECK(camera_device_error(MF_E_HW_MFT_FAILED_START_STREAMING) == XMAX_CAMERA_CAPTURE_FAILED);
    CHECK(camera_device_error(E_FAIL) == XMAX_CAMERA_CAPTURE_FAILED);
    using xmax::detail::other_camera_stream;
    const ULONG another = GetCurrentProcessId() == 100 ? 200 : 100;
    CHECK(!other_camera_stream(0, TRUE));
    CHECK(!other_camera_stream(GetCurrentProcessId(), TRUE));
    CHECK(!other_camera_stream(another, FALSE));
    CHECK(other_camera_stream(another, TRUE));
    CHECK(camera_device_error(MF_E_HW_MFT_FAILED_START_STREAMING, true) == XMAX_CAMERA_IN_USE);
    CHECK(camera_device_error(E_FAIL, true) == XMAX_CAMERA_CAPTURE_FAILED);
    CHECK(camera_device_error(E_ACCESSDENIED, true) == XMAX_CAMERA_PERMISSION_DENIED);
    CHECK(camera_device_error(MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED, true) == XMAX_CAMERA_DISCONNECTED);
}

// Exercise stream negotiation without a sound device or a Windows 11 runtime.
static void verify_microphone_effects() {
    using namespace xmax::detail;
    using namespace xmax::detail::microphone;
    struct Control {
        int calls = 0;
        HRESULT SetEchoCancellationRenderEndpoint(const wchar_t* id) {
            ++calls;
            return id && std::wstring(id) == L"unavailable" ? E_FAIL : S_OK;
        }
    } control;
    std::wstring bound;
    CHECK(select_reference(control, L"speakers", bound) && bound == L"speakers");
    CHECK(select_reference(control, L"speakers", bound) && control.calls == 1);
    CHECK(select_reference(control, L"headset", bound) && control.calls == 2);
    CHECK(!select_reference(control, L"unavailable", bound) && bound.empty() && control.calls == 4);
    int attempts = 0;
    CHECK(open_with_fallback([&](bool communications) {
        ++attempts;
        return communications;
    }));
    CHECK(attempts == 1);
    attempts = 0;
    CHECK(!open_with_fallback([&](bool communications) {
        ++attempts;
        if (communications)
            throw Error(XMAX_MEDIA_ERROR, "Unsupported communications mode");
        return communications;
    }));
    CHECK(attempts == 2);
    attempts = 0;
    try {
        open_with_fallback([&](bool) {
            ++attempts;
            throw Error(XMAX_MICROPHONE_PERMISSION_DENIED, "Denied");
        });
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == XMAX_MICROPHONE_PERMISSION_DENIED && attempts == 1);
    }

#if defined(__IAudioEffectsManager_INTERFACE_DEFINED__)
    struct Effects {
        AUDIO_EFFECT echo{};
        bool unavailable = false, reject = false;
        int writes = 0;

        HRESULT GetAudioEffects(AUDIO_EFFECT** list, UINT32* count) {
            if (unavailable)
                return E_NOINTERFACE;
            *list = static_cast<AUDIO_EFFECT*>(CoTaskMemAlloc(2 * sizeof(AUDIO_EFFECT)));
            if (!*list)
                return E_OUTOFMEMORY;
            *count = 2;
            (*list)[0] = {};
            (*list)[0].canSetState = TRUE;
            (*list)[1] = echo;
            return S_OK;
        }

        HRESULT SetAudioEffectState(GUID id, AUDIO_EFFECT_STATE state) {
            ++writes;
            if (reject || !IsEqualGUID(id, AUDIO_EFFECT_TYPE_ACOUSTIC_ECHO_CANCELLATION))
                return E_ACCESSDENIED;
            echo.state = state;
            return S_OK;
        }
    } effects;
    CHECK(configure_echo(effects, true) == EchoState::NotReported);
    effects.echo.id = AUDIO_EFFECT_TYPE_ACOUSTIC_ECHO_CANCELLATION;
    effects.echo.state = AUDIO_EFFECT_STATE_OFF;
    CHECK(configure_echo(effects, true) == EchoState::Off);
    effects.echo.canSetState = TRUE;
    CHECK(configure_echo(effects, false) == EchoState::Off && effects.writes == 0);
    effects.reject = true;
    CHECK(configure_echo(effects, true) == EchoState::Off && effects.writes == 1);
    effects.reject = false;
    CHECK(configure_echo(effects, true) == EchoState::On && effects.writes == 2);
    CHECK(configure_echo(effects, true) == EchoState::On && effects.writes == 2);
    effects.unavailable = true;
    CHECK(configure_echo(effects, true) == EchoState::Unknown && effects.writes == 2);
#endif
}

static int verify_microphone_capture() {
    using namespace xmax::detail;
    using namespace std::chrono_literals;

    XmaxLogger::configure(XMAX_LOG_BUSINESS, XMAX_LOG_ENGLISH);
    std::atomic<int> packets{0}, levels{0}, resets{0};
    std::atomic<bool> valid{true};
    int64_t previous = -1;
    {
        MicrophoneCaptureController microphone;
        microphone.prepare(
            [&](const ExternalAudioPacket& packet) {
                const auto now = std::chrono::duration_cast<std::chrono::microseconds>(
                    Clock::now().time_since_epoch()).count();
                if (packet.samples.size() != 480 || packet.timestamp_us <= previous ||
                    std::abs(now - packet.timestamp_us) > 2000000)
                    valid = false;
                previous = packet.timestamp_us;
                ++packets;
            },
            [&](int level) {
                if (level == -1) {
                    ++resets;
                } else {
                    if (level < 0 || level > 255)
                        valid = false;
                    ++levels;
                }
            });
        CHECK(microphone.running() && packets == 0 && levels == 0);
        microphone.activate();
        const auto deadline = Clock::now() + 3s;
        while ((packets < 20 || levels < 2) && resets == 0 && Clock::now() < deadline)
            std::this_thread::sleep_for(10ms);
    }
    xmax_log_record record{};
    while (XmaxLogger::poll(record)) {
        if (std::string(record.message).find(" AEC=") != std::string::npos)
            std::cout << record.message << '\n';
    }
    CHECK(valid && resets == 1 && packets >= 20 && levels >= 2);
    const int stopped = packets;
    std::this_thread::sleep_for(30ms);
    CHECK(stopped == packets);
    std::cout << "Windows microphone capture passed: " << packets << " PCM packets and " << levels << " levels\n";
    return 0;
}

int main(int argc, char** argv) {
    xmax_client client = nullptr;
    xmax_realtime realtime = nullptr;
    xmax_camera_list cameras = nullptr;
    xmax_frame frame = nullptr;
    HWND window = nullptr;
    try {
        verify_camera_errors();
        if (argc == 2 && std::string(argv[1]) == "--camera-errors") {
            std::cout << "Windows camera HRESULT mapping passed\n";
            return 0;
        }
        verify_microphone_effects();
        if (argc == 2 && std::string(argv[1]) == "--microphone")
            return verify_microphone_capture();
        xmax_client_config config{sizeof(config), XMAX_ABI_VERSION, "", nullptr, 15000};
        CHECK(xmax_client_create(&config, &client) == XMAX_OK);
        xmax_capabilities caps{};
        caps.struct_size = sizeof(caps);
        CHECK(xmax_client_get_capabilities(client, &caps) == XMAX_OK);
        CHECK(caps.abi_version == XMAX_ABI_VERSION && (caps.flags & XMAX_CAP_MICROPHONE_AEC));
        CHECK(xmax_client_list_cameras(client, &cameras) == XMAX_OK);
        CHECK(xmax_realtime_create(client, &realtime) == XMAX_OK);
        xmax_client_destroy(client);
        client = nullptr;
        for (size_t i = 0; i < xmax_camera_list_count(cameras); ++i) {
            xmax_camera_info info{};
            info.struct_size = sizeof(info);
            CHECK(xmax_camera_list_get(cameras, i, &info) == XMAX_OK);
            CHECK(info.id && info.name && *info.id);
        }
        xmax_camera_list_release(cameras);
        cameras = nullptr;
        xmax_video_format format{1920, 1024, 30};
        CHECK(xmax_realtime_prepare_external(realtime, &format) == XMAX_OK);
        std::vector<uint8_t> pixels(size_t(format.width) * format.height * 4, 255);
        for (uint32_t y = 0; y < format.height; ++y)
            for (uint32_t x = 0; x < format.width; ++x) {
                auto* pixel = pixels.data() + (size_t(y) * format.width + x) * 4;
                pixel[0] = x < format.width / 2 ? 0 : 255;
                pixel[1] = 0;
                pixel[2] = x < format.width / 2 ? 255 : 0;
            }
        xmax_video_frame input{};
        input.struct_size = sizeof(input);
        input.pixel_format = XMAX_BGRA;
        input.width = format.width;
        input.height = format.height;
        input.timestamp_us = 1;
        input.planes[0] = pixels.data();
        input.strides[0] = size_t(format.width) * 4;
        input.plane_sizes[0] = pixels.size();
        CHECK(xmax_realtime_push_video_frame(realtime, &input) == XMAX_OK);
        CHECK(xmax_realtime_acquire_local_frame(realtime, &frame) == XMAX_OK);
        WNDCLASSW type{};
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"XmaxSDK.NativeTest";
        CHECK(RegisterClassW(&type) != 0);
        window = CreateWindowExW(0, type.lpszClassName, L"SDK native rendering test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0,
                                 0, 320, 240, nullptr, nullptr, type.hInstance, nullptr);
        CHECK(window);
        CHECK(xmax_frame_render_window(frame, window, XMAX_CONTENT_FIT) == XMAX_OK);
        CHECK(xmax_frame_render_window(frame, window, XMAX_CONTENT_FILL) == XMAX_OK);
        for (int32_t mirrored : {0, 1}) {
            const xmax_video_mirror_config mirror{sizeof(mirror), mirrored, 0, 0};
            CHECK(xmax_realtime_set_video_mirror(realtime, &mirror) == XMAX_OK);
            input.timestamp_us++;
            CHECK(xmax_realtime_push_video_frame(realtime, &input) == XMAX_OK);
            xmax_frame_release(frame);
            frame = nullptr;
            CHECK(xmax_realtime_acquire_local_frame(realtime, &frame) == XMAX_OK);
            int32_t snapshot = -1;
            CHECK(xmax_frame_get_mirrored(frame, &snapshot) == XMAX_OK && snapshot == mirrored);
            for (int32_t mode : {XMAX_CONTENT_FIT, XMAX_CONTENT_FILL}) {
                CHECK(xmax_frame_render_window(frame, window, mode) == XMAX_OK);
                GdiFlush();
                RECT bounds{};
                CHECK(GetClientRect(window, &bounds));
                const auto dc = GetDC(window);
                const auto left = GetPixel(dc, bounds.right / 4, bounds.bottom / 2);
                const auto right = GetPixel(dc, bounds.right * 3 / 4, bounds.bottom / 2);
                ReleaseDC(window, dc);
                CHECK(left != CLR_INVALID && right != CLR_INVALID);
                CHECK(GetRValue(mirrored ? right : left) > 200);
                CHECK(GetBValue(mirrored ? left : right) > 200);
            }
        }
        auto wrong_thread = std::async(std::launch::async, [&] {
            const auto result = xmax_frame_render_window(frame, window, XMAX_CONTENT_FIT);
            CHECK(std::string(xmax_last_error()).size() > 0);
            return result;
        });
        CHECK(wrong_thread.get() == XMAX_INVALID_STATE);
        CHECK(std::string(xmax_last_error()).empty()); // Last-error storage is thread local.
        CHECK(xmax_frame_render_window(frame, window, 99) == XMAX_INVALID_ARGUMENT);
        DestroyWindow(window);
        CHECK(xmax_frame_render_window(frame, window, XMAX_CONTENT_FIT) == XMAX_INVALID_ARGUMENT);
        window = nullptr;
        xmax_frame_release(frame);
        frame = nullptr;
        xmax_realtime_destroy(realtime);
        realtime = nullptr;
        std::cout << "Windows camera enumeration, HWND rendering and thread affinity passed\n";
        return 0;
    } catch (const std::exception& error) {
        if (window)
            DestroyWindow(window);
        xmax_frame_release(frame);
        xmax_camera_list_release(cameras);
        xmax_realtime_destroy(realtime);
        xmax_client_destroy(client);
        std::cerr << error.what() << "; SDK: " << xmax_last_error() << '\n';
        return 1;
    }
}
