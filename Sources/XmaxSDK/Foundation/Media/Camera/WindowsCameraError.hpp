//
//  WindowsCameraError.hpp
//  XmaxSDK
//

#pragma once
#include <windows.h>
#include <mferror.h>
#include <xmax/xmax.h>

namespace xmax::detail {

// Only call for failed operations on a capture device. Codec and buffer errors
// can also report "busy" without another application owning the camera.
inline xmax_result camera_device_error(HRESULT result, bool another_stream = false) noexcept {
    if (result == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED ||
        result == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ||
        result == HRESULT_FROM_WIN32(ERROR_BUSY) ||
        result == HRESULT_FROM_WIN32(ERROR_DEVICE_IN_USE))
        return XMAX_CAMERA_IN_USE;
    if (result == E_ACCESSDENIED || result == HRESULT_FROM_WIN32(ERROR_ACCESS_DISABLED_BY_POLICY))
        return XMAX_CAMERA_PERMISSION_DENIED;
    if (result == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED ||
        result == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
        result == HRESULT_FROM_WIN32(ERROR_NO_SUCH_DEVICE))
        return XMAX_CAMERA_DISCONNECTED;
    // A failed stream start is ambiguous unless a different process is streaming from this camera.
    if (result == MF_E_HW_MFT_FAILED_START_STREAMING && another_stream)
        return XMAX_CAMERA_IN_USE;
    return XMAX_CAMERA_CAPTURE_FAILED;
}

} // namespace xmax::detail
