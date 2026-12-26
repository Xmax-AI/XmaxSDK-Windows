//
//  MediaFoundationCamera.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/Camera/CameraPositions.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include "Foundation/Media/Camera/CameraCapture.hpp"
#include "Foundation/Media/Camera/CameraCaptureFormat.hpp"
#include "Foundation/Media/FrameConverter.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
// clang-format off
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include "Foundation/Media/Camera/WindowsCameraError.hpp"
#include "Foundation/Media/Camera/WindowsCameraActivity.hpp"
#include <mfreadwrite.h>
// clang-format on
#include <mutex>
#include <vector>

namespace xmax::detail {
namespace {

constexpr double camera_rate_tolerance = 0.1;

double media_type_rate(IMFMediaType* type, REFGUID attribute) {
    UINT32 numerator = 0, denominator = 0;
    if (FAILED(MFGetAttributeRatio(type, attribute, &numerator, &denominator)) || denominator == 0)
        return 0;
    return double(numerator) / denominator;
}

bool request_capture_rate(IMFMediaType* type, UINT32 fps) {
    const auto nominal = media_type_rate(type, MF_MT_FRAME_RATE);
    if (std::abs(nominal - fps) <= camera_rate_tolerance)
        return true;

    const auto minimum = media_type_rate(type, MF_MT_FRAME_RATE_RANGE_MIN);
    const auto maximum = media_type_rate(type, MF_MT_FRAME_RATE_RANGE_MAX);
    if (minimum <= 0 || maximum < minimum)
        return nominal > 0;
    const auto supported = std::clamp(double(fps), minimum, maximum);
    if (supported == fps)
        return SUCCEEDED(MFSetAttributeRatio(type, MF_MT_FRAME_RATE, fps, 1));

    UINT64 ratio = 0;
    const auto& boundary = fps < minimum ? MF_MT_FRAME_RATE_RANGE_MIN : MF_MT_FRAME_RATE_RANGE_MAX;
    return SUCCEEDED(type->GetUINT64(boundary, &ratio)) && SUCCEEDED(type->SetUINT64(MF_MT_FRAME_RATE, ratio));
}

/**
 * Checks an HRESULT, preserving its code and diagnosing camera access denial.
 *
 * @param[in] result The HRESULT to check; failures preserve its value in a media error.
 * @param[in] operation The diagnostic name of the native camera operation.
 * @param[in] code The category for failures other than access denial.
 */
void checked(
    HRESULT result,
    const char* operation,
    xmax_result code = XMAX_CAMERA_CAPTURE_FAILED
) {
    if (SUCCEEDED(result))
        return;
    if (result == E_ACCESSDENIED)
        XmaxLogger::write(
            LogCategory::Permission,
            XMAX_LOG_ERROR,
            [](auto language) {
                return XmaxLogger::localized(
                    language,
                    "摄像头访问被系统拒绝 (Camera Access Denied)",
                    "Camera Access Denied"
                );
            }
        );
    throw Error(
        result == E_ACCESSDENIED ? XMAX_CAMERA_PERMISSION_DENIED : code,
        std::string(operation) + " failed (HRESULT " + std::to_string(uint32_t(result)) + ")"
    );
}

void check_device(HRESULT result, const char* operation, const std::wstring* device = nullptr) {
    if (SUCCEEDED(result))
        return;
    const bool in_use = result == MF_E_HW_MFT_FAILED_START_STREAMING && device && CameraActivity::in_use(*device);
    checked(result, operation, camera_device_error(result, in_use));
}

// Negotiation may try another pixel format or mode on ordinary incompatibility.
void check_device_conflict(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        const auto code = camera_device_error(result);
        if (code != XMAX_CAMERA_CAPTURE_FAILED)
            checked(result, operation, code);
    }
}

/**
 * Exclusively owns a COM interface reference; moving transfers it without incrementing the reference count.
 *
 * @tparam T The handle or interface type managed by this owner.
 */
template <class T>
class Com {

    /**
     * The owned COM reference; null means no resource is retained.
     */
    T* value_ = nullptr;

  public:

    /**
     * Creates an empty COM owner without retaining an interface.
     */
    Com() = default;

    /**
     * Releases the exclusively owned COM reference.
     */
    ~Com() {
        if (value_)
            value_->Release();
    }

    /**
     * Disables copying to prevent multiple exclusive owners from releasing the same resource.
     *
     * @param[in] other The copy source. This operation is deleted and cannot be called.
     */
    Com(
        const Com& other
    ) = delete;

    /**
     * Disables copy assignment to prevent duplicate ownership and release.
     *
     * @param[in] other The copy source. This operation is deleted and cannot be called.
     */
    Com& operator=(
        const Com& other
    ) = delete;

    /**
     * Transfers resource ownership and leaves the source empty.
     *
     * @param[in,out] other The reference owner to move from, left empty after transfer.
     */
    Com(
        Com&& other
    ) noexcept
        : value_(std::exchange(
            other.value_,
            nullptr
        )) {
    }

    /**
     * Releases the current COM reference and takes ownership from the source.
     *
     * @param[in,out] other The source owner, left empty after transfer; self-move assignment is supported.
     *
     * @return A reference to this COM owner.
     */
    Com& operator=(
        Com&& other
    ) noexcept {
        if (this != &other) {
            if (value_)
                value_->Release();
            value_ = std::exchange(
                other.value_,
                nullptr
            );
        }
        return *this;
    }

    /**
     * Returns a borrowed COM pointer without incrementing its reference count.
     *
     * @return The borrowed COM pointer, or nullptr if no interface is held.
     */
    T* get() const {
        return value_;
    }

    /**
     * Provides borrowed COM member access without transferring ownership.
     *
     * @return The borrowed COM pointer without a reference-count increment.
     */
    T* operator->() const {
        return value_;
    }

    /**
     * Provides an empty slot for receiving an owned COM reference.
     *
     * @return The output slot for an owned COM reference; this owner must be empty before use.
     */
    T** put() {
        return &value_;
    }
};

/**
 * Pairs COM and Media Foundation initialization and shutdown on the current thread.
 */
struct Platform {

    /**
     * Whether destruction must call CoUninitialize on the current thread.
     */
    bool uninitialize = false;

    /**
     * Whether Media Foundation startup succeeded and requires shutdown.
     */
    bool started = false;

    /**
     * Initializes COM and Media Foundation on this thread, rolling back completed steps on partial failure.
     */
    Platform() {
        const auto result = CoInitializeEx(
            nullptr,
            COINIT_MULTITHREADED
        );
        require(
            SUCCEEDED(result) || result == RPC_E_CHANGED_MODE,
            XMAX_MEDIA_ERROR,
            "Cannot initialize COM"
        );
        uninitialize = SUCCEEDED(result);

        const auto startup = MFStartup(
            MF_VERSION,
            MFSTARTUP_FULL
        );

        if (FAILED(startup)) {
            if (uninitialize)
                CoUninitialize();
            checked(
                startup,
                "MFStartup", XMAX_MEDIA_ERROR
            );
        }

        started = true;
    }

    /**
     * Shuts down Media Foundation and balances COM initialization on the initializing thread.
     */
    ~Platform() {
        if (started)
            MFShutdown();
        if (uninitialize)
            CoUninitialize();
    }
};

/**
 * Converts Windows UTF-16 text with an explicit length to UTF-8.
 *
 * @param[in] value The read-only Windows string containing length UTF-16 code units.
 * @param[in] length The UTF-16 code-unit count, excluding any terminator not explicitly included.
 */
std::string utf8(
    const wchar_t* value,
    UINT32 length
) {
    const int count = WideCharToMultiByte(
        CP_UTF8,
        0,
        value,
        int(length),
        nullptr,
        0,
        nullptr,
        nullptr
    );
    std::string text(
        size_t(count),
        '\0'
    );
    WideCharToMultiByte(
        CP_UTF8,
        0,
        value,
        int(length),
        text.data(),
        count,
        nullptr,
        nullptr
    );

    return text;
}

/**
 * Reads a Media Foundation string attribute and releases its native allocation.
 *
 * @param[in] value The Media Foundation attribute object, valid during the call.
 * @param[in] key The GUID of the string attribute to read.
 */
std::string attribute(
    IMFAttributes* value,
    REFGUID key,
    std::wstring* original = nullptr
) {
    wchar_t* text = nullptr;
    UINT32 count = 0;
    checked(
        value->GetAllocatedString(
            key,
            &text,
            &count
        ),
        "Read camera identity", XMAX_MEDIA_ERROR
    );

    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(
        text,
        CoTaskMemFree
    );

    if (original)
        original->assign(text, count);
    return utf8(text, count);
}

/**
 * Owns the Media Foundation camera activation array and releases its storage and interface references.
 */
struct Devices {

    /**
     * The system-allocated activation array; this object releases the array and its COM references.
     */
    IMFActivate** values = nullptr;

    /**
     * The number of system-allocated activation objects.
     */
    UINT32 count = 0;

    /**
     * Enumerates and takes ownership of camera activation objects and their array.
     */
    Devices() {
        Com<IMFAttributes> attributes;
        checked(
            MFCreateAttributes(
                attributes.put(),
                1
            ),
            "Camera enumeration attributes", XMAX_MEDIA_ERROR
        );
        checked(
            attributes
                ->SetGUID(
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID
            ),
            "Camera source type", XMAX_MEDIA_ERROR
        );
        checked(
            MFEnumDeviceSources(
                attributes.get(),
                &values,
                &count
            ),
            "Enumerate camera devices", XMAX_MEDIA_ERROR
        );
    }

    /**
     * Releases the camera activation references and system-allocated array.
     */
    ~Devices() {
        for (UINT32 i = 0; i < count; ++i)
            values[i]->Release();
        CoTaskMemFree(values);
    }
};

/**
 * Retains the asynchronous sample reader, negotiated pixel layout, and capture callbacks.
 */
struct CaptureState {

    /**
     * Shared by this camera's capture and derived preview frames until the reader is released.
     */
    const std::shared_ptr<FrameBufferPool> buffers = std::make_shared<FrameBufferPool>();

    /**
     * The mutex protecting the reader, media type, and stop state while serializing sample delivery.
     */
    std::mutex mutex;

    /**
     * The asynchronous reader owned by the current capture session.
     */
    Com<IMFSourceReader> reader;

    /**
     * The current capture session's frame and failure callbacks.
     */
    CaptureCallbacks callbacks;
    std::wstring symbolic_link;

    /**
     * Whether capture has stopped or failed, preventing further sample requests and delivery.
     */
    bool stopping = false;

    /**
     * Whether to discard the first sample from this reader. Some cameras start with a nearly black frame.
     */
    bool discard_first_sample = true;

    /**
     * The video width, in pixels.
     */
    UINT32 width = 0;

    /**
     * The video height, in pixels.
     */
    UINT32 height = 0;

    /**
     * The negotiated luma or BGRA row stride, in bytes.
     */
    LONG stride = 0;
    bool nv12 = false;
    UINT32 native_rotation = MFVideoRotationFormat_0;
    UINT32 rotation = MFVideoRotationFormat_0;

    /**
     * Reads and validates negotiated dimensions, pixel format, and byte stride.
     */
    void type() {
        Com<IMFMediaType> output;
        check_device(
            reader->GetCurrentMediaType(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                output.put()
            ),
            "Read camera output type"
        );
        checked(
            MFGetAttributeSize(
                output.get(),
                MF_MT_FRAME_SIZE,
                &width,
                &height
            ),
            "Read camera dimensions"
        );
        // Native capture can exceed the model-sized frames produced after crop and scaling.
        require(
            width >= 2 && height >= 2 && width <= 8192 && height <= 8192,
            XMAX_CAMERA_CAPTURE_FAILED,
            "Camera output dimensions exceed the capture limits"
        );

        GUID subtype{};
        checked(output->GetGUID(MF_MT_SUBTYPE, &subtype), "Read camera pixel format");
        nv12 = subtype == MFVideoFormat_NV12;
        require(
            subtype == MFVideoFormat_RGB32 || (nv12 && width % 2 == 0 && height % 2 == 0),
            XMAX_CAMERA_CAPTURE_FAILED,
            "Camera returned an unsupported pixel layout"
        );
        rotation = MFGetAttributeUINT32(output.get(), MF_MT_VIDEO_ROTATION, native_rotation);
        UINT32 raw = 0;

        if (SUCCEEDED(output->GetUINT32(MF_MT_DEFAULT_STRIDE, &raw)))
            stride = LONG(raw);
        else
            checked(
                MFGetStrideForBitmapInfoHeader(
                    subtype.Data1,
                    width,
                    &stride
                ),
                "Read camera stride"
            );
    }

    void copy_nv12(IMFMediaBuffer* buffer, Frame& frame) {
        const auto chroma_rows = height / 2;
        frame.format = XMAX_NV12;
        frame.strides[0] = frame.strides[1] = width;
        frame.prepare_plane(
            0,
            size_t(width) * height
        );
        frame.prepare_plane(
            1,
            size_t(width) * chroma_rows
        );

        Com<IMF2DBuffer2> surface;
        BYTE* pixels = nullptr;
        BYTE* base = nullptr;
        LONG pitch = stride;
        DWORD size = 0;
        const bool locked_2d = SUCCEEDED(buffer->QueryInterface(IID_IMF2DBuffer2, reinterpret_cast<void**>(surface.put()))) &&
            SUCCEEDED(surface->Lock2DSize(MF2DBuffer_LockFlags_Read, &pixels, &pitch, &base, &size));
        if (!locked_2d) {
            checked(buffer->Lock(&pixels, nullptr, &size), "Lock NV12 camera buffer");
            base = pixels;
            Com<IMF2DBuffer> legacy_surface;
            if (SUCCEEDED(buffer->QueryInterface(IID_IMF2DBuffer, reinterpret_cast<void**>(legacy_surface.put()))))
                pitch = LONG(width); // IMFMediaBuffer::Lock returns the contiguous representation of a 2D buffer.
        }

        const auto offset = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pixels) - reinterpret_cast<uintptr_t>(base));
        const auto total_rows = height + chroma_rows;
        const bool valid = pitch >= LONG(width) && offset <= size &&
            uint64_t(pitch) * (total_rows - 1) + width <= size - offset;
        if (valid) {
            for (UINT32 y = 0; y < height; ++y)
                std::memcpy(frame.planes[0].data() + size_t(y) * width, pixels + size_t(y) * pitch, width);
            const auto* chroma = pixels + size_t(height) * pitch;
            for (UINT32 y = 0; y < chroma_rows; ++y)
                std::memcpy(frame.planes[1].data() + size_t(y) * width, chroma + size_t(y) * pitch, width);
        }
        if (locked_2d)
            surface->Unlock2D();
        else
            buffer->Unlock();
        require(valid, XMAX_CAMERA_CAPTURE_FAILED, "NV12 camera buffer is shorter than its layout");
    }

    /**
     * Copies the negotiated pixels into an independently owned frame.
     *
     * @param[in] sample The borrowed native video sample, valid only during the callback or synchronous
     * copy.
     */
    Frame copy(
        IMFSample* sample
    ) {
        Com<IMFMediaBuffer> buffer;
        checked(
            sample->ConvertToContiguousBuffer(buffer.put()),
            "Read camera sample"
        );

        Frame frame;
        frame.buffers = buffers;
        frame.width = width;
        frame.height = height;
        frame.timestamp_us =
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
        if (nv12)
            copy_nv12(buffer.get(), frame);
        else
            copy_bgra(buffer.get(), frame);

        const auto sample_rotation = MFGetAttributeUINT32(sample, MF_MT_VIDEO_ROTATION, rotation);
        const auto angle = sample_rotation == MFVideoRotationFormat_90 ? 90u
                         : sample_rotation == MFVideoRotationFormat_180 ? 180u
                         : sample_rotation == MFVideoRotationFormat_270 ? 270u : 0u;
        // Undo the camera's counter-clockwise rotation before delivering upright pixels.
        return rotate_camera_frame(std::move(frame), angle);
    }

    /**
     * Locks the negotiated RGB32 surface and copies its logical rows before unlocking.
     *
     * @param[in] buffer The borrowed Media Foundation sample buffer.
     * @param[out] frame The camera frame receiving opaque BGRA pixels.
     */
    void copy_bgra(
        IMFMediaBuffer* buffer,
        Frame& frame
    ) {
        frame.strides[0] = size_t(width) * 4;
        frame.prepare_plane(
            0,
            frame.strides[0] * height
        );

        Com<IMF2DBuffer> plane;
        BYTE* pixels = nullptr;
        LONG pitch = stride;

        if (SUCCEEDED(buffer->QueryInterface(IID_IMF2DBuffer, reinterpret_cast<void**>(plane.put())))) {
            checked(
                plane->Lock2D(
                    &pixels,
                    &pitch
                ),
                "Lock camera image"
            );

            if (size_t(pitch < 0 ? -int64_t(pitch) : pitch) < frame.strides[0]) {
                plane->Unlock2D();
                throw Error(
                    XMAX_CAMERA_CAPTURE_FAILED,
                    "Camera row stride is shorter than its width"
                );
            }

            copy_camera_rgb32(
                pixels,
                pitch,
                frame.planes[0].data(),
                width,
                height
            );

            plane->Unlock2D();
        } else {
            DWORD size = 0;
            checked(
                buffer->Lock(
                    &pixels,
                    nullptr,
                    &size
                ),
                "Lock camera buffer"
            );

            const size_t row = size_t(pitch < 0 ? -int64_t(pitch) : pitch);

            if (row < frame.strides[0] || uint64_t(row) * (height - 1) + frame.strides[0] > size) {
                buffer->Unlock();
                throw Error(
                    XMAX_CAMERA_CAPTURE_FAILED,
                    "Camera buffer is shorter than its layout"
                );
            }

            if (pitch < 0)
                pixels += row * (height - 1);

            copy_camera_rgb32(
                pixels,
                pitch,
                frame.planes[0].data(),
                width,
                height
            );

            buffer->Unlock();
        }
    }

    void fail(const Error& error) noexcept {
        if (stopping)
            return;
        stopping = true;
        try {
            if (error.code == XMAX_CAMERA_IN_USE && callbacks.interrupted)
                callbacks.interrupted(error);
            else if (callbacks.failure)
                callbacks.failure(error);
        } catch (...) {
            // No application exception may leave a Media Foundation callback.
        }
    }
};

/**
 * Receives asynchronous Media Foundation reader callbacks through a weak capture-state reference.
 */
class ReaderCallback final : public IMFSourceReaderCallback {

    /**
     * The callback object's atomic COM reference count.
     */
    std::atomic<ULONG> references_{1};

    /**
     * The weak capture-state reference preventing a reader/callback ownership cycle.
     */
    std::weak_ptr<CaptureState> state_;

  public:

    /**
     * Retains a weak capture-state reference to avoid a reader/callback ownership cycle.
     */
    explicit ReaderCallback(
        std::shared_ptr<CaptureState> state
    )
        : state_(state) {
    }

    /**
     * Queries the supported IUnknown or sample-reader callback interface.
     *
     * @param[in] iid The requested COM interface identifier.
     * @param[out] out Receives a retained COM interface pointer; cleared on query failure.
     *
     * @return S_OK on success, E_POINTER for a null output, or E_NOINTERFACE for unsupported interfaces.
     */
    STDMETHODIMP QueryInterface(
        REFIID iid,
        void** out
    ) override {
        if (!out)
            return E_POINTER;

        *out = nullptr;

        if (iid == IID_IUnknown || iid == IID_IMFSourceReaderCallback) {
            *out = static_cast<IMFSourceReaderCallback*>(this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    /**
     * Atomically increments this COM callback's reference count.
     *
     * @return The incremented COM reference count.
     */
    STDMETHODIMP_(
        ULONG
    )

    AddRef() override {
        return ++references_;
    }

    /**
     * Releases one callback reference and destroys the object when the count reaches zero.
     *
     * @return The decremented reference count; 0 means the object was destroyed.
     */
    STDMETHODIMP_(
        ULONG
    )

    Release() override {
        const auto count = --references_;
        if (!count)
            delete this;
        return count;
    }

    /**
     * Processes reader results, media-type changes, and failures, then requests the next sample.
     *
     * @param[in] status The asynchronous read HRESULT; failure stops capture and reports a media error.
     * @param[in] stream_index The media stream index that triggered the callback.
     * @param[in] flags The Media Foundation sample-reader status flags.
     * @param[in] timestamp The native sample timestamp in 100-nanosecond units; XmaxSDK orders frames using
     * its own monotonic clock.
     * @param[in] sample The borrowed native video sample, valid only during the callback or synchronous
     * copy.
     *
     * @return S_OK; read failures are reported through the capture failure callback.
     */
    STDMETHODIMP OnReadSample(
        HRESULT status,
        [[maybe_unused]] DWORD stream_index,
        DWORD flags,
        [[maybe_unused]] LONGLONG timestamp,
        IMFSample* sample
    ) override {
        auto state = state_.lock();

        if (!state)
            return S_OK;

        std::lock_guard<std::mutex> lock(state->mutex);

        if (state->stopping)
            return S_OK;

        try {
            // The activity monitor reports asynchronously. Never wait for it on a
            // reader callback or while holding the capture lock. A replaced reader
            // cannot deliver its result to the next capture.
            const auto check_read = [&](HRESULT result, const char* operation) {
                if (result == MF_E_HW_MFT_FAILED_START_STREAMING && state->callbacks.defer_startup &&
                    state->callbacks.defer_startup([weak = state_, result, operation] {
                        if (auto current = weak.lock()) {
                            try {
                                check_device(result, operation, &current->symbolic_link);
                            } catch (const Error& error) {
                                std::lock_guard<std::mutex> guard(current->mutex);
                                current->fail(error);
                            }
                        }
                    }))
                    return false;
                check_device(result, operation);
                return true;
            };
            if (!check_read(status, "Camera capture"))
                return S_OK;
            require(!(flags & MF_SOURCE_READERF_ERROR), XMAX_CAMERA_CAPTURE_FAILED, "Camera reader failed");
            require(
                !(flags & MF_SOURCE_READERF_ENDOFSTREAM),
                XMAX_CAMERA_CAPTURE_FAILED,
                "Camera stream ended"
            );

            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                state->type();

            if (sample && state->discard_first_sample) {
                state->discard_first_sample = false;
                sample = nullptr;
            }

            Frame frame;
            if (sample)
                frame = state->copy(sample);

            // Start the next asynchronous read while media processing uses the owned pixels.
            const auto next = state->reader->ReadSample(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                0,
                nullptr,
                nullptr,
                nullptr,
                nullptr
            );
            if (sample)
                state->callbacks.frame(std::move(frame));

            check_read(next, "Request camera sample");
        } catch (const Error& error) {
            state->fail(error);
        } catch (const std::exception& error) {
            state->fail(Error(XMAX_CAMERA_CAPTURE_FAILED, error.what()));
        }

        return S_OK;
    }

    /**
     * Acknowledges reader events that require no additional processing.
     *
     * @param[in] stream_index The media stream index that triggered the callback.
     * @param[in] media_event The native media event, borrowed during the callback.
     *
     * @return S_OK to acknowledge the event.
     */
    STDMETHODIMP OnEvent(
        [[maybe_unused]] DWORD stream_index,
        IMFMediaEvent* media_event
    ) override {
        MediaEventType type = MEUnknown;
        if (!media_event || FAILED(media_event->GetType(&type)) ||
            (type != MEVideoCaptureDevicePreempted && type != MEVideoCaptureDeviceRemoved))
            return S_OK;
        if (auto state = state_.lock()) {
            try {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (type == MEVideoCaptureDeviceRemoved)
                    state->fail(Error(XMAX_CAMERA_DISCONNECTED, "The active camera was disconnected"));
                else
                    state->fail(Error(XMAX_CAMERA_IN_USE, "The camera was preempted by another application"));
            } catch (...) {}
        }
        return S_OK;
    }

    /**
     * Acknowledges reader flushing during capture shutdown.
     *
     * @param[in] stream_index The media stream index that triggered the callback.
     *
     * @return S_OK to acknowledge the reader flush.
     */
    STDMETHODIMP OnFlush(
        [[maybe_unused]] DWORD stream_index
    ) override {
        return S_OK;
    }
};

/**
 * Enumerates and captures Media Foundation cameras, preferring NV12 output.
 */
class MfCamera final : public CameraCapture {

    /**
     * The COM and Media Foundation initialization retained for the capture lifecycle.
     */
    std::unique_ptr<Platform> platform_;

    /**
     * The owned native camera media source.
     */
    Com<IMFMediaSource> source_;

    /**
     * The capture state shared with reader callbacks.
     */
    std::shared_ptr<CaptureState> state_;

  public:

    /**
     * Stops camera capture, drains callbacks, and releases owned media resources.
     */
    ~MfCamera() override {
        stop();
    }

    /**
     * Enumerates symbolic identifiers and display names of Media Foundation cameras.
     *
     * @return A camera information snapshot, or an empty collection if no cameras are available.
     */
    std::vector<CameraDevice> devices() override {
        Platform platform;
        Devices found;
        std::vector<CameraDevice> result;

        for (UINT32 i = 0; i < found.count; ++i)
            result.push_back(
                {attribute(
                    found.values[i],
                    MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK
                ),
                 attribute(
                     found.values[i],
                     MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME
                 ),
                 i == 0}
            );

        annotate_camera_positions(result);
        return result;
    }

    /**
     * Opens the selected camera, negotiates its output, and starts asynchronous reading.
     *
     * @param[in] id The UTF-8 camera identifier; an empty string selects the default camera.
     * @param[in] format The requested pixel dimensions and frame rate, subject to the interface's format
     * limits.
     * @param[in] callbacks Capture frame and failure callbacks, delivered on the native media thread and
     * drained before stop returns.
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     */
    void start(
        const std::string& id,
        xmax_video_format format,
        CaptureCallbacks callbacks,
        const Cancel& cancel
    ) override {
        stop();
        require(
            !cancel(),
            XMAX_CANCELLED,
            "Camera startup cancelled"
        );
        platform_ = std::make_unique<Platform>();

        Devices found;
        IMFActivate* selected = nullptr;

        std::wstring device;
        for (UINT32 i = 0; i < found.count; ++i) {
            const auto link = attribute(found.values[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &device);
            if (id.empty() || link == id) {
                selected = found.values[i];
                break;
            }
        }

        require(
            selected != nullptr,
            XMAX_CAMERA_CAPTURE_FAILED,
            "Requested camera is unavailable"
        );

        const auto name = attribute(
            selected,
            MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME
        );
        XmaxLogger::write(
            LogCategory::Media,
            XMAX_LOG_INFO,
            [&](auto language) {
                return XmaxLogger::localized(
                    language,
                    "选择摄像头 (Selected Camera)",
                    "Selected Camera"
                ) +
                       "\n└─ " + name;
            }
        );
        check_device(
            selected->ActivateObject(
                IID_IMFMediaSource,
                reinterpret_cast<void**>(source_.put())
            ),
            "Open camera; check Windows camera permissions", &device
        );
        state_ = std::make_shared<CaptureState>();
        state_->symbolic_link = std::move(device);
        state_->callbacks = std::move(callbacks);

        Com<IMFAttributes> attributes;
        checked(
            MFCreateAttributes(
                attributes.put(),
                2
            ),
            "Capture attributes"
        );

        auto callback = new ReaderCallback(state_);
        const auto result = attributes->SetUnknown(
            MF_SOURCE_READER_ASYNC_CALLBACK,
            callback
        );
        callback->Release();
        checked(
            result,
            "Capture callback"
        );
        checked(
            attributes->SetUINT32(
                MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,
                TRUE
            ),
            "Camera RGB conversion"
        );
        check_device(
            MFCreateSourceReaderFromMediaSource(
                source_.get(),
                attributes.get(),
                state_->reader.put()
            ),
            "Create camera reader", &state_->symbolic_link
        );
        state_->reader->SetStreamSelection(
            MF_SOURCE_READER_ALL_STREAMS,
            FALSE
        );
        check_device(
            state_->reader->SetStreamSelection(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                TRUE
            ),
            "Select camera video", &state_->symbolic_link
        );

        struct CaptureMode {
            Com<IMFMediaType> type;
            double distance;
        };
        std::vector<CaptureMode> modes;
        for (DWORD i = 0;; ++i) {
            Com<IMFMediaType> type;
            const auto result = state_->reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, type.put());
            if (FAILED(result)) {
                check_device_conflict(result, "Enumerate camera formats");
                break;
            }

            UINT32 width = 0, height = 0;
            if (FAILED(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height)) ||
                width < 2 || height < 2 || width % 2 || height % 2)
                continue;

            if (width > 8192 || height > 8192 || !request_capture_rate(type.get(), format.fps))
                continue;
            const auto rate = media_type_rate(type.get(), MF_MT_FRAME_RATE);
            if (rate <= 0) continue;
            const auto rotation = MFGetAttributeUINT32(type.get(), MF_MT_VIDEO_ROTATION, MFVideoRotationFormat_0);
            const auto quarter = rotation == MFVideoRotationFormat_90 || rotation == MFVideoRotationFormat_270;
            const auto distance = camera_capture_distance(quarter ? height : width, quarter ? width : height, rate, format);
            modes.push_back({std::move(type), distance});
        }
        std::stable_sort(modes.begin(), modes.end(), [](const auto& left, const auto& right) {
            return left.distance < right.distance;
        });

        bool configured = false;
        for (const auto& mode : modes) {
            const auto result = state_->reader->SetCurrentMediaType(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mode.type.get()
            );
            check_device_conflict(result, "Select camera capture format");
            if (FAILED(result))
                continue;

            Com<IMFMediaType> active;
            check_device(state_->reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, active.put()),
                    "Read selected camera capture format", &state_->symbolic_link);
            const auto active_rate = media_type_rate(active.get(), MF_MT_FRAME_RATE);
            if (active_rate <= 0)
                continue;

            state_->native_rotation = MFGetAttributeUINT32(mode.type.get(), MF_MT_VIDEO_ROTATION, MFVideoRotationFormat_0);
            configured = true;
            break;
        }
        require(configured, XMAX_CAMERA_CAPTURE_FAILED, "The camera does not support a compatible capture format");

        Com<IMFMediaType> output;
        checked(MFCreateMediaType(output.put()), "Create camera output format");
        checked(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Set camera output type");
        const auto negotiate = [&](const GUID& subtype) {
            checked(output->SetGUID(MF_MT_SUBTYPE, subtype), "Set camera pixel format");
            return state_->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, output.get());
        };
        const auto nv12 = negotiate(MFVideoFormat_NV12);
        if (FAILED(nv12)) {
            check_device_conflict(nv12, "Negotiate camera output");
            check_device(negotiate(MFVideoFormat_RGB32), "Negotiate camera output", &state_->symbolic_link);
        }
        state_->type();
        require(
            !cancel(),
            XMAX_CANCELLED,
            "Camera startup cancelled"
        );
        check_device(
            state_->reader
                ->ReadSample(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                0,
                nullptr,
                nullptr,
                nullptr,
                nullptr
            ),
            "Start camera capture", &state_->symbolic_link
        );
    }

    /**
     * Stops sample delivery, clears callbacks, and releases native camera resources.
     */
    void stop() noexcept override {
        if (state_) {
            Com<IMFSourceReader> reader;
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                state_->stopping = true;
                state_->callbacks = {};
                reader = std::move(state_->reader);
            }

            if (reader.get())
                reader->Flush(MF_SOURCE_READER_ALL_STREAMS);

            state_.reset();
        }

        if (source_.get())
            source_->Shutdown();

        source_ = {};
        platform_.reset();
    }
};
} // namespace

/**
 * Reports whether this SDK build provides native camera capture.
 */
bool camera_available() noexcept {
    return true;
}

/**
 * Creates a native camera adapter or reports unsupported capability on other platforms.
 *
 * @return An exclusively owned camera adapter; unsupported platforms throw a capability error.
 */
std::unique_ptr<CameraCapture> make_camera_capture() {
    return std::make_unique<MfCamera>();
}
} // namespace xmax::detail
