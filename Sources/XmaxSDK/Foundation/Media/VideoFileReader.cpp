//
//  VideoFileReader.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/VideoFileReader.hpp"

namespace xmax::detail {

/**
 * Copies luma and chroma from the visible rectangle using the coded height to locate the UV plane.
 */
Frame FileVideoLayout::copy_nv12(
    const uint8_t* data,
    size_t size,
    size_t pitch
) const {
    require(
        data && pitch >= coded_width && pitch <= 65536 && coded_height <= 8192 && width >= 2 && height >= 2 &&
            (left | top | width | height | coded_height) % 2 == 0 && left <= coded_width &&
            width <= coded_width - left && top <= coded_height && height <= coded_height - top,
        XMAX_MEDIA_ERROR,
        "Invalid decoded NV12 layout"
    );

    const size_t y = top * pitch + left;
    // UV starts after all coded luma rows, including padding below the visible rectangle.
    const size_t uv = (coded_height + top / 2) * pitch + left;
    require(
        uv + (height / 2 - 1) * pitch + width <= size,
        XMAX_MEDIA_ERROR,
        "Truncated NV12 frame"
    );

    xmax_video_frame view{};
    view.struct_size = sizeof(view);
    view.pixel_format = XMAX_NV12;
    view.width = width;
    view.height = height;
    view.planes[0] = data + y;
    view.planes[1] = data + uv;
    view.strides[0] = view.strides[1] = pitch;
    view.plane_sizes[0] = size - y;
    view.plane_sizes[1] = size - uv;
    return Frame::copy(view);
}
} // namespace xmax::detail

#ifdef _WIN32
#include "Foundation/Media/QuickTimeEdit.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

namespace xmax::detail {
namespace {
using Microsoft::WRL::ComPtr;

/**
 * Reports a failed Media Foundation operation with its native status code.
 *
 * @param[in] hr The Windows operation result.
 * @param[in] message The operation description to include in the error.
 * @throws Error If the operation failed.
 */
void checked(
    HRESULT hr,
    const char* message
) {
    if (FAILED(hr))
        throw Error(
            XMAX_MEDIA_ERROR,
            std::string(message) + " (HRESULT " + std::to_string(hr) + ")"
        );
}

/**
 * The playback worker's COM apartment and Media Foundation lifetime.
 */
struct Runtime {

    /**
     * Initializes COM and Media Foundation on the worker, unwinding COM if startup fails.
     */
    Runtime() {
        checked(
            CoInitializeEx(
                nullptr,
                COINIT_MULTITHREADED
            ),
            "Cannot initialize COM"
        );

        const auto hr = MFStartup(MF_VERSION);
        if (FAILED(hr)) {
            CoUninitialize();
            checked(
                hr,
                "Cannot initialize Media Foundation"
            );
        }
    }

    /**
     * Shuts down Media Foundation before leaving the worker's COM apartment.
     */
    ~Runtime() {
        MFShutdown();
        CoUninitialize();
    }
};

/**
 * A synchronous Media Foundation decoder for one selected file track.
 */
class Reader final : public VideoFileReader {

    /**
     * The worker runtime, declared first so it outlives every COM interface.
     */
    Runtime runtime_;

    /**
     * The source reader that owns the file stream and track decoders.
     */
    ComPtr<IMFSourceReader> reader_;

    /**
     * The stream selected on this reader. MAXDWORD denotes an absent optional audio track.
     */
    DWORD stream_ = MAXDWORD;

    /**
     * Whether this reader has drained its selected track.
     */
    bool ended_ = false;

    /**
     * The optional presentation segment of the selected QuickTime or MP4 track.
     */
    std::optional<QuickTimeEdit> edit_;

    /**
     * The decoder-to-movie shift in microseconds, resolved once per pass.
     */
    std::optional<int64_t> shift_us_;

    /**
     * The display rotation in degrees from the source video metadata.
     */
    unsigned rotation_ = 0;

    /**
     * The current NV12 surface and its visible rectangle before rotation.
     */
    FileVideoLayout layout_{};

    /**
     * The default row stride in bytes for a linear buffer without a surface mapping.
     */
    UINT32 stride_ = 0;

    /**
     * Selects a track and negotiates its uncompressed output.
     *
     * @param[in] kind The track's major media type.
     * @param[in] subtype The requested pixel or audio sample format.
     * @return The output media type negotiated by the decoder.
     */
    ComPtr<IMFMediaType> decode(
        const GUID& kind,
        const GUID& subtype
    ) {
        ComPtr<IMFMediaType> type;
        checked(
            MFCreateMediaType(&type),
            "Cannot create video file media type"
        );
        checked(
            type->SetGUID(
                MF_MT_MAJOR_TYPE,
                kind
            ),
            "Cannot select media kind"
        );
        checked(
            type->SetGUID(
                MF_MT_SUBTYPE,
                subtype
            ),
            "Cannot select decoder output"
        );
        if (kind == MFMediaType_Audio) {
            checked(
                type->SetUINT32(
                    MF_MT_AUDIO_BITS_PER_SAMPLE,
                    16
                ),
                "Cannot select PCM16 audio"
            );
            checked(
                type->SetUINT32(
                    MF_MT_AUDIO_SAMPLES_PER_SECOND,
                    sample_rate
                ),
                "Cannot select the file audio sample rate"
            );
        }

        checked(
            reader_->SetStreamSelection(
                stream_,
                TRUE
            ),
            "Cannot select file track"
        );
        checked(
            reader_->SetCurrentMediaType(
                stream_,
                nullptr,
                type.Get()
            ),
            "Unsupported file codec"
        );

        ComPtr<IMFMediaType> current;
        checked(
            reader_->GetCurrentMediaType(
                stream_,
                &current
            ),
            "Cannot read decoded media type"
        );
        return current;
    }

    /**
     * Reads the visible rectangle in the coordinate system of the coded surface.
     *
     * @param[in] type A native or decoded video type with matching coded dimensions.
     * @param[in,out] next The layout whose default visible area covers the full surface.
     * @return Whether a display aperture was present.
     * @throws Error If the aperture is malformed or falls outside the surface.
     */
    static bool read_aperture(
        IMFMediaType* type,
        FileVideoLayout& next
    ) {
        for (const auto& key : {MF_MT_GEOMETRIC_APERTURE, MF_MT_MINIMUM_DISPLAY_APERTURE}) {
            MFVideoArea area{};
            UINT32 size = 0;
            const HRESULT hr = type->GetBlob(
                key,
                reinterpret_cast<BYTE*>(&area),
                sizeof(area),
                &size
            );
            if (hr == MF_E_ATTRIBUTENOTFOUND)
                continue;
            require(
                SUCCEEDED(hr) && size == sizeof(area) && area.OffsetX.fract == 0 && area.OffsetY.fract == 0 &&
                    area.OffsetX.value >= 0 && area.OffsetY.value >= 0 && area.Area.cx > 0 &&
                    area.Area.cy > 0,
                XMAX_MEDIA_ERROR,
                "Invalid video display area"
            );
            next.left = static_cast<UINT32>(area.OffsetX.value);
            next.top = static_cast<UINT32>(area.OffsetY.value);
            next.width = static_cast<UINT32>(area.Area.cx);
            next.height = static_cast<UINT32>(area.Area.cy);
            require(
                next.left < next.coded_width && next.width <= next.coded_width - next.left &&
                    next.top < next.coded_height && next.height <= next.coded_height - next.top,
                XMAX_MEDIA_ERROR,
                "Video display area exceeds the decoded surface"
            );
            return true;
        }
        return false;
    }

    /**
     * Updates surface padding and stride while keeping the visible dimensions fixed.
     *
     * @param[in] type The decoder's current video output type.
     * @param[in] native The original track metadata during initial negotiation, otherwise null.
     * @throws Error If the output cannot be read as NV12 or the visible dimensions change.
     */
    void set_video_layout(
        IMFMediaType* type,
        IMFMediaType* native = nullptr
    ) {
        GUID subtype{};
        checked(
            type->GetGUID(
                MF_MT_SUBTYPE,
                &subtype
            ),
            "Missing decoded video format"
        );
        require(
            subtype == MFVideoFormat_NV12,
            XMAX_MEDIA_ERROR,
            "Decoder output must be NV12"
        );

        FileVideoLayout next{};
        checked(
            MFGetAttributeSize(
                type,
                MF_MT_FRAME_SIZE,
                &next.coded_width,
                &next.coded_height
            ),
            "Missing video dimensions"
        );
        validate_format({next.coded_width, next.coded_height, 1});
        next.width = next.coded_width;
        next.height = next.coded_height;

        // NV12 negotiation can temporarily omit the aperture until the decoder supplies its first frame.
        const bool has_aperture = read_aperture(
            type,
            next
        );
        if (!has_aperture && native) {
            UINT32 width = 0, height = 0;
            const auto hr = MFGetAttributeSize(
                native,
                MF_MT_FRAME_SIZE,
                &width,
                &height
            );
            if (SUCCEEDED(hr) && width == next.coded_width && height == next.coded_height)
                read_aperture(
                    native,
                    next
                );
        }

        require(
            !layout_.width || (layout_.width == next.width && layout_.height == next.height),
            XMAX_MEDIA_ERROR,
            "Visible video dimensions changed during playback"
        );
        layout_ = next;
        stride_ = MFGetAttributeUINT32(
            type,
            MF_MT_DEFAULT_STRIDE,
            layout_.coded_width
        );
    }

    /**
     * Checks the negotiated PCM layout both at startup and after a format change.
     *
     * @param[in] type The current decoded audio type.
     * @throws Error If the PCM layout is unsupported or changes during playback.
     */
    void set_audio_layout(
        IMFMediaType* type
    ) {
        GUID subtype{};
        const auto count = MFGetAttributeUINT32(
            type,
            MF_MT_AUDIO_NUM_CHANNELS,
            0
        );
        const auto rate = MFGetAttributeUINT32(
            type,
            MF_MT_AUDIO_SAMPLES_PER_SECOND,
            0
        );
        const auto bits = MFGetAttributeUINT32(
            type,
            MF_MT_AUDIO_BITS_PER_SAMPLE,
            0
        );
        checked(
            type->GetGUID(
                MF_MT_SUBTYPE,
                &subtype
            ),
            "Missing decoded audio format"
        );
        require(
            subtype == MFAudioFormat_PCM && bits == 16 && rate == sample_rate &&
                count >= 1 && count <= 8 && (!channels || channels == count),
            XMAX_MEDIA_ERROR,
            "Unsupported decoded audio format"
        );
        channels = count;
    }

    /**
     * Revalidates the selected track before reading a sample with a new media type.
     */
    void check_layout() {
        ComPtr<IMFMediaType> type;
        checked(
            reader_->GetCurrentMediaType(
                stream_,
                &type
            ),
            "Cannot read updated decoder format"
        );
        if (channels)
            set_audio_layout(type.Get());
        else
            set_video_layout(type.Get());
    }

    /**
     * Copies the visible pixels from a mapped sample and applies the file rotation.
     *
     * @param[in] sample The video sample borrowed from the reader.
     * @return An owned NV12 frame in display orientation.
     */
    Frame pixels(
        IMFSample* sample
    ) {
        ComPtr<IMFMediaBuffer> buffer;
        checked(
            sample->ConvertToContiguousBuffer(&buffer),
            "Cannot access video sample"
        );

        ComPtr<IMF2DBuffer2> surface;
        BYTE* data = nullptr;
        BYTE* base = nullptr;
        LONG pitch = 0;
        DWORD size = 0;
        Frame frame;

        if (SUCCEEDED(buffer.As(&surface)) &&
            SUCCEEDED(
                surface->Lock2DSize(
                    MF2DBuffer_LockFlags_Read,
                    &data,
                    &pitch,
                    &base,
                    &size
                )
            )) {
            /**
             * Releases the two-dimensional mapping even when copying fails.
             */
            struct Unlock {

                /**
                 * The locked surface borrowed from the sample.
                 */
                IMF2DBuffer2* value;

                /**
                 * Ends the read lock before the surface is released.
                 */
                ~Unlock() {
                    value->Unlock2D();
                }
            } unlock{surface.Get()};

            const auto offset = reinterpret_cast<uintptr_t>(data) - reinterpret_cast<uintptr_t>(base);
            require(
                offset <= size && pitch > 0,
                XMAX_MEDIA_ERROR,
                "Invalid NV12 surface"
            );
            frame = layout_.copy_nv12(
                data,
                size - offset,
                static_cast<size_t>(pitch)
            );
        } else {
            ComPtr<IMF2DBuffer> legacy;
            const auto stride = SUCCEEDED(buffer.As(&legacy)) ? layout_.coded_width : stride_;
            checked(
                buffer->Lock(
                    &data,
                    nullptr,
                    &size
                ),
                "Cannot map video data"
            );

            /**
             * Releases the contiguous mapping even when copying fails.
             */
            struct Unlock {

                /**
                 * The locked buffer borrowed from the sample.
                 */
                IMFMediaBuffer* value;

                /**
                 * Ends the read lock before the buffer is released.
                 */
                ~Unlock() {
                    value->Unlock();
                }
            } unlock{buffer.Get()};

            frame = layout_.copy_nv12(
                data,
                size,
                stride
            );
        }

        return rotation_
                   ? rotate_camera_frame(
                         std::move(frame),
                         rotation_
                     )
                   : std::move(frame);
    }

  public:

    /**
     * Opens the file and configures one decoder on its playback worker.
     *
     * @param[in] path The UTF-8 path to a local file with a finite duration.
     * @param[in] track The track to decode on this worker.
     */
    Reader(
        const std::string& path,
        FileTrack track
    ) {
        // Open the file as a byte stream to avoid URL resolution.
        const auto file = std::filesystem::u8path(path);
        std::error_code ec;
        require(
            std::filesystem::is_regular_file(
                file,
                ec
            ),
            XMAX_IO_ERROR,
            "Cannot open local video file"
        );

        {
            std::ifstream metadata(
                file,
                std::ios::binary
            );
            edit_ = QuickTimeEdit::read(
                metadata,
                track
            );
        }

        ComPtr<IMFByteStream> source;
        checked(
            MFCreateFile(
                MF_ACCESSMODE_READ,
                MF_OPENMODE_FAIL_IF_NOT_EXIST,
                MF_FILEFLAGS_NONE,
                file.c_str(),
                &source
            ),
            "Cannot read local video file"
        );
        checked(
            MFCreateSourceReaderFromByteStream(
                source.Get(),
                nullptr,
                &reader_
            ),
            "Unsupported video file"
        );

        PROPVARIANT duration{};
        checked(
            reader_->GetPresentationAttribute(
                static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                MF_PD_DURATION,
                &duration
            ),
            "Missing video duration"
        );
        if (duration.vt == VT_UI8)
            duration_us = static_cast<int64_t>(duration.uhVal.QuadPart / 10);
        PropVariantClear(&duration);
        require(
            duration_us > 0 &&
                duration_us <=
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::duration::max() / 4).count(),
            XMAX_MEDIA_ERROR,
            "Invalid video duration"
        );

        checked(
            reader_->SetStreamSelection(
                static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS),
                FALSE
            ),
            "Cannot select video tracks"
        );

        ComPtr<IMFMediaType> native;
        const auto& requested = track == FileTrack::Audio ? MFMediaType_Audio : MFMediaType_Video;
        for (DWORD i = 0;; ++i) {
            ComPtr<IMFMediaType> type;
            const auto hr = reader_->GetNativeMediaType(
                i,
                0,
                &type
            );
            if (hr == MF_E_INVALIDSTREAMNUMBER)
                break;
            checked(
                hr,
                "Cannot inspect video file tracks"
            );

            GUID kind{};
            checked(
                type->GetGUID(
                    MF_MT_MAJOR_TYPE,
                    &kind
                ),
                "Unknown file track"
            );
            if (kind == requested) {
                stream_ = i;
                native = std::move(type);
                break;
            }
        }

        if (track == FileTrack::Audio) {
            if (native) {
                auto audio = decode(
                    MFMediaType_Audio,
                    MFAudioFormat_PCM
                );
                set_audio_layout(audio.Get());
            }
            return;
        }

        require(
            native != nullptr,
            XMAX_MEDIA_ERROR,
            "File has no video track"
        );
        rotation_ = MFGetAttributeUINT32(
            native.Get(),
            MF_MT_VIDEO_ROTATION,
            0
        );
        auto video = decode(
            MFMediaType_Video,
            MFVideoFormat_NV12
        );
        set_video_layout(
            video.Get(),
            native.Get()
        );

        UINT32 numerator = 0, denominator = 0;
        MFGetAttributeRatio(
            video.Get(),
            MF_MT_FRAME_RATE,
            &numerator,
            &denominator
        );
        const auto fps =
            numerator && denominator ? std::max(1.0, std::round(double(numerator) / denominator)) : 30.0;
        format = {layout_.width, layout_.height, static_cast<uint32_t>(std::min(1000.0, fps))};
        if (rotation_ == 90 || rotation_ == 270)
            std::swap(
                format.width,
                format.height
            );
        validate_format(format);
    }

    /**
     * Seeks the selected track to the start of the file.
     */
    void rewind() override {
        if (stream_ == MAXDWORD)
            return;

        PROPVARIANT position{};
        position.vt = VT_I8;
        checked(
            reader_->SetCurrentPosition(
                GUID_NULL,
                position
            ),
            "Cannot rewind video"
        );
        ended_ = false;
        shift_us_.reset();
    }

    /**
     * Reads the next available sample from this track.
     *
     * @param[out] out Receives one frame or PCM buffer and its file-relative timestamp.
     * @return False for an absent or exhausted track.
     */
    bool read(
        FileSample& out
    ) override {
        while (stream_ != MAXDWORD && !ended_) {
            DWORD index = 0, flags = 0;
            LONGLONG pts = 0;
            ComPtr<IMFSample> sample;
            checked(
                reader_->ReadSample(
                    stream_,
                    0,
                    &index,
                    &flags,
                    &pts,
                    &sample
                ),
                "Cannot decode video file"
            );
            require(
                !(flags & MF_SOURCE_READERF_ERROR),
                XMAX_MEDIA_ERROR,
                "Video file decoder failed"
            );
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                check_layout();

            ended_ = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
            if (!sample || (!channels && !edit_ && pts < 0))
                continue;

            out = {};
            out.time_us = pts / 10;
            if (edit_) {
                if (!shift_us_)
                    shift_us_ = edit_->offset_us(out.time_us);
                out.time_us += *shift_us_;
                if (out.time_us >= edit_->end_us) {
                    ended_ = true;
                    return false;
                }
            }
            if (!channels) {
                if (edit_) {
                    // A rounded edit and a truncated decoder timestamp can differ by one microsecond.
                    if (out.time_us < edit_->start_us - 1)
                        continue;
                    out.time_us = std::max(out.time_us, edit_->start_us);
                }
                out.video = pixels(sample.Get());
            } else {
                ComPtr<IMFMediaBuffer> buffer;
                checked(
                    sample->ConvertToContiguousBuffer(&buffer),
                    "Cannot access file audio"
                );

                DWORD size = 0;
                checked(
                    buffer->GetCurrentLength(&size),
                    "Cannot read file audio size"
                );
                if (!size)
                    continue;
                require(
                    size <= 32 * 1024 * 1024 && size % (channels * sizeof(int16_t)) == 0,
                    XMAX_MEDIA_ERROR,
                    "Invalid PCM audio size"
                );

                size_t skip = 0;
                if (edit_) {
                    const auto first = sample_position(out.time_us);
                    const auto begin = std::max(first, sample_position(edit_->start_us));
                    const int64_t frames = size / (channels * sizeof(int16_t));
                    const auto end = std::min(first + frames, sample_position(edit_->end_us));
                    if (begin >= end)
                        continue;

                    // Crop after resampling so a partial AAC buffer retains its exact sample position.
                    skip = static_cast<size_t>(begin - first) * channels * sizeof(int16_t);
                    size = static_cast<DWORD>((end - begin) * channels * sizeof(int16_t));
                    if (begin != first)
                        out.time_us = edit_->start_us;
                }
                out.pcm.resize(size / sizeof(int16_t));
                BYTE* bytes = nullptr;
                checked(
                    buffer->Lock(
                        &bytes,
                        nullptr,
                        nullptr
                    ),
                    "Cannot map file audio"
                );
                std::memcpy(
                    out.pcm.data(),
                    bytes + skip,
                    size
                );
                buffer->Unlock();
            }
            return true;
        }
        return false;
    }
};
} // namespace

/**
 * Creates a Media Foundation reader on the playback worker.
 */
std::unique_ptr<VideoFileReader> open_video_file(
    const std::string& path,
    FileTrack track
) {
    return std::make_unique<Reader>(
        path,
        track
    );
}
} // namespace xmax::detail
#else
namespace xmax::detail {

/**
 * Reports that local file decoding requires Windows.
 */
std::unique_ptr<VideoFileReader> open_video_file(
    const std::string&,
    FileTrack
) {
    throw Error(
        XMAX_UNSUPPORTED,
        "Local video file decoding requires Windows"
    );
}
} // namespace xmax::detail
#endif
