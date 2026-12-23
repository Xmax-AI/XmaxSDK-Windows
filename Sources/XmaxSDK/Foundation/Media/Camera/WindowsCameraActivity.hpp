//
//  WindowsCameraActivity.hpp
//  XmaxSDK
//

#pragma once

#include <windows.h>
#include <mfidl.h>
#include <wrl.h>
#include <string>
#include <utility>

namespace xmax::detail {

// A positive result must describe an active stream owned by another process on
// this device. Camera enumeration, an idle handle and our own reader do not count.
inline bool other_camera_stream(ULONG pid, BOOL streaming) noexcept {
    return streaming && pid != 0 && pid != GetCurrentProcessId();
}

class CameraActivity final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFSensorActivitiesReportCallback, Microsoft::WRL::FtmBase> {
    const std::wstring device_;
    const HANDLE busy_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);

  public:
    explicit CameraActivity(std::wstring device) noexcept : device_(std::move(device)) {}
    ~CameraActivity() {
        if (busy_)
            CloseHandle(busy_);
    }

    STDMETHODIMP OnActivitiesReport(IMFSensorActivitiesReport* reports) noexcept override {
        Microsoft::WRL::ComPtr<IMFSensorActivityReport> report;
        if (!reports || FAILED(reports->GetActivityReportByDeviceName(device_.c_str(), &report)) || !report)
            return S_OK;

        ULONG count = 0;
        if (FAILED(report->GetProcessCount(&count)))
            return S_OK;
        for (ULONG i = 0; i < count; ++i) {
            Microsoft::WRL::ComPtr<IMFSensorProcessActivity> process;
            ULONG pid = 0;
            BOOL streaming = FALSE;
            if (SUCCEEDED(report->GetProcessActivity(i, &process)) && process &&
                SUCCEEDED(process->GetProcessId(&pid)) && SUCCEEDED(process->GetStreamingState(&streaming)) &&
                other_camera_stream(pid, streaming)) {
                SetEvent(busy_);
                break;
            }
        }
        return S_OK;
    }

    // Called only on the capture worker after a failed stream start. An empty
    // initial report can be followed by a populated one. Never reopen the device.
    static bool in_use(const std::wstring& device) noexcept {
        if (device.empty())
            return false;
        try {
            // Keep sensor monitoring optional on systems without this export.
            static const auto create = [] {
                const auto module = LoadLibraryExW(L"mfsensorgroup.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                return module ? reinterpret_cast<decltype(&MFCreateSensorActivityMonitor)>(
                                    GetProcAddress(module, "MFCreateSensorActivityMonitor"))
                              : nullptr;
            }();
            if (!create)
                return false;

            auto callback = Microsoft::WRL::Make<CameraActivity>(std::wstring(device));
            Microsoft::WRL::ComPtr<IMFSensorActivityMonitor> monitor;
            if (!callback || !callback->busy_ || FAILED(create(callback.Get(), &monitor)) || !monitor)
                return false;

            bool busy = false;
            if (SUCCEEDED(monitor->Start())) {
                busy = WaitForSingleObject(callback->busy_, 500) == WAIT_OBJECT_0;
                monitor->Stop();
            }
            Microsoft::WRL::ComPtr<IMFShutdown> shutdown;
            if (SUCCEEDED(monitor.As(&shutdown)))
                shutdown->Shutdown();
            return busy;
        } catch (...) {
            return false;
        }
    }
};

} // namespace xmax::detail
