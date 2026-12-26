//
//  xmax.h
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

/**
 * @file xmax.h
 *
 * The stable UTF-8 C ABI, with structures packed on eight-byte boundaries.
 *
 * Initialize struct_size before using sized structures and specify XMAX_ABI_VERSION in creation
 * configurations. Release SDK allocations through their matching release functions, never your app's
 * allocator. Negative results indicate failure; XMAX_NO_EVENT means an empty event or frame queue. C++
 * exceptions do not cross this boundary; read xmax_last_error on the same thread after failure. Lifecycle
 * and storage operations block; use worker threads and finish concurrent handle use before destruction.
 */

#ifndef XMAX_SDK_H
#define XMAX_SDK_H
#include <stddef.h>
#include <stdint.h>
#if defined(_WIN32)
#if defined(XMAX_BUILDING_SDK)
#define XMAX_API __declspec(dllexport)
#else
#define XMAX_API __declspec(dllimport)
#endif
#define XMAX_CALL __cdecl
#else
#define XMAX_API __attribute__((visibility("default")))
#define XMAX_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define XMAX_ABI_VERSION 2u
#pragma pack(push, 8)

/**
 * The opaque client handle, created by xmax_client_create and released by xmax_client_destroy.
 */
typedef struct xmax_client_impl* xmax_client;

/**
 * The opaque realtime handle, created by xmax_realtime_create and released by xmax_realtime_destroy.
 */
typedef struct xmax_realtime_impl* xmax_realtime;

/**
 * A frame handle whose pixels remain accessible until xmax_frame_release.
 */
typedef struct xmax_frame_impl* xmax_frame;

/**
 * The opaque owner of returned UTF-8 text, released by xmax_string_release.
 */
typedef struct xmax_string_impl* xmax_string;

/**
 * The opaque camera enumeration snapshot, released by xmax_camera_list_release.
 */
typedef struct xmax_camera_list_impl* xmax_camera_list;

/**
 * The opaque storage transfer controller, released by xmax_storage_destroy.
 */
typedef struct xmax_storage_impl* xmax_storage;

/**
 * The opaque upload metadata owner, released by xmax_uploaded_file_release.
 */
typedef struct xmax_uploaded_file_impl* xmax_uploaded_file;

/**
 * An SDK result: 0 indicates success, positive values indicate no pending data, and negative values indicate
 * failure.
 */
typedef int32_t xmax_result;

/**
 * SDK result codes; nonnegative values do not indicate failure.
 */
enum {

    /**
     * The operation succeeded.
     */
    XMAX_OK = 0,

    /**
     * No event, log, or video frame is available; this is not a failure.
     */
    XMAX_NO_EVENT = 1,

    /**
     * An argument is null, out of range, malformed, or has an incompatible structure version.
     */
    XMAX_INVALID_ARGUMENT = -1,

    /**
     * The current lifecycle state does not permit the operation.
     */
    XMAX_INVALID_STATE = -2,

    /**
     * Network byte transport failed.
     */
    XMAX_NETWORK_ERROR = -3,

    /**
     * The service returned an API error or invalid response envelope.
     */
    XMAX_API_ERROR = -4,

    /**
     * RTC engine, room connection, or native signaling failed.
     */
    XMAX_RTC_ERROR = -5,

    /**
     * The operation exceeded its deadline.
     */
    XMAX_TIMEOUT = -6,

    /**
     * The operation was cancelled or invalidated.
     */
    XMAX_CANCELLED = -7,

    /**
     * The SDK build or platform does not provide the requested capability.
     */
    XMAX_UNSUPPORTED = -8,

    /**
     * An unclassified internal SDK failure occurred.
     */
    XMAX_INTERNAL_ERROR = -9,

    /**
     * The output buffer is too small.
     */
    XMAX_BUFFER_TOO_SMALL = -10,

    /**
     * Device capture, pixel layout, or media processing failed.
     */
    XMAX_MEDIA_ERROR = -11,

    /**
     * Local file access or destination publication failed.
     */
    XMAX_IO_ERROR = -12,

    /**
     * The reference image failed the requested safety check.
     */
    XMAX_UNSAFE_IMAGE = -13,

    /**
     * API credentials are absent or empty.
     */
    XMAX_INVALID_API_KEY = -14,

    /**
     * Session data or heartbeat state is invalid.
     */
    XMAX_SESSION_ERROR = -15,

    /**
     * The system denied camera access.
     */
    XMAX_CAMERA_PERMISSION_DENIED = -16,

    /**
     * The system denied microphone access.
     */
    XMAX_MICROPHONE_PERMISSION_DENIED = -17,

    /**
     * File upload failed.
     */
    XMAX_UPLOAD_ERROR = -18,

    /**
     * File download failed.
     */
    XMAX_DOWNLOAD_ERROR = -19,

    /** Camera access conflicted with another user of the device. */
    XMAX_CAMERA_IN_USE = -20,

    /** The active camera was removed or invalidated. */
    XMAX_CAMERA_DISCONNECTED = -21,

    /** Capture failed without evidence of contention, removal or denied access. */
    XMAX_CAMERA_CAPTURE_FAILED = -22
};

/**
 * The realtime media, connection, and generation lifecycle state.
 */
typedef enum xmax_state {

    /**
     * No usable local media is bound.
     */
    XMAX_IDLE,

    /**
     * Local media is ready without an active RTC connection.
     */
    XMAX_READY,

    /**
     * Server-session allocation and RTC join are in progress.
     */
    XMAX_CONNECTING,

    /**
     * RTC is connected without an active generation task.
     */
    XMAX_CONNECTED,

    /**
     * Generation is active and receiving its result stream.
     */
    XMAX_GENERATING,

    /**
     * Operations are being cancelled and connection resources released.
     */
    XMAX_DISCONNECTING,

    /**
     * Local media is being prepared; connection and generation are not yet permitted.
     */
    XMAX_PREPARING = 6
} xmax_state;

/**
 * The pixel layout determining plane count and row-stride interpretation.
 */
typedef enum xmax_pixel_format {

    /**
     * Single-plane BGRA, four bytes per pixel.
     */
    XMAX_BGRA = 1,
    /**
     * Two-plane 4:2:0: Y followed by interleaved UV.
     */
    XMAX_NV12 = 2,
    /**
     * Three-plane 4:2:0: Y, U, and V.
     */
    XMAX_I420 = 3
} xmax_pixel_format;

/**
 * The application event type determining which payload fields are valid.
 */
typedef enum xmax_event_type {

    /**
     * A lifecycle state change.
     */
    XMAX_EVENT_STATE = 1,

    /**
     * An SDK failure described by code and message.
     */
    XMAX_EVENT_ERROR = 2,

    /**
     * Actual transport or video statistics, with direction and valid fields in the payload.
     */
    XMAX_EVENT_STATISTICS = 3,

    /**
     * Generation startup progress or completion. Poll xmax_event_info for all eight stages.
     */
    XMAX_EVENT_TIMING = 4,

    /**
     * A quality-level change with direction, level, and effective format.
     */
    XMAX_EVENT_QUALITY_CHANGE = 5, /* direction, quality=tier 1..5, effective dimensions and fps. */

    /**
     * A device performance event; code 1 means constrained and 0 means recovered.
     */
    XMAX_EVENT_PERFORMANCE = 6, /* code: 1=limited, 0=recovered; dimensions/fps are recommendations. */

    /**
     * A physical microphone level; code is -1 when unavailable or 0 through 255.
     */
    XMAX_EVENT_MICROPHONE_LEVEL = 7,

    /**
     * One paired network sample; quality is uplink and code is downlink.
     */
    XMAX_EVENT_NETWORK_QUALITY = 8
} xmax_event_type;

/**
 * The combinable process-wide logging option bits.
 */
enum {

    /**
     * Disables business and performance logging.
     */
    XMAX_LOG_NONE = 0,
    /**
     * Enables lifecycle, service, media, and other business diagnostics.
     */
    XMAX_LOG_BUSINESS = 1u << 0,
    /**
     * Enables actual frame-rate, processing-time, transport, and quality-performance diagnostics.
     */
    XMAX_LOG_PERFORMANCE = 1u << 1,
    /**
     * Enables both business and performance logging.
     */
    XMAX_LOG_ALL = 3u
};

/**
 * The log severity.
 */
typedef enum xmax_log_level {

    /**
     * Detailed debug diagnostics.
     */
    XMAX_LOG_DEBUG,

    /**
     * Normal operation and state information.
     */
    XMAX_LOG_INFO,

    /**
     * A condition requiring attention that may not cause failure.
     */
    XMAX_LOG_WARNING,

    /**
     * An operation failure or unrecoverable condition.
     */
    XMAX_LOG_ERROR
} xmax_log_level;

/**
 * The output language for log messages.
 */
typedef enum xmax_log_language {

    /**
     * Chinese log messages.
     */
    XMAX_LOG_CHINESE,
    /**
     * English log messages.
     */
    XMAX_LOG_ENGLISH
} xmax_log_language;

/**
 * A redacted log record owning its text buffers.
 */
typedef struct xmax_log_record {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The record severity, using the XMAX_LOG_* severity values.
     */
    xmax_log_level level;

    /**
     * The business and performance logging bitmask.
     */
    uint32_t options;

    /**
     * Reserved; your app must keep this field zero.
     */
    uint32_t reserved;

    /**
     * The record creation timestamp, in Unix UTC microseconds.
     */
    int64_t timestamp_us;

    /**
     * A process-wide increasing sequence number; dropped records can leave gaps.
     */
    uint64_t sequence;

    /**
     * The NUL-terminated category label.
     */
    char category[32];

    /**
     * The NUL-terminated UTF-8 diagnostic text.
     */
    char message[4096];

} xmax_log_record;

/**
 * The client's ABI version, credentials, model, and timeout; strings are copied during creation.
 */
typedef struct xmax_client_config {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The SDK ABI version; use XMAX_ABI_VERSION when creating configurations.
     */
    uint32_t abi_version;

    /**
     * The UTF-8 API credential, copied at creation; empty permits local preparation.
     */
    const char* api_key;

    /**
     * Use x2.2 or x2.2-flash. The deprecated x2.1 and x2.1-flash remain supported. NULL selects x2.1.
     */
    const char* model;

    /**
     * The HTTP timeout in milliseconds; 0 selects the 15000-millisecond default.
     */
    uint32_t http_timeout_ms;

} xmax_client_config;

/**
 * Video dimensions and frame rate for external input or camera output.
 *
 * Camera dimensions must match one of the selected model's targets returned by xmax_model_get_info.
 * The frame rate must be positive and supported by the capture device.
 * External input accepts even dimensions in [4, 8192] and a positive nominal frame rate.
 * Resolved external processing dimensions remain within the model pixel budget.
 * Camera frames are center-cropped and scaled to the configured dimensions for preview and publication.
 */
typedef struct xmax_video_format {

    /**
     * The video width, in pixels.
     */
    uint32_t width;

    /**
     * The video height, in pixels.
     */
    uint32_t height;

    /**
     * The video frame rate, in frames per second.
     */
    uint32_t fps;

} xmax_video_format;

/** Media dimensions in pixels, independent of frame rate and encoding. */
typedef struct xmax_media_size {
    double width;
    double height;
} xmax_media_size;


/**
 * A read-only video-plane view with format, monotonic timestamp, byte strides, and accessible sizes.
 */
typedef struct xmax_video_frame {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The video pixel format determining plane count and byte layout.
     */
    xmax_pixel_format pixel_format;

    /**
     * The video width, in pixels.
     */
    uint32_t width;

    /**
     * The video height, in pixels.
     */
    uint32_t height;

    /**
     * The strictly increasing monotonic timestamp, in microseconds, within one input binding.
     */
    int64_t timestamp_us;

    /**
     * Borrowed read-only plane pointers, valid for the input call or owning frame handle's lifetime.
     */
    const uint8_t* planes[3];

    /**
     * The row stride of each plane, in bytes rather than pixels.
     */
    size_t strides[3];

    /**
     * The accessible bytes from each plane pointer, used to validate row layout.
     */
    size_t plane_sizes[3];

} xmax_video_frame;

/**
 * The sample representation of interleaved external PCM.
 */
typedef enum xmax_audio_sample_format {

    /**
     * Signed little-endian 16-bit samples.
     */
    XMAX_AUDIO_PCM16 = 0,

    /**
     * Little-endian IEEE 754 32-bit samples, finite and in [-1, 1].
     */
    XMAX_AUDIO_FLOAT32 = 1,

    /** Signed packed little-endian samples. */
    XMAX_AUDIO_PCM24 = 2,
    XMAX_AUDIO_PCM32 = 3,
    /** Little-endian IEEE 754 64-bit samples, finite and in [-1, 1]. */
    XMAX_AUDIO_FLOAT64 = 4,

    /** Contiguous planes in channel order, each containing samples_per_channel samples. */
    XMAX_AUDIO_PCM16_PLANAR = 5,
    XMAX_AUDIO_FLOAT32_PLANAR = 6,
    XMAX_AUDIO_PCM24_PLANAR = 7,
    XMAX_AUDIO_PCM32_PLANAR = 8,
    XMAX_AUDIO_FLOAT64_PLANAR = 9

} xmax_audio_sample_format;

/**
 * Borrowed external PCM on the same monotonic timeline as the source video.
 */
typedef struct xmax_external_audio_frame {

    /**
     * The structure size in bytes; initialize with sizeof.
     */
    uint32_t struct_size;

    /**
     * The sample type and channel layout, fixed for this binding.
     */
    xmax_audio_sample_format sample_format;

    /**
     * The sampling frequency in [8000, 192000] Hz, fixed for this binding.
     */
    uint32_t sample_rate;

    /**
     * The channel count in [1, 8], fixed for this binding; channels are mixed equally.
     */
    uint32_t channels;

    /**
     * The positive sample count per channel.
     */
    uint32_t samples_per_channel;

    /**
     * The first sample timestamp, in nonnegative monotonic microseconds shared with video.
     */
    int64_t timestamp_us;

    /**
     * The contiguous interleaved samples or channel planes, borrowed until submission returns.
     */
    const void* data;

    /**
     * The exact sample byte count; samples_per_channel * channels * bytes per sample, at most 32 MiB.
     */
    size_t data_size;

} xmax_external_audio_frame;

/**
 * Declares external video and optional PCM upload without microphone capture or local audio playback.
 */
typedef struct xmax_external_media_config {

    /**
     * The structure size in bytes; initialize with sizeof.
     */
    uint32_t struct_size;

    /**
     * The exact video input dimensions and frame rate, retained without pixel scaling.
     */
    xmax_video_format video_format;

    /**
     * Whether the source supplies PCM audio; must be 0 or 1 and remains fixed until unbinding.
     */
    int32_t has_audio;

} xmax_external_media_config;

/**
 * A directional RTC video snapshot. Unavailable numeric metrics are -1; available is 0 after cleanup.
 */
typedef struct xmax_video_statistics {

    /**
     * The structure size in bytes; initialize with sizeof.
     */
    uint32_t struct_size;

    /**
     * Whether this direction has a current video statistics snapshot.
     */
    int32_t available;

    /**
     * The transport direction: 0 for uplink and 1 for downlink.
     */
    int32_t direction;

    /**
     * The result user account for downlink; empty for uplink or when unavailable.
     */
    char user_id[128];

    /**
     * The encoded uplink or received downlink width, in pixels.
     */
    int32_t width;

    /**
     * The encoded uplink or received downlink height, in pixels.
     */
    int32_t height;

    /**
     * The local capture frame rate; unavailable for downlink.
     */
    int32_t capture_fps;

    /**
     * The local encoder output frame rate; unavailable for downlink.
     */
    int32_t encode_fps;

    /**
     * The outgoing transmission frame rate; unavailable for downlink.
     */
    int32_t send_fps;

    /**
     * The received decoder output frame rate; unavailable for uplink.
     */
    int32_t decode_fps;

    /**
     * The native RTC render frame rate, excluding SDK processing; unavailable for uplink.
     */
    int32_t render_fps;

    /**
     * The sent or received video bitrate, in kbps.
     */
    int32_t bitrate_kbps;

    /**
     * The sent or received video packet loss, in [0, 100].
     */
    int32_t packet_loss_percent;

    /**
     * The RTC media end-to-end delay, in milliseconds; unavailable for uplink.
     */
    int32_t e2e_ms;

} xmax_video_statistics;

/**
 * The prompt, optional reference image, and face-restoration conditions; strings remain valid throughout the
 * call.
 */
typedef struct xmax_generation_context {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The generation prompt, encoded as UTF-8.
     */
    const char* prompt;

    /**
     * An optional reference image path or service-supported URL; NULL omits it.
     */
    const char* reference_path;

    /**
     * A nonzero value enables face restoration.
     */
    int32_t face_restoration;

} xmax_generation_context;

/**
 * A lifecycle, failure, quality, or statistics event; negative metrics mean unavailable.
 */
typedef struct xmax_event {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The event type determining which remaining fields are valid.
     */
    xmax_event_type type;

    /**
     * The realtime state at event creation or snapshot acquisition.
     */
    xmax_state state;

    /**
     * The SDK error code or performance-warning flag, depending on event type.
     */
    xmax_result code;

    /**
     * The NUL-terminated UTF-8 diagnostic text.
     */
    char message[512];

    /**
     * The NUL-terminated session identifier, empty before session creation.
     */
    char session_id[128];

    /**
     * The NUL-terminated task identifier, empty before generation starts.
     */
    char task_id[128];

    /**
     * The transport direction: 0 for uplink or 1 for downlink.
     */
    int32_t direction;

    /**
     * The event video's width, in pixels.
     */
    int32_t width;

    /**
     * The event video's height, in pixels.
     */
    int32_t height;

    /**
     * The event video's frame rate, in frames per second.
     */
    int32_t fps;

    /**
     * The actual video bitrate, in kbps.
     */
    int32_t bitrate_kbps;

    /**
     * The video packet-loss rate, as a percentage.
     */
    int32_t packet_loss_percent;

    /**
     * The network-quality rating or video quality level, depending on event type.
     */
    int32_t quality;

    /**
     * The end-to-end latency, in milliseconds.
     */
    int32_t e2e_ms;

    /**
     * The server-session creation duration, in milliseconds.
     */
    double session_ms;

    /**
     * The RTC room join duration, in milliseconds.
     */
    double rtc_join_ms;

    /**
     * The time spent publishing the prepared local tracks, in milliseconds.
     */
    double publish_ms;

    /**
     * The time from remote video subscription to a displayable result, in milliseconds.
     */
    double first_frame_ms;

    /**
     * The elapsed time from generation startup to result readiness or failure, in milliseconds.
     * Local preview and idle time before the request are excluded. A negative value marks an
     * intermediate snapshot. A negative event code reports failure and includes time in the failed stage.
     */
    double total_ms;

} xmax_event;

/**
 * SDK capability flags; queries include only implemented capabilities.
 */
enum {

    /**
     * The build provides native RTC connection and video transport.
     */
    XMAX_CAP_RTC = 1u << 0,

    /**
     * The build provides native camera capture.
     */
    XMAX_CAP_CAMERA = 1u << 1,

    /**
     * The build provides native HWND video rendering.
     */
    XMAX_CAP_NATIVE_WINDOW = 1u << 2,

    /**
     * The build provides uploads, downloads, and storage operations.
     */
    XMAX_CAP_STORAGE = 1u << 3,

    /**
     * Provides trajectory coordinate mapping, task signaling, and effect-data queries.
     */
    XMAX_CAP_TRAJECTORY = 1u << 5,

    /**
     * The RTC build provides copied result-user PCM and video output on a shared rendering timeline.
     */
    XMAX_CAP_REMOTE_MEDIA_OUTPUT = 1u << 6,

    /**
     * The RTC build supports source-bound external PCM upload.
     */
    XMAX_CAP_EXTERNAL_AUDIO_INPUT = 1u << 7,

    /**
     * Native microphone capture requests Windows acoustic echo cancellation.
     * This reports SDK support, not whether a particular audio endpoint enables the effect.
     */
    XMAX_CAP_MICROPHONE_AEC = 1u << 8,
    /** Shared remote playback, including a synchronized audio/video callback. */
    XMAX_CAP_REMOTE_PLAYBACK = 1u << 10
};

/**
 * The native window's video aspect-ratio and cropping policy.
 */
enum {

    /**
     * Fits the entire video while preserving aspect ratio, padding unused space.
     */
    XMAX_CONTENT_FIT = 0,
    /**
     * Fills the target while preserving aspect ratio, cropping overflow from the center.
     */
    XMAX_CONTENT_FILL = 1
};

/**
 * The SDK's ABI version and implemented capability flags.
 */
typedef struct xmax_capabilities {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The SDK ABI version; use XMAX_ABI_VERSION when creating configurations.
     */
    uint32_t abi_version;

    /**
     * The implemented capability bitmask, interpreted using XMAX_CAP_* constants.
     */
    uint64_t flags;

} xmax_capabilities;

/**
 * The enclosure position reported for a capture device.
 */
typedef enum xmax_camera_position {

    /**
     * The device has no known front or back panel.
     */
    XMAX_CAMERA_POSITION_UNSPECIFIED = 0,

    /**
     * The camera faces the user.
     */
    XMAX_CAMERA_POSITION_FRONT = 1,

    /**
     * The camera faces away from the user.
     */
    XMAX_CAMERA_POSITION_BACK = 2
} xmax_camera_position;

/**
 * Borrows camera strings from an enumeration snapshot; invalid after snapshot release.
 */
typedef struct xmax_camera_info {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The camera identifier used to select this device explicitly.
     */
    const char* id;

    /**
     * The camera's display name; not a unique device identifier.
     */
    const char* name;

    /**
     * Nonzero for the default device in this enumeration; 0 for other devices.
     */
    int32_t is_default;

} xmax_camera_info;

/**
 * Initial microphone input for a local camera stream.
 */
typedef enum xmax_microphone_kind {
    /**
     * Creates video without microphone capture.
     */
    XMAX_MICROPHONE_DISABLED = 0,

    /**
     * Captures from the system default recording endpoint on connection.
     */
    XMAX_MICROPHONE_SYSTEM_DEFAULT = 1,

    /**
     * Captures from the specified recording endpoint on connection.
     */
    XMAX_MICROPHONE_DEVICE = 2
} xmax_microphone_kind;

/**
 * Camera creation settings; mirror affects preview and publication, retaining result-display settings.
 */
typedef struct xmax_local_camera_options {
    /**
     * Initialize with sizeof(xmax_local_camera_options).
     */
    uint32_t struct_size;
    /**
     * UTF-8 camera identifier; NULL selects the system default.
     */
    const char* device_id;
    /**
     * Camera output format; all zeros selects the model default.
     */
    xmax_video_format video_format;
    /**
     * 1 mirrors local preview and published camera video; 0 disables mirroring.
     */
    int32_t mirror;
    /**
     * One of xmax_microphone_kind; capture begins only on connection.
     */
    int32_t microphone;
    /**
     * Required UTF-8 recording endpoint ID for XMAX_MICROPHONE_DEVICE.
     */
    const char* microphone_device_id;
} xmax_local_camera_options;

/**
 * The storage transfer lifecycle state.
 */
enum {

    /**
     * No transfer is active.
     */
    XMAX_TRANSFER_IDLE,

    /**
     * A transfer is in progress.
     */
    XMAX_TRANSFER_RUNNING,

    /**
     * The transfer completed successfully.
     */
    XMAX_TRANSFER_SUCCEEDED,

    /**
     * The transfer stopped after a failure.
     */
    XMAX_TRANSFER_FAILED,

    /**
     * The transfer stopped after cancellation.
     */
    XMAX_TRANSFER_CANCELLED
};

/**
 * Transfer progress containing state, completed bytes, and total bytes.
 */
typedef struct xmax_transfer_progress {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The current XMAX_TRANSFER_* state.
     */
    int32_t state;

    /**
     * The transferred byte count.
     */
    uint64_t transferred;

    /**
     * The total transfer size, in bytes; 0 when unknown.
     */
    uint64_t total;

} xmax_transfer_progress;

/**
 * The upload filename, optional MIME type, and image safety-check policy.
 */
typedef struct xmax_upload_options {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * Source filename for generic uploads. Typed media uploads ignore this field.
     */
    const char* file_name;

    /**
     * Optional MIME type for generic uploads. Typed media uploads inspect the input header.
     */
    const char* content_type;

    /**
     * A nonzero value requests a safety check for image uploads.
     */
    int32_t check_image_safety;

} xmax_upload_options;

/**
 * Borrows the uploaded URL, object key, and ETag; invalid after result-handle release.
 */
typedef struct xmax_uploaded_file_info {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The URL of the successfully uploaded file.
     */
    const char* url;

    /**
     * The storage object key used to locate the uploaded object.
     */
    const char* object_key;

    /**
     * The borrowed object ETag, or NULL if absent from the service response.
     */
    const char* etag;

} xmax_uploaded_file_info;

/**
 * The encoding degradation preference under bandwidth or performance constraints.
 */
enum {

    /**
     * Lets the native encoder choose the degradation preference.
     */
    XMAX_ENCODER_AUTO = 0,
    /**
     * Prioritizes frame rate under bandwidth or performance constraints.
     */
    XMAX_ENCODER_MAINTAIN_FRAMERATE = 1,
    /**
     * Prioritizes quality under bandwidth or performance constraints.
     */
    XMAX_ENCODER_MAINTAIN_QUALITY = 2
};

/**
 * The uplink bitrate limits and quality-versus-frame-rate degradation preference.
 */
typedef struct xmax_encoding_config {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * The minimum bitrate in kbps; -1 selects the policy default and 0 omits the minimum limit.
     */
    int32_t minimum_bitrate_kbps;

    /**
     * The maximum bitrate in kbps; 0 uses the current format's policy estimate.
     */
    int32_t maximum_bitrate_kbps;

    /**
     * The encoding degradation preference, using XMAX_ENCODER_* constants.
     */
    int32_t preference;

} xmax_encoding_config;

/**
 * Independent horizontal mirroring for local preview, remote display, and publication; all disabled by
 * default.
 */
typedef struct xmax_video_mirror_config {

    /**
     * The structure size; initialize with sizeof(xmax_video_mirror_config).
     */
    uint32_t struct_size;

    /**
     * Whether to mirror local preview; accepts only 0 or 1 and leaves capture pixels unchanged.
     */
    int32_t local_preview;

    /**
     * Whether to mirror remote display; accepts only 0 or 1 and leaves decoded pixels unchanged.
     */
    int32_t remote_view;

    /**
     * Whether RTC mirrors uplink encoding; accepts only 0 or 1. Enabling sends mirrored video to the
     * service.
     */
    int32_t published_video;

} xmax_video_mirror_config;

/**
 * The adaptation setting, directional quality levels, and effective formats.
 */
typedef struct xmax_quality_status {

    /**
     * The structure size in bytes. Initialize it with sizeof for this structure.
     */
    uint32_t struct_size;

    /**
     * A nonzero value enables directional quality adaptation.
     */
    int32_t adaptive_enabled;

    /**
     * The current uplink level, in [1, 5].
     */
    int32_t uplink_level;

    /**
     * The current downlink level, in [1, 5].
     */
    int32_t downlink_level;

    /**
     * The effective uplink dimensions and frame rate.
     */
    xmax_video_format uplink;

    /**
     * The effective downlink dimensions and frame rate.
     */
    xmax_video_format downlink;

} xmax_quality_status;

/**
 * The SDK service environment, independent of the realtime generation model.
 */
typedef enum xmax_environment {

    /**
     * The China service environment.
     */
    XMAX_ENVIRONMENT_CHINA = 0,

    /**
     * The global service environment.
     */
    XMAX_ENVIRONMENT_GLOBAL = 1

} xmax_environment;

/** Camera aspect ratios resolved using the selected realtime model. */
typedef enum xmax_camera_ratio {
    /** Use the explicit video format or the model default. */
    XMAX_CAMERA_RATIO_NONE = 0,
    /** 16:9 output. */
    XMAX_CAMERA_RATIO_16_9 = 1,
    /** 9:16 output. */
    XMAX_CAMERA_RATIO_9_16 = 2,
    /** 1:1 output. */
    XMAX_CAMERA_RATIO_1_1 = 3,
    /** 3:4 output. */
    XMAX_CAMERA_RATIO_3_4 = 4,
    /** 4:3 output. */
    XMAX_CAMERA_RATIO_4_3 = 5
} xmax_camera_ratio;

/**
 * Camera encoding-resolution presets; capture may use native device dimensions.
 */
typedef enum xmax_camera_preset {

    /**
     * No camera stream or no matching preset.
     */
    XMAX_CAMERA_PRESET_NONE = 0,

    /**
     * A landscape 16:9 standard frame.
     */
    XMAX_CAMERA_PRESET_1920_1080 = 1,

    /**
     * A portrait 9:16 standard frame.
     */
    XMAX_CAMERA_PRESET_1080_1920 = 2,

    /**
     * A square standard preset.
     */
    XMAX_CAMERA_PRESET_1408_1408 = 3,

    /**
     * A portrait 3:4 standard preset.
     */
    XMAX_CAMERA_PRESET_1152_1536 = 4,

    /**
     * A landscape 4:3 standard preset.
     */
    XMAX_CAMERA_PRESET_1536_1152 = 5,

    /** A portrait 704 by 1280 Flash preset. */
    XMAX_CAMERA_PRESET_704_1280 = 6,

    /** A landscape 1280 by 704 Flash preset. */
    XMAX_CAMERA_PRESET_1280_704 = 7,

    /** A square 960 by 960 Flash preset. */
    XMAX_CAMERA_PRESET_960_960 = 8,

    /** A landscape 1024 by 768 Flash preset. */
    XMAX_CAMERA_PRESET_1024_768 = 9,

    /** A portrait 768 by 1024 Flash preset. */
    XMAX_CAMERA_PRESET_768_1024 = 10

} xmax_camera_preset;

/**
 * The reason for a realtime state change; starting a normal operation clears previous failures.
 */
typedef enum xmax_realtime_reason {

    /**
     * An explicit stop or normal resource release.
     */
    XMAX_REASON_NORMAL = 0,

    /**
     * The display orientation changed and requires reconfiguration.
     */
    XMAX_REASON_ORIENTATION_CHANGED = 1,

    /**
     * An operation or runtime failure; see associated error details.
     */
    XMAX_REASON_FAILURE = 2,

    /** No reason is associated with the current state. */
    XMAX_REASON_NONE = 3

} xmax_realtime_reason;

/**
 * Realtime model capabilities; strings reference static SDK storage and must not be released.
 */
typedef struct xmax_model_info {

    /**
     * Initialize with sizeof(xmax_model_info).
     */
    uint32_t struct_size;

    /**
     * The server-supported model identifier.
     */
    const char* identifier;

    /**
     * The model's display name.
     */
    const char* display_name;

    /**
     * Storage for up to five supported formats; only the first format_count entries are populated.
     */
    xmax_video_format supported_formats[5];

    /**
     * The valid element count in supported_formats.
     */
    uint32_t format_count;

    /**
     * The minimum area in pixels used for external media sizing and adaptive uplink encoding.
     */
    uint32_t minimum_input_pixels;

    /**
     * The maximum pixel count for local video frames.
     */
    uint32_t maximum_input_pixels;

    /**
     * The canvas dimension alignment when no fixed-size list exists.
     */
    uint32_t input_size_alignment;

    /**
     * The default frame rate, in frames per second.
     */
    uint32_t default_frame_rate;

    /**
     * The default camera output format.
     */
    xmax_video_format default_camera_format;

} xmax_model_info;

/**
 * The global client configuration; realtime controllers select their models independently.
 */
typedef struct xmax_client_options {

    /**
     * Initialize with sizeof(xmax_client_options).
     */
    uint32_t struct_size;

    /**
     * Use XMAX_ABI_VERSION.
     */
    uint32_t abi_version;

    /**
     * The UTF-8 credential copied at creation; empty permits local preparation only.
     */
    const char* api_key;

    /**
     * The service environment for general and realtime APIs.
     */
    xmax_environment environment;

    /**
     * The logging bitmask; 0 disables logging. Language follows the environment and affects all clients in
     * the process.
     */
    uint32_t logger_options;

    /**
     * The HTTP timeout in milliseconds; 0 selects 15000.
     */
    uint32_t http_timeout_ms;

} xmax_client_options;

/**
 * The model configuration for a realtime controller.
 */
typedef struct xmax_realtime_config {

    /**
     * Initialize with sizeof(xmax_realtime_config).
     */
    uint32_t struct_size;

    /**
     * The model identifier copied at creation. Use x2.2 or x2.2-flash. NULL selects the deprecated x2.1.
     */
    const char* model;

} xmax_realtime_config;

/**
 * Creation options for a realtime controller with an explicit quality-adaptation policy.
 */
typedef struct xmax_realtime_options {

    /**
     * Initialize with sizeof(xmax_realtime_options).
     */
    uint32_t struct_size;

    /**
     * Nonblank server model ID. Unknown IDs use X2.1 media capabilities locally. NULL selects X2.1.
     */
    const char* model;

    /**
     * Whether automatic quality adaptation is enabled; accepts 0 or 1. Disabled connections start at L1,
     * ignore persisted history, and still permit manual quality changes.
     */
    int32_t adaptive_quality_enabled;

    /** Optional "agora", "trtc", or "vertc". NULL uses the model default and omits provider from the request. */
    const char* provider;

} xmax_realtime_options;

/**
 * An owned remote media packet, or a callback-borrowed packet retained with xmax_media_frame_retain.
 */
typedef struct xmax_media_frame_impl* xmax_media_frame;

/**
 * A source-bound video receiver; stale bindings discard frames and errors without affecting newer sources.
 */
typedef struct xmax_external_frame_sink_impl* xmax_external_frame_sink;

/**
 * The content carried by one remote media packet.
 */
typedef enum xmax_media_type {

    /**
     * Signed, little-endian, interleaved 16-bit PCM from the result user before remote-user mixing.
     */
    XMAX_MEDIA_AUDIO = 1,

    /**
     * A decoded result video frame in its decoded pixel orientation.
     */
    XMAX_MEDIA_VIDEO = 2

} xmax_media_type;

/**
 * Rational media time in seconds, expressed as value divided by timescale. A zero timescale is unavailable.
 */
typedef struct xmax_media_time {

    /**
     * The signed count of time units.
     */
    int64_t value;

    /**
     * The positive number of units per second, or zero for an unavailable time.
     */
    int32_t timescale;

} xmax_media_time;

/**
 * Borrowed PCM bytes owned by a media packet; retain the packet to keep these bytes after a callback.
 */
typedef struct xmax_audio_frame {

    /**
     * The structure size, populated by the SDK.
     */
    uint32_t struct_size;

    /**
     * The number of samples per second in each channel.
     */
    uint32_t sample_rate;

    /**
     * The number of interleaved channels, either one or two.
     */
    uint32_t channels;

    /**
     * The number of samples in each channel in this packet.
     */
    uint32_t samples_per_channel;

    /**
     * The read-only PCM16 bytes, valid until their owning packet is released.
     */
    const uint8_t* data;

    /**
     * The PCM byte count, equal to samples_per_channel multiplied by channels and two.
     */
    size_t data_size;

} xmax_audio_frame;

/**
 * A borrowed view of one input video or remote media packet. Display mirroring does not modify pixels.
 * Local video uses the submitted input timestamp.
 * IMMEDIATE uses receiver timestamps. Recording should use a common origin for both tracks.
 * PLAYBACK uses local monotonic deadlines. Packets are due on arrival, before monitor volume.
 */
typedef struct xmax_media_frame_view {

    /**
     * Initialize with sizeof(xmax_media_frame_view).
     */
    uint32_t struct_size;

    /**
     * The populated content variant; the other variant is cleared.
     */
    xmax_media_type type;

    /**
     * The opaque nonzero identity of one media timeline. Match input and result using task_id and frame_id.
     */
    uint64_t stream_id;

    /**
     * Whether this track starts, changes format or clock, or follows discarded output. Gaps retain their
     * original timeline positions and may require a new recording segment.
     */
    int32_t is_discontinuous;

    /**
     * The first sample or video presentation time on the selected delivery clock.
     */
    xmax_media_time presentation_time;

    /**
     * The exact audio duration; video duration is unavailable when its timescale is zero.
     */
    xmax_media_time duration;

    /**
     * The PCM variant for XMAX_MEDIA_AUDIO; otherwise cleared.
     */
    xmax_audio_frame audio;

    /**
     * The read-only video variant for XMAX_MEDIA_VIDEO; otherwise cleared.
     */
    xmax_video_frame video;

    /**
     * The borrowed UTF-8 generation task ID, or NULL for audio or a frame without a task ID.
     */
    const char* task_id;

    /**
     * The borrowed zero-based input frame number in this task, or NULL when unavailable.
     * Both metadata pointers remain valid for the lifetime of the owning media packet.
     */
    const int64_t* frame_id;

} xmax_media_frame_view;

/**
 * Receives one callback-borrowed packet on the controller's serial background queue.
 *
 * @param[in] user_data The context supplied at registration.
 * @param[in] frame The packet, valid until this callback returns. Retain it to use it asynchronously; do
 * not release the callback-borrowed handle itself.
 */
typedef void(XMAX_CALL* xmax_remote_media_frame_callback)(
    void* user_data,
    xmax_media_frame frame
);

/**
 * Releases a successfully registered listener's context after its final in-flight callback completes.
 *
 * @param[in] user_data The registered context. This callback can run on any SDK or registration thread.
 */
typedef void(XMAX_CALL* xmax_listener_context_release)(
    void* user_data
);

/**
 * A local or remote media callback and its optional SDK-managed context lifetime.
 */
typedef struct xmax_remote_media_listener {

    /**
     * Initialize with sizeof(xmax_remote_media_listener).
     */
    uint32_t struct_size;

    /**
     * The non-null callback invoked in delivery order. Forward packets promptly; slow callbacks discard
     * later output when the queue reaches 256 packets or 32 MiB, including the packet in flight.
     */
    xmax_remote_media_frame_callback on_frame;

    /**
     * The context passed to on_frame and release_user_data.
     */
    void* user_data;

    /**
     * The optional context releaser. Ownership transfers only on successful registration. Without a
     * releaser, your app must keep the context alive until every in-flight callback has completed.
     */
    xmax_listener_context_release release_user_data;

} xmax_remote_media_listener;

/**
 * Result beauty strengths; enabled with all-zero strengths by default.
 */
typedef struct xmax_realtime_video_beauty_options {
    uint32_t struct_size;
    float smoothness;
    float lightening;
    float sharpness;
    float redness;
} xmax_realtime_video_beauty_options;

/**
 * The latest server-confirmed credits for the account owning the client's API key.
 */
typedef struct xmax_credit_balance {
    /**
     * Initialize with sizeof(xmax_credit_balance).
     */
    uint32_t struct_size;
    /**
     * Finite nonnegative credits, including fractional credits; valid only on success.
     */
    double current_balance;
} xmax_credit_balance;

/**
 * Returns nonzero to cancel. Must not throw; context remains caller-owned during the blocking call.
 */
typedef int32_t(XMAX_CALL* xmax_cancellation_callback)(void* user_data);

/**
 * Optional cooperative cancellation for a single request.
 */
typedef struct xmax_request_cancellation {
    uint32_t struct_size;
    xmax_cancellation_callback is_cancelled;
    void* user_data;
} xmax_request_cancellation;

/**
 * SDK error details; api_code and http_status are 0 when absent.
 */
typedef struct xmax_error_info {

    /**
     * Initialize with sizeof(xmax_error_info).
     */
    uint32_t struct_size;

    /**
     * The unified SDK error code.
     */
    xmax_result code;

    /**
     * The service error code.
     */
    int32_t api_code;

    /**
     * The HTTP response status.
     */
    int32_t http_status;

    /**
     * The redacted NUL-terminated UTF-8 error message.
     */
    char message[1024];

} xmax_error_info;

/**
 * A generation startup snapshot in milliseconds. Negative values mark unmeasured stages.
 * Session creation and RTC initialization can overlap. Total time counts the overlap once.
 * Each stage is measured once. Preview creation and idle time before generation are excluded.
 */
typedef struct xmax_realtime_timing {

    /**
     * The server session creation duration.
     */
    double session_ms;

    /**
     * The RTC adapter and engine initialization time, in milliseconds.
     */
    double rtc_initialization_ms;

    /**
     * The local media, encoding and generation preparation time, in milliseconds.
     */
    double local_stream_preparation_ms;

    /**
     * The time waiting for the RTC provider to confirm room entry.
     */
    double rtc_join_ms;

    /**
     * The time publishing local media and enabling input delivery.
     */
    double publish_ms;

    /**
     * The time spent submitting the start command through its first successful send, in milliseconds.
     */
    double start_signal_submission_ms;

    /**
     * The time from command submission to remote video subscription, in milliseconds.
     */
    double remote_stream_wait_ms;

    /**
     * The time from subscription to the first displayable result.
     */
    double first_frame_ms;

    /**
     * The elapsed startup time through media readiness or failure, negative while in progress.
     */
    double total_ms;

    /**
     * Time from start signal submission to remote publication, zero if already published.
     * Remote intervals are reported on completion and overlap the subscription and first-frame stages.
     */
    double remote_publication_wait_ms;

    /**
     * Time spent requesting a new video subscription, negative for a reused subscription.
     */
    double remote_subscription_request_ms;

    /**
     * Time from subscription or reuse to the first decoded remote video frame.
     */
    double first_decoded_frame_ms;

    /**
     * Time from the first decoded frame to a frame matching this task, negative without task confirmation.
     */
    double task_first_frame_confirmation_ms;

    /**
     * 1 for a reused remote video subscription, 0 for a new one, or -1 if unknown.
     */
    int32_t remote_subscription_reused;

} xmax_realtime_timing;

/**
 * An event with state reason and error details, consuming the legacy event queue.
 */
typedef struct xmax_event_info {

    /**
     * Initialize with sizeof(xmax_event_info).
     */
    uint32_t struct_size;

    /**
     * The underlying state, statistics, or diagnostic event.
     */
    xmax_event event;

    /**
     * The reason for a state or error event; normal for other event types.
     */
    xmax_realtime_reason reason;

    /**
     * The associated state error or error-event details.
     */
    xmax_error_info error;

    /**
     * The complete stage snapshot for XMAX_EVENT_TIMING, including intermediate updates.
     */
    xmax_realtime_timing timing;

} xmax_event_info;

/**
 * A 2D point; input uses viewport coordinates and output trajectories use normalized coordinates in [0, 1].
 */
typedef struct xmax_point {

    /**
     * The horizontal coordinate, increasing to the right.
     */
    double x;

    /**
     * The vertical coordinate, increasing downward.
     */
    double y;

} xmax_point;

/**
 * A trajectory sample whose dimensions and points use the same viewport coordinate units.
 */
typedef struct xmax_interaction_frame {

    /**
     * Initialize with sizeof(xmax_interaction_frame).
     */
    uint32_t struct_size;

    /**
     * The points in sampling order, borrowed during submission only.
     */
    const xmax_point* points;

    /**
     * The sampled point count, in [1, 256].
     */
    size_t point_count;

    /**
     * The viewport width, a finite positive value.
     */
    double viewport_width;

    /**
     * The viewport height, a finite positive value.
     */
    double viewport_height;

    /**
     * The displayed video's pixel width, matching the actual displayed frame.
     */
    uint32_t displayed_video_width;

    /**
     * The displayed video's pixel height.
     */
    uint32_t displayed_video_height;

    /**
     * The layout mode: XMAX_CONTENT_FIT or XMAX_CONTENT_FILL.
     */
    int32_t content_mode;

} xmax_interaction_frame;

/**
 * Returns the model's supported formats, pixel limits, and defaults.
 *
 * @param[in] model Use x2.2 or x2.2-flash. NULL selects x2.1. Both x2.1 and x2.1-flash are deprecated.
 * @param[in,out] info The destination structure, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_model_get_info(
    const char* model,
    xmax_model_info* info
);

/**
 * Copies the global configuration and creates a client without starting capture or a cloud session.
 *
 * @param[in] options The global configuration, including the ABI version and service environment.
 * @param[out] out_client Receives the client, or NULL on failure. Release it with xmax_client_destroy.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_client_create_with_options(
    const xmax_client_options* options,
    xmax_client* out_client
);

/**
 * Creates a realtime controller with its own model configuration.
 *
 * @param[in] client A non-null client handle.
 * @param[in] config The realtime configuration, copied during creation.
 * @param[out] out_realtime Receives the realtime handle, or NULL on failure. Release it with
 * xmax_realtime_destroy.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_with_config(
    xmax_client client,
    const xmax_realtime_config* config,
    xmax_realtime* out_realtime
);

/**
 * Reports whether the native SDK includes the requested RTC adapter.
 *
 * @param[in] provider The provider ID, "agora", "trtc", or "vertc".
 * @return One if included, zero for unavailable or unknown providers.
 */
XMAX_API int32_t XMAX_CALL xmax_rtc_provider_available(const char* provider);

/**
 * Creates a realtime controller with an initial quality-adaptation policy.
 *
 * @param[in] client A valid client handle.
 * @param[in] options The creation options, copied during this call.
 * @param[out] out_realtime Receives the controller; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note Release the controller with xmax_realtime_destroy. Existing creation functions enable adaptation.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_with_options(
    xmax_client client,
    const xmax_realtime_options* options,
    xmax_realtime* out_realtime
);

/**
 * Returns the calling thread's most recent structured error without clearing it.
 *
 * @param[in,out] info The destination structure, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_last_error_info(
    xmax_error_info* info
);

/**
 * Returns the current state, state reason, and associated error.
 *
 * @param[in] realtime The realtime handle.
 * @param[in,out] info The destination structure, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 * @note Reads the latest published state without waiting for lifecycle operations or consuming events.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_state_info(
    xmax_realtime realtime,
    xmax_event_info* info
);

/**
 * Consumes the oldest event with its state reason and error details without blocking.
 *
 * @param[in] realtime The realtime handle.
 * @param[in,out] info The destination structure, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note An empty queue returns XMAX_NO_EVENT. This shares the xmax_realtime_poll_event queue; use one
 * consumer interface.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_poll_event_info(
    xmax_realtime realtime,
    xmax_event_info* info
);

/**
 * Disconnects for the specified reason while retaining local media preview.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] reason Normal termination or orientation change.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_disconnect_with_reason(
    xmax_realtime realtime,
    xmax_realtime_reason reason
);

/**
 * Disconnects while retaining local media and publishing a caller-supplied failure as the final reason.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] code The negative SDK error code.
 * @param[in] message A NUL-terminated UTF-8 error description.
 * @param[in] api_code The service error code, or 0 if absent.
 * @param[in] http_status The HTTP status, or 0 if absent.
 *
 * @return XMAX_OK on success, or a negative error code for invalid arguments or handle.
 * @note Like xmax_realtime_disconnect, this is a no-op when no connection or related operation is active.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_disconnect_with_error(
    xmax_realtime realtime,
    xmax_result code,
    const char* message,
    int32_t api_code,
    int32_t http_status
);

/**
 * Updates an unpublished camera's encoding format while retaining preview and device selection.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] format The new model-supported format; existing bitrate and encoding preferences are retained.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This call blocks; use a worker thread. Preparation failure attempts to restore the previous format.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_update_camera_format(
    xmax_realtime realtime,
    const xmax_video_format* format
);

/** Updates the camera aspect ratio while retaining frame rate and encoder settings.
 * @param[in] realtime The realtime handle.
 * @param[in] ratio A nonzero camera ratio supported by the model.
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_update_camera_ratio(xmax_realtime realtime, xmax_camera_ratio ratio);

/**
 * Changes a ready camera's resolution while retaining its frame rate and encoding configuration.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] preset The target resolution preset; NONE is not permitted.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_update_camera_preset(
    xmax_realtime realtime,
    xmax_camera_preset preset
);

/**
 * Returns the camera's encoding format and preset, independent of network quality changes.
 *
 * @param[in] realtime The realtime handle.
 * @param[out] format Receives the format; cleared when no camera stream exists.
 * @param[out] preset Receives the preset; NONE when no camera stream exists.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_camera_format(
    xmax_realtime realtime,
    xmax_video_format* format,
    xmax_camera_preset* preset
);

/**
 * Sets the uplink level during generation without disabling subsequent network adaptation.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] level The target level, in [1, 5]; 1 provides the highest quality.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This call blocks and preserves the previous level on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_uplink_quality_level(
    xmax_realtime realtime,
    int32_t level
);

/**
 * Sets the downlink level during generation without disabling subsequent network adaptation.
 *
 * @param[in] realtime The realtime handle.
 * @param[in] level The target level, in [1, 5]; 1 provides the highest quality.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This call blocks and preserves the previous level on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_set_downlink_quality_level(
    xmax_realtime realtime,
    int32_t level
);

/**
 * Maps trajectory samples to video coordinates and asynchronously sends tracks for the current task.
 *
 * Uses the controller result-display mirror setting.
 *
 * @param[in] realtime The realtime handle with an active generation task.
 * @param[in] frame The viewport trajectory samples, copied during this call.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note Pending samples are coalesced to the latest values; aspect-fit margins are ignored. Success
 * acknowledges submission, not server processing.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_submit_interaction(
    xmax_realtime realtime,
    const xmax_interaction_frame* frame
);

/**
 * Submits a trajectory sampled from a viewport that can mirror the result video.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] frame The sampled points and actual display geometry.
 * @param[in] mirrored Whether the displayed pixels were mirrored when sampling, 0 or 1.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_submit_interaction_view(
    xmax_realtime realtime,
    const xmax_interaction_frame* frame,
    int32_t mirrored
);

/**
 * Queues a sampled gesture for the matching result stream.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] remote_revision The active result stream revision issued by this controller.
 * @param[in] frame The sized viewport geometry and borrowed trajectory points.
 * @param[in] mirrored Zero for unmirrored display or one for horizontally mirrored display.
 * @return XMAX_OK on acceptance or XMAX_INVALID_STATE when the stream or task is inactive.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_submit_stream_interaction(
    xmax_realtime realtime,
    uint64_t remote_revision,
    const xmax_interaction_frame* frame,
    int32_t mirrored
);

/**
 * Copies unexpired normalized trajectory points for custom effect rendering.
 *
 * @param[in] realtime The realtime handle.
 * @param[out] points The destination point array; may be NULL when capacity is 0.
 * @param[in] capacity The array capacity; at most 256 elements are needed.
 * @param[out] count Receives the required point count; insufficient capacity returns XMAX_BUFFER_TOO_SMALL.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_get_trajectory(
    xmax_realtime realtime,
    xmax_point* points,
    size_t capacity,
    size_t* count
);

/**
 * Renders a result frame and the default trajectory effect in an HWND.
 *
 * @param[in] realtime The realtime handle; the trajectory belongs to the sampled task.
 * @param[in] frame The frame to display, valid for this call.
 * @param[in] window A Windows HWND owned by the calling thread.
 * @param[in] content_mode The aspect-fit or aspect-fill mode, matching the trajectory sampling
 * configuration.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note Call on the HWND owner thread. Other UI frameworks can query trajectory points and draw their own
 * effects.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_render_window(
    xmax_realtime realtime,
    xmax_frame frame,
    void* window,
    int32_t content_mode
);

/**
 * Returns the SDK's semantic version.
 *
 * @return A static UTF-8 version string; do not modify or release it.
 */
XMAX_API const char* XMAX_CALL xmax_version(void);

/**
 * Returns the calling thread's most recent SDK diagnostic message.
 *
 * @return A borrowed NUL-terminated UTF-8 string; do not release it. Copy immediately to retain it.
 *
 * @note Valid until the next SDK operation on this thread. Diagnostics are isolated between threads.
 */
XMAX_API const char* XMAX_CALL xmax_last_error(void);

/**
 * Configures process-wide logging options and language shared by all clients.
 *
 * @param[in] options A bitmask combining XMAX_LOG_BUSINESS and XMAX_LOG_PERFORMANCE; XMAX_LOG_NONE disables
 * logging.
 * @param[in] language The Chinese or English language for subsequent records.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Thread-safe. Logging is disabled by default; changing the configuration clears pending records.
 */
XMAX_API xmax_result XMAX_CALL xmax_logger_configure(
    uint32_t options,
    xmax_log_language language
);

/**
 * Returns the process-wide logging configuration.
 *
 * @param[out] options A non-null destination for the enabled logging bitmask.
 * @param[out] language A non-null destination for the output language.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Thread-safe. Creating a client does not reset this configuration.
 */
XMAX_API xmax_result XMAX_CALL xmax_logger_get_config(
    uint32_t* options,
    xmax_log_language* language
);

/**
 * Acquires the oldest process-wide log record without blocking.
 *
 * @param[in,out] record A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK when data is available, XMAX_NO_EVENT when no data is pending, or a negative error code on
 * failure.
 *
 * @note Use a single consumer for the process-wide queue, which retains at most the latest 256 records.
 */
XMAX_API xmax_result XMAX_CALL xmax_logger_poll(
    xmax_log_record* record
);

/**
 * Copies the configuration and creates a client without starting a camera or cloud session.
 *
 * @param[in] config The client configuration, with struct_size and XMAX_ABI_VERSION initialized; empty
 * credentials permit local preparation.
 * @param[out] out_client A non-null destination for the client handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Release the handle with xmax_client_destroy. Input strings are copied during creation.
 */
XMAX_API xmax_result XMAX_CALL xmax_client_create(
    const xmax_client_config* config,
    xmax_client* out_client
);

/**
 * Releases the client handle and its owned resources.
 *
 * @param[in] client The handle to release; may be NULL.
 *
 * @note Finish concurrent handle use before release. Existing child controllers independently retain their
 * shared configuration.
 */
XMAX_API void XMAX_CALL xmax_client_destroy(
    xmax_client client
);

/**
 * Reports whether this SDK build includes an RTC backend.
 *
 * @param[in] client A non-null client handle.
 * @param[out] available A non-null destination receiving 1 when available, or 0 otherwise.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 */
XMAX_API xmax_result XMAX_CALL xmax_client_has_rtc(
    xmax_client client,
    int32_t* available
);

/**
 * Returns this build's capability flags and ABI version.
 *
 * @param[in] client A non-null client handle.
 * @param[in,out] capabilities A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 */
XMAX_API xmax_result XMAX_CALL
xmax_client_get_capabilities(
    xmax_client client,
    xmax_capabilities* capabilities
);

/**
 * Enumerates camera devices without starting capture or a cloud session.
 *
 * @param[in] client A non-null client handle.
 * @param[out] out_list A non-null destination for the enumeration snapshot; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Release the snapshot with xmax_camera_list_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_client_list_cameras(
    xmax_client client,
    xmax_camera_list* out_list
);

/**
 * Lists camera devices without creating a client, opening capture, or requesting permission.
 * Release the snapshot with xmax_camera_list_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_media_list_cameras(xmax_camera_list* devices);

/**
 * Lists microphone endpoints without creating a client, opening capture, or requesting permission.
 * Release the snapshot with xmax_camera_list_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_media_list_microphones(xmax_camera_list* devices);

/**
 * Returns the number of devices in a camera enumeration snapshot.
 *
 * @param[in] list The enumeration snapshot; may be NULL.
 *
 * @return The device count, or 0 for a NULL handle.
 */
XMAX_API size_t XMAX_CALL xmax_camera_list_count(
    xmax_camera_list list
);

/**
 * Returns information about a camera in the enumeration snapshot.
 *
 * @param[in] list A valid, non-null enumeration snapshot.
 * @param[in] index The zero-based device index, less than the device count.
 * @param[in,out] info A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Device strings belong to the snapshot and remain valid until it is released.
 */
XMAX_API xmax_result XMAX_CALL
xmax_camera_list_get(
    xmax_camera_list list,
    size_t index,
    xmax_camera_info* info
);

/**
 * Copies a camera's enclosure position without changing the camera information structure.
 *
 * @param[in] list The camera enumeration snapshot.
 * @param[in] index The zero-based device index within the snapshot.
 * @param[out] position The position, or unspecified when the device does not report it.
 * @return XMAX_OK on success or XMAX_INVALID_ARGUMENT if a pointer or index is invalid.
 */
XMAX_API xmax_result XMAX_CALL xmax_camera_list_get_position(
    xmax_camera_list list,
    size_t index,
    xmax_camera_position* position
);

/**
 * Releases a camera enumeration snapshot and its device strings.
 *
 * @param[in] list The snapshot to release; may be NULL.
 */
XMAX_API void XMAX_CALL xmax_camera_list_release(
    xmax_camera_list list
);

/**
 * Creates an independent realtime controller without connecting to the cloud.
 *
 * @param[in] client A non-null client handle.
 * @param[out] out_realtime A non-null destination for the realtime handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Release with xmax_realtime_destroy. The handle independently retains the client's service
 * configuration.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create(
    xmax_client client,
    xmax_realtime* out_realtime
);

/**
 * Closes and releases the realtime controller's session, RTC, and media resources.
 *
 * @param[in] realtime The realtime handle to release; may be NULL.
 *
 * @note Finish concurrent handle use before release. This call closes native resources and waits for an
 * in-flight application media callback; destruction from that callback lets it finish normally.
 */
XMAX_API void XMAX_CALL xmax_realtime_destroy(
    xmax_realtime realtime
);

/**
 * Binds an external input supplied continuously by your app.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] format The input dimensions and frame rate; see xmax_video_format for limits.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks. Use a worker thread and bind the source before starting generation.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_prepare_external(
    xmax_realtime realtime,
    const xmax_video_format* format
);

/**
 * Creates local camera media and waits for its first real frame without creating a cloud session.
 * Camera preview/publication mirroring and initial microphone selection are committed together.
 * Bind the local video output to a view; release camera resources through stop_media or close.
 * Microphone capture starts only when publishing the local stream.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] options The sized camera creation options.
 * @return XMAX_OK on success; failure rolls back local media without creating a cloud session.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_local_camera_stream(
    xmax_realtime realtime,
    const xmax_local_camera_options* options
);


/**
 * Switches the active camera while retaining the connection and restoring generation conditions.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] device_id The non-null UTF-8 identifier of an enumerated camera.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. A camera failure attempts to restore local capture.
 * If switching during generation fails, the connection is closed.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_switch_camera(
    xmax_realtime realtime,
    const char* device_id
);

/**
 * Releases local capture and input bindings while no media is published.
 *
 * @param[in] realtime A non-null realtime controller handle.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Disconnect any active connection first.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_stop_media(
    xmax_realtime realtime
);

/**
 * Creates a server session and joins RTC without starting generation.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] use_microphone Reserved for ABI compatibility. Pass zero.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks. Use a worker thread. Local media is published only at generation startup.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_connect(
    xmax_realtime realtime,
    int32_t use_microphone
);

/**
 * Starts generation with supplied or cached conditions and waits for the first result frame.
 *
 * A newer generation request cancels an unfinished one with XMAX_CANCELLED. The newer request executes
 * after the previous request's cleanup; only successful requests replace cached generation conditions.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] context Generation conditions whose strings remain valid until this call returns. NULL reuses
 * cached conditions; the first generation requires conditions.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Ready media connects first if needed; supply external frames
 * continuously from another thread.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_generate(
    xmax_realtime realtime,
    const xmax_generation_context* context
);

/**
 * Returns a state and session-identifier snapshot without consuming queued events.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in,out] state A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This query may wait for the serialized lifecycle queue.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_state(
    xmax_realtime realtime,
    xmax_event* state
);

/**
 * Returns the external input format or the camera format shared by local preview and publication.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[out] format A non-null destination for the input format.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This query may wait for the serialized lifecycle queue.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_format(
    xmax_realtime realtime,
    xmax_video_format* format
);

/**
 * Returns the remote playback volume for the current or next connection.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[out] volume A non-null destination for the volume in [0, 1].
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note The initial volume is 0. This query does not wait for connection or generation operations.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_remote_volume(
    xmax_realtime realtime,
    float* volume
);

/**
 * Configures uplink bitrate limits and encoding degradation preference.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] config The encoding configuration with struct_size initialized; -1 selects the minimum-bitrate
 * policy default, and 0 selects the estimated maximum.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. An active connection updates its native encoder.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_set_encoding(
    xmax_realtime realtime,
    const xmax_encoding_config* config
);

/**
 * Configures three independent mirror settings, retained through disconnection and reconnection.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] config A non-null mirror configuration with struct_size initialized.
 *
 * @return XMAX_OK on success; RTC update failure preserves the previous configuration and returns a negative
 * error code.
 *
 * @note Call before media preparation or after connecting. This may wait for lifecycle execution or RTC
 * updates; use a worker thread. Display settings apply to subsequently acquired frames. Native window
 * rendering handles them automatically; custom renderers read xmax_frame_get_mirrored.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_set_video_mirror(
    xmax_realtime realtime,
    const xmax_video_mirror_config* config
);

/**
 * Returns the session's retained mirror configuration.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in,out] config A non-null destination configuration with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_get_video_mirror(
    xmax_realtime realtime,
    xmax_video_mirror_config* config
);

/**
 * Enables or disables independent uplink and downlink quality adaptation.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] enabled Nonzero enables adaptation; 0 disables it. Changes reset the network observation
 * window.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_adaptive_quality(
    xmax_realtime realtime,
    int32_t enabled
);

/**
 * Returns directional quality levels and effective video formats.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in,out] quality A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This query may wait for the serialized lifecycle queue.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_get_quality(
    xmax_realtime realtime,
    xmax_quality_status* quality
);

/**
 * Connects and starts generation with initial conditions, waiting for the first result frame.
 *
 * A newer generation request cancels an unfinished one with XMAX_CANCELLED. The newer request executes
 * after the previous request's cleanup; only successful requests replace cached generation conditions.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] context Non-null generation conditions whose strings remain valid until this synchronous call
 * returns.
 * @param[in] use_microphone A nonzero value enables the microphone when publishing local media.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Prepare media first and submit external frames continuously
 * from another thread.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_start(
    xmax_realtime realtime,
    const xmax_generation_context* context,
    int32_t use_microphone
);

/**
 * Replaces the running generation task's conditions.
 *
 * A newer generation request cancels an unfinished one with XMAX_CANCELLED. The newer request executes
 * after the previous request's cleanup; only successful requests replace cached generation conditions.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] context Non-null generation conditions whose strings remain valid until this synchronous call
 * returns.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Generation must already be active.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_update(
    xmax_realtime realtime,
    const xmax_generation_context* context
);

/**
 * Disconnects the server session and RTC, clears generation conditions, and retains local preview.
 *
 * @param[in] realtime A non-null realtime controller handle.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. It also requests cancellation of in-flight lifecycle
 * operations. It is a no-op when no connection or related operation is active. Service cleanup
 * failures are logged while the requested disconnect reason is preserved.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_disconnect(
    xmax_realtime realtime
);

/**
 * Disconnects and releases local media and cached generation conditions.
 *
 * @param[in] realtime A non-null realtime controller handle.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. The handle remains valid for preparing media and starting
 * another session. Service cleanup failures are logged after local resource release begins.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_close(
    xmax_realtime realtime
);

/**
 * Reports whether your app should currently supply external video frames.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[out] requesting A non-null destination for the request flag; camera input always returns 0.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note The flag stays true while a live external source drives disconnected preview. It becomes false
 * after unbinding or source failure. This flag does not pace frames or wait for lifecycle work.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_is_requesting_frames(
    xmax_realtime realtime,
    int32_t* requesting
);

/**
 * Copies and submits an external video frame synchronously.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] frame A valid video view with struct_size initialized, matching bound dimensions and a strictly
 * increasing timestamp.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note The source pixels can be reused after return. External frames are rejected with SDK camera input;
 * disconnected external input still supports local preview.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_push_video_frame(
    xmax_realtime realtime,
    const xmax_video_frame* frame
);

/**
 * Sets the remote playback volume for the current or next connection.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in] volume A finite value in [0, 1]; 0 mutes playback.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Independent of connection and generation operations. The setting is retained before result-user
 * audio is available and applied before audio subscription starts. Creating local media retains this setting.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_volume(
    xmax_realtime realtime,
    float volume
);

/**
 * Consumes the oldest pending application event without blocking.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[in,out] out_event A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK when data is available, XMAX_NO_EVENT when no data is pending, or a negative error code on
 * failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_poll_event(
    xmax_realtime realtime,
    xmax_event* out_event
);

/**
 * Acquires the latest remote result frame without blocking.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[out] out_frame A non-null destination for the frame handle. Pixels remain valid until release; no
 * frame or failure clears the handle to NULL.
 *
 * @return XMAX_OK when data is available, XMAX_NO_EVENT when no data is pending, or a negative error code on
 * failure.
 *
 * @note Release with xmax_frame_release. New frames replace unconsumed frames.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_acquire_frame(
    xmax_realtime realtime,
    xmax_frame* out_frame
);

/**
 * Reads the current local binding revision for a stream handle.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_local_stream_revision(
    xmax_realtime realtime,
    uint64_t* revision
);

/**
 * Joins the room without publishing. Pass zero for local_revision and NULL for remote_revision.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_connect_stream(
    xmax_realtime realtime,
    uint64_t local_revision,
    uint64_t* remote_revision
);

/**
 * Starts or updates generation with a specific local stream and returns the result stream revision.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_start_generation_stream(
    xmax_realtime realtime,
    uint64_t local_revision,
    const xmax_generation_context* context,
    int32_t face_restoration,
    uint64_t* remote_revision
);

/**
 * Tests cancellation on an SDK worker. The callback must return promptly and must not throw.
 *
 * @param[in] user_data The context supplied for this operation.
 * @return Nonzero to cancel.
 */
typedef int32_t (XMAX_CALL *xmax_cancellation_fn)(
    void* user_data
);

/**
 * Joins the room without publishing, with cancellation scoped to this connection attempt.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] local_revision Zero, or an existing local revision to validate for legacy callers.
 * @param[out] remote_revision Optional legacy output. Receives zero on success.
 * @param[in] cancel An optional cooperative cancellation callback.
 * @param[in] user_data The context borrowed until this call returns.
 * @return XMAX_OK on success, XMAX_CANCELLED after cancellation cleanup, or another SDK error.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_connect_stream_cancellable(
    xmax_realtime realtime,
    uint64_t local_revision,
    uint64_t* remote_revision,
    xmax_cancellation_fn cancel,
    void* user_data
);

/**
 * Starts generation with a supplied local stream or updates an active task.
 *
 * This call blocks until startup or the update completes. A failed or cancelled condition update
 * keeps the active connection.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] local_revision A ready local stream revision, or zero to update an active task only.
 * @param[in] context The sized generation conditions, or null to reuse the last successful conditions.
 * @param[in] face_restoration Zero or one to override face restoration, or -1 to use the conditions' value.
 * @param[out] remote_revision Receives the active result stream revision on success.
 * @param[in] update_only One to require an active generation task or zero to allow startup.
 * @param[in] cancel The optional cooperative cancellation callback.
 * @param[in] user_data The application context borrowed by the callbacks until the call returns.
 * @return XMAX_OK on success, XMAX_CANCELLED on cancellation, or another negative SDK error.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_start_generation_cancellable(
    xmax_realtime realtime,
    uint64_t local_revision,
    const xmax_generation_context* context,
    int32_t face_restoration,
    uint64_t* remote_revision,
    int32_t update_only,
    xmax_cancellation_fn cancel,
    void* user_data
);

/**
 * Starts generation with a task-specific safety setting or updates the current task's conditions.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] local_revision A ready local stream revision, or zero to update an active task only.
 * @param[in] context The generation conditions, or NULL to reuse the last successful conditions.
 * @param[in] face_restoration Zero or one to override face restoration, or -1 to use the conditions' value.
 * @param[in] safety_check One to enable safety checks, zero to disable them, or -1 for the environment
 * default (enabled in China, disabled globally). Condition updates ignore this setting.
 * @param[out] remote_revision Receives the active result stream revision on success.
 * @param[in] update_only One to require an active generation task or zero to allow startup.
 * @param[in] cancel The optional cooperative cancellation callback.
 * @param[in] user_data The callback context borrowed until this call returns.
 * @return XMAX_OK on success, XMAX_CANCELLED on cancellation, or another negative SDK error.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_start_generation(
    xmax_realtime realtime,
    uint64_t local_revision,
    const xmax_generation_context* context,
    int32_t face_restoration,
    int32_t safety_check,
    uint64_t* remote_revision,
    int32_t update_only,
    xmax_cancellation_fn cancel,
    void* user_data
);

/**
 * Creates a camera binding once capture starts. A missing first frame is reported asynchronously.
 *
 * Generation can start before the preview is attached.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] options The sized camera options.
 * @param[in] encoding The sized uplink encoder overrides, or null to use the controller settings.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_local_camera_stream_with_encoding(
    xmax_realtime realtime,
    const xmax_local_camera_options* options,
    const xmax_encoding_config* encoding
);

/**
 * Updates camera dimensions, frame rate, and encoder overrides before publication.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] format The supported camera dimensions and frame rate.
 * @param[in] encoding The sized uplink encoder overrides.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_update_camera_format_with_encoding(
    xmax_realtime realtime,
    const xmax_video_format* format,
    const xmax_encoding_config* encoding
);

/**
 * Reads the controller's uplink encoder overrides.
 *
 * @param[in] realtime The realtime controller.
 * @param[in,out] encoding The destination with struct_size initialized.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_encoding(
    xmax_realtime realtime,
    xmax_encoding_config* encoding
);

/**
 * Binds an external source and applies encoder overrides to its publication format.
 *
 * Call xmax_external_frame_sink_complete_startup after installing the source callback.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] source The sized input format and audio declaration.
 * @param[in] processing_format The processing format, or null to resolve it from the source.
 * @param[out] resolved_format Receives the resolved processing format on success.
 * @param[out] sink Receives an owned source receiver; cleared on failure.
 * @param[in] encoding The optional sized encoder overrides.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_external_video_stream_with_encoding(
    xmax_realtime realtime,
    const xmax_external_media_config* source,
    const xmax_video_format* processing_format,
    xmax_video_format* resolved_format,
    xmax_external_frame_sink* sink,
    const xmax_encoding_config* encoding
);

#if defined(XMAX_BUILDING_SDK)
/**
 * Wakes an SDK preview worker without acquiring pixels or invoking application code.
 *
 * @param[in] context The registered worker context.
 */
typedef void(XMAX_CALL* xmax_preview_signal_fn)(
    void* context
);

/**
 * Registers an internal .NET preview signal or synchronously detaches it.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] revision The local stream identity, preserved across camera switches.
 * @param[in] context A unique worker context retained by the caller until detachment returns.
 * @param[in] signal A nonblocking wakeup that must not reenter the SDK, or NULL to detach.
 *
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_local_preview_signal(
    xmax_realtime realtime,
    uint64_t revision,
    void* context,
    xmax_preview_signal_fn signal
);
#endif

/**
 * Takes the latest available frame from the specified media binding.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] local One for local media or zero for the result stream.
 * @param[in] revision The stream revision issued by this controller.
 * @param[out] frame Receives an owned frame; null when no frame is available or on failure.
 * @return XMAX_OK for an owned frame, XMAX_NO_EVENT when no frame is available, or a negative SDK error.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_acquire_stream_frame(
    xmax_realtime realtime,
    int32_t local,
    uint64_t revision,
    xmax_frame* frame
);

/**
 * Takes the latest result frame and reports its content revision, even when no frame is pending.
 *
 * Clear retained result pixels when this value changes. A subsequent generation can deliver new
 * frames under the same track identity.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] track_revision The result stream revision issued by this controller.
 * @param[out] content_revision Receives the current content revision.
 * @param[out] frame Receives an owned frame, or null when no frame is available or on failure.
 * @return XMAX_OK for an owned frame, XMAX_NO_EVENT when no frame is pending, or a negative SDK error.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_acquire_result_video_frame(
    xmax_realtime realtime,
    uint64_t track_revision,
    uint64_t* content_revision,
    xmax_frame* frame
);

/**
 * Reads negotiated video track metadata for the supplied stream revision.
 *
 * @param[in] realtime The realtime controller that issued the stream revision.
 * @param[in] local One for local media or zero for the result stream.
 * @param[in] revision The stream revision issued by this controller.
 * @param[out] format Receives the negotiated format.
 * @param[in,out] encoding Optional encoder settings destination with struct_size initialized.
 * @param[out] camera Optional destination for an owned single-device snapshot, or null for non-camera tracks.
 * @return XMAX_OK on success, XMAX_NO_EVENT for a retired stream, or a negative SDK error.
 * @note Release a returned camera snapshot with xmax_camera_list_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_video_track_info(
    xmax_realtime realtime,
    int32_t local,
    uint64_t revision,
    xmax_video_format* format,
    xmax_encoding_config* encoding,
    xmax_camera_list* camera
);

/**
 * Acquires the latest local preview frame without blocking.
 *
 * @param[in] realtime A non-null realtime controller handle.
 * @param[out] out_frame A non-null destination for the frame handle. Pixels remain valid until release; no
 * frame or failure clears the handle to NULL.
 *
 * @return XMAX_OK when data is available, XMAX_NO_EVENT when no data is pending, or a negative error code on
 * failure.
 *
 * @note Release with xmax_frame_release. Acquisition does not wait for capture.
 */
XMAX_API xmax_result XMAX_CALL
xmax_realtime_acquire_local_frame(
    xmax_realtime realtime,
    xmax_frame* out_frame
);

/**
 * Returns a borrowed view of the frame's pixel layout.
 *
 * @param[in] frame A valid, non-null frame handle.
 * @param[in,out] out_view A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note The view does not retain pixels. Do not access it after releasing the frame handle.
 */
XMAX_API xmax_result XMAX_CALL xmax_frame_get_view(
    xmax_frame frame,
    xmax_video_frame* out_view
);

/**
 * Returns the horizontal display-mirror flag captured at acquisition; pixels retain capture or decode
 * orientation.
 *
 * @param[in] frame A valid, non-null frame handle.
 * @param[out] mirrored A non-null destination receiving 0 for normal display or 1 for horizontal mirroring.
 *
 * @return XMAX_OK on success; a negative error code on failure, with the output set to 0.
 *
 * @note Custom renderers apply this flag at presentation; do not republish display-mirrored pixels. SDK
 * native window rendering already handles the flag; do not mirror twice.
 */
XMAX_API xmax_result XMAX_CALL xmax_frame_get_mirrored(
    xmax_frame frame,
    int32_t* mirrored
);

/**
 * Releases the frame handle and its retained pixel storage.
 *
 * @param[in] frame The frame handle to release; may be NULL.
 */
XMAX_API void XMAX_CALL xmax_frame_release(
    xmax_frame frame
);

/**
 * Renders a video frame on the target HWND's owner thread.
 *
 * @param[in] frame A valid, non-null frame handle.
 * @param[in] hwnd The target Windows HWND cast to void*.
 * @param[in] content_mode XMAX_CONTENT_FIT for aspect fit, or XMAX_CONTENT_FILL for centered aspect fill.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Call on the HWND owner thread. Platforms without native window rendering return XMAX_UNSUPPORTED.
 */
XMAX_API xmax_result XMAX_CALL xmax_frame_render_window(
    xmax_frame frame,
    void* hwnd,
    int32_t content_mode
);

/**
 * Creates an independent storage transfer controller.
 *
 * @param[in] client A non-null client handle.
 * @param[out] out_storage A non-null destination for the storage handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Release with xmax_storage_destroy. The handle independently retains the client configuration.
 * An empty API key returns XMAX_INVALID_API_KEY.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_create(
    xmax_client client,
    xmax_storage* out_storage
);

/**
 * Releases a storage transfer controller.
 *
 * @param[in] storage The storage handle to release; may be NULL.
 *
 * @note Cancel and wait for in-flight transfers and finish concurrent handle use before release.
 */
XMAX_API void XMAX_CALL xmax_storage_destroy(
    xmax_storage storage
);

/**
 * Requests cancellation of all admitted storage transfers.
 *
 * @param[in] storage The storage handle; may be NULL.
 *
 * @note May be called from another thread; does not wait for transfer completion.
 */
XMAX_API void XMAX_CALL xmax_storage_cancel(
    xmax_storage storage
);

/**
 * Returns the state and byte progress of the most recently started transfer.
 *
 * @param[in] storage A non-null storage handle.
 * @param[in,out] progress A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Thread-safe. Total bytes are 0 when unknown.
 */
XMAX_API xmax_result XMAX_CALL
xmax_storage_get_progress(
    xmax_storage storage,
    xmax_transfer_progress* progress
);

/**
 * Uploads an encoded local image or video file.
 *
 * @param[in] storage A non-null storage handle. Each instance permits one active transfer.
 * @param[in] utf8_path A non-null UTF-8 local file path.
 * @param[in] options Optional upload settings; NULL infers filename and MIME type and disables image safety
 * checks.
 * @param[out] out_file A non-null destination for the upload result handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. File contents are streamed to storage.
 * Release results with xmax_uploaded_file_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_upload_file(
    xmax_storage storage,
    const char* utf8_path,
    const xmax_upload_options* options,
    xmax_uploaded_file* out_file
);

/**
 * Uploads encoded file bytes, not raw video pixels.
 *
 * @param[in] storage A non-null storage handle. Each instance permits one active transfer.
 * @param[in] data Non-null encoded file bytes, valid throughout this call.
 * @param[in] length The accessible byte count, greater than 0 and within the media-type limit.
 * @param[in] options The upload configuration with struct_size initialized and a filename provided.
 * @param[out] out_file A non-null destination for the upload result handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Keep input data valid until return; release results with
 * xmax_uploaded_file_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_upload_data(
    xmax_storage storage,
    const uint8_t* data,
    size_t length,
    const xmax_upload_options* options,
    xmax_uploaded_file* out_file
);

/**
 * Downloads HTTPS content to a local file that does not yet exist.
 *
 * @param[in] storage A non-null storage handle. Each instance permits one active transfer.
 * @param[in] url A non-null absolute HTTPS URL; redirects are not accepted.
 * @param[in] utf8_destination A non-null UTF-8 destination path; an existing file causes failure.
 * @param[out] byte_count A non-null destination for the completed file's byte count.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Downloads are limited to 256 MiB; the destination becomes
 * visible only on success.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_download(
    xmax_storage storage,
    const char* url,
    const char* utf8_destination,
    uint64_t* byte_count
);

/**
 * Reports byte progress for one synchronous storage operation on its calling thread.
 *
 * The callback must return promptly and must not throw.
 *
 * @param[in] user_data The context supplied for this transfer.
 * @param[in] completed The number of transferred bytes.
 * @param[in] total The total byte count, or zero if unknown.
 */
typedef void (XMAX_CALL *xmax_storage_progress_fn)(
    void* user_data,
    uint64_t completed,
    uint64_t total
);

/**
 * The accepted media categories for typed storage uploads.
 */
enum {

    /**
     * An image uploaded unchanged, with its MIME type detected from the image header.
     */
    XMAX_STORAGE_MEDIA_IMAGE = 1,

    /**
     * A video.
     */
    XMAX_STORAGE_MEDIA_VIDEO = 2,

    /** Resize to at most 2,073,600 pixels and encode as JPEG at quality 90 before upload. */
    XMAX_STORAGE_MEDIA_IMAGE_JPEG = 3
};

/**
 * Uploads a local image or video from exactly one source.
 *
 * This call blocks. Typed transfers can overlap on one controller. Release a successful result with
 * xmax_uploaded_file_release.
 *
 * @param[in] storage The storage transfer controller.
 * @param[in] path A UTF-8 file path, or null when uploading bytes.
 * @param[in] data Borrowed encoded bytes, or null when uploading a file.
 * @param[in] length The byte count, or zero when uploading a file.
 * @param[in] options Sized settings. Only the image safety flag is used. Video types are detected from the input header.
 * @param[in] media_kind The expected media category, image or video.
 * @param[out] out Receives an owned upload result; cleared on failure.
 * @param[in] progress The optional byte progress callback.
 * @param[in] cancel The optional cooperative cancellation callback.
 * @param[in] user_data The application context borrowed by the callbacks until the call returns.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_upload_media(
    xmax_storage storage,
    const char* path,
    const uint8_t* data,
    size_t length,
    const xmax_upload_options* options,
    int32_t media_kind,
    xmax_uploaded_file* out,
    xmax_storage_progress_fn progress,
    xmax_cancellation_fn cancel,
    void* user_data
);

/**
 * Downloads HTTP or HTTPS content and replaces an existing file only after a successful transfer.
 *
 * The transfer is staged beside the destination. A failed or cancelled transfer leaves an
 * existing destination file intact. Typed transfers can overlap on one controller.
 *
 * @param[in] storage The storage transfer controller.
 * @param[in] url The absolute HTTP or HTTPS source URL.
 * @param[in] destination The UTF-8 file path; it must not name a directory.
 * @param[out] bytes Receives the completed byte count; zero on failure.
 * @param[in] progress The optional byte progress callback.
 * @param[in] cancel The optional cooperative cancellation callback.
 * @param[in] user_data The application context borrowed by the callbacks until the call returns.
 * @return XMAX_OK on success or a negative SDK error code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_storage_download_with_progress(
    xmax_storage storage,
    const char* url,
    const char* destination,
    uint64_t* bytes,
    xmax_storage_progress_fn progress,
    xmax_cancellation_fn cancel,
    void* user_data
);

/**
 * Returns borrowed metadata from an upload result.
 *
 * @param[in] file A non-null upload result handle.
 * @param[in,out] info A non-null destination structure with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note Strings remain valid until the upload result is released; a missing ETag has a NULL pointer.
 */
XMAX_API xmax_result XMAX_CALL
xmax_uploaded_file_get_info(
    xmax_uploaded_file file,
    xmax_uploaded_file_info* info
);

/**
 * Releases an upload result and its metadata strings.
 *
 * @param[in] file The result handle to release; may be NULL.
 */
XMAX_API void XMAX_CALL xmax_uploaded_file_release(
    xmax_uploaded_file file
);

/** Queries GET /balance using the client's API key and general service environment.
 * Each invocation requests the current server balance. No realtime session, capture or cached balance
 * is involved; the application owns refresh scheduling and insufficient-credit policy.
 *
 * @param[in] client The valid client; keep it alive until the call returns.
 * @param[out] balance Sized destination, written only on success. Never treat an error as zero credits.
 * @param[in] cancellation Optional sized cancellation callback; NULL disables cancellation.
 * @return XMAX_OK or a negative result. Service and transport details use xmax_last_error_info.
 * @note This call blocks. Use a worker thread. Cancellation is cooperative and may wait for an active
 * native HTTP phase to return within the configured timeout. Callback/context are borrowed only during this call.
 */
XMAX_API xmax_result XMAX_CALL xmax_client_get_credit_balance(
    xmax_client client,
    xmax_credit_balance* balance,
    const xmax_request_cancellation* cancellation
);

/**
 * Performs an authenticated JSON request under the model's API root.
 *
 * @param[in] client A non-null client handle.
 * @param[in] method The HTTP method: GET, POST, PUT, or DELETE.
 * @param[in] path A relative API path; absolute URLs to other hosts are not permitted.
 * @param[in] body An optional UTF-8 JSON body; NULL omits the body.
 * @param[out] out_json A non-null destination for the response data payload as a JSON string handle.
 *
 * @return XMAX_OK on success, or a negative error code on failure. Use xmax_last_error for details.
 *
 * @note This call blocks; use a worker thread. Release the text with xmax_string_release; the full response
 * envelope is not returned.
 */
XMAX_API xmax_result XMAX_CALL xmax_client_request_json(
    xmax_client client,
    const char* method,
    const char* path,
    const char* body,
    xmax_string* out_json
);

/**
 * Returns borrowed UTF-8 content from an SDK string.
 *
 * @param[in] string The SDK string handle; may be NULL.
 *
 * @return Borrowed NUL-terminated text, or NULL for an empty handle; do not modify or release it.
 *
 * @note The text remains valid until its string handle is released.
 */
XMAX_API const char* XMAX_CALL xmax_string_data(
    xmax_string string
);

/**
 * Releases an SDK string and its text storage.
 *
 * @param[in] string The string handle to release; may be NULL.
 */
XMAX_API void XMAX_CALL xmax_string_release(
    xmax_string string
);

/**
 * Observes local generation video submitted to RTC on an independent serial worker.
 *
 * @param[in] realtime A valid realtime controller.
 * @param[in] listener The copied callback configuration, or NULL to discard pending frames and unregister.
 *
 * @return XMAX_OK on success, or a negative error code if registration fails.
 *
 * @note The input callback supplies BGRA video with the IDs sent to RTC. It excludes preview-only
 * frames and audio. TRTC skips this callback when it rejects the frame's SEI. TRTC result frames
 * have no IDs. Ownership and queue limits follow xmax_realtime_set_remote_media_frame_listener.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_local_media_frame_listener(
    xmax_realtime realtime,
    const xmax_remote_media_listener* listener
);

/**
 * Sets serialized remote PCM and generated video delivery after beauty, without changing playback volume or subscriptions.
 *
 * @param[in] realtime A valid realtime controller.
 * @param[in] listener The listener configuration, copied on success; NULL clears it and queued output.
 *
 * @return XMAX_OK on success, or a negative error code if listener registration fails.
 *
 * @note This call may wait for active lifecycle work; use a worker thread. Register before generation or
 * replace while connected. Callbacks use a dedicated background worker
 * and may call SDK methods. An in-flight callback may finish after replacement or removal. Context ownership
 * transfers only on successful registration; release_user_data runs after its final in-flight callback.
 * Retaining packets in your app does not count toward the SDK's 256-packet / 32-MiB queue limit.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_media_frame_listener(
    xmax_realtime realtime,
    const xmax_remote_media_listener* listener
);

/** Each mode owns one independent bounded background callback queue. */
typedef enum xmax_media_frame_delivery {
    XMAX_MEDIA_DELIVERY_IMMEDIATE = 0, /**< Receiver timeline, before playback scheduling. */
    XMAX_MEDIA_DELIVERY_PLAYBACK = 1   /**< Due video and pre-volume stereo PCM on the host clock. */
} xmax_media_frame_delivery;

/**
 * Replaces just the selected listener. NULL discards that mode's pending packets.
 * The original setter selects IMMEDIATE. The same lifetime and callback ownership rules apply.
 * PLAYBACK uses the preview's frame selection and monitoring samples even while muted.
 * Consume packets directly without a second presentation timer. Slow callbacks can lose frames.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_media_frame_listener_for_delivery(
    xmax_realtime realtime, xmax_media_frame_delivery delivery, const xmax_remote_media_listener* listener
);

/** Signed adjustment shared by remote preview, monitoring and PLAYBACK. Clamped to +/-5000 ms.
 * Positive delays audio. Negative delays video when audio is present. */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_playback_offset(xmax_realtime realtime, int32_t milliseconds);

/** HTTP session heartbeat send attempt. The UTF-8 session ID is borrowed for the call. */
typedef void(XMAX_CALL* xmax_heartbeat_callback)(void* user_data, const char* session_id);

/** Registration for session heartbeat send attempts. Set struct_size to sizeof(xmax_heartbeat_listener). */
typedef struct xmax_heartbeat_listener {
    uint32_t struct_size;
    xmax_heartbeat_callback on_heartbeat;
    void* user_data;
    xmax_listener_context_release release_user_data;
} xmax_heartbeat_listener;

/** Registers one HTTP session heartbeat observer. NULL unregisters it. Full close clears it.
 * Invoked on the sending worker immediately before each native HTTP send attempt, including the first.
 * Return promptly and dispatch blocking SDK operations to another thread. RTC room keepalives are separate.
 * The context is adopted on success and released after the last in-flight callback returns.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_heartbeat_listener(
    xmax_realtime realtime, const xmax_heartbeat_listener* listener);

/** Runtime beauty failure after fallback; error is borrowed during the callback.
 * Dispatch blocking SDK work elsewhere; callbacks must not synchronously close or configure the controller.
 */
typedef void(XMAX_CALL* xmax_video_beauty_error_callback)(void* user_data, const xmax_error_info* error);
typedef struct xmax_video_beauty_error_listener {
    uint32_t struct_size;
    xmax_video_beauty_error_callback on_error;
    void* user_data;
    xmax_listener_context_release release_user_data;
} xmax_video_beauty_error_listener;

/** Configures result beauty once before preview and media delivery; NULL disables and releases the helper.
 * Strengths must be finite in [0,1]. Default is enabled with four zero strengths. Can be configured before
 * connecting or during generation on a worker thread. Reconnection retains options; full close restores
 * defaults. Input/publication are unchanged. Configuration failures return here; later frame failures
 * disable only beauty and notify the separate listener. Generation continues with original pixels.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_video_beauty(
    xmax_realtime realtime, const xmax_realtime_video_beauty_options* options);

/** Registers recoverable beauty failures; NULL clears. Full close also clears this listener.
 * Context ownership transfers only on success; release_user_data runs after its final in-flight callback.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_remote_video_beauty_error_listener(
    xmax_realtime realtime, const xmax_video_beauty_error_listener* listener);

/**
 * Retains a callback-borrowed or owned packet without copying its media bytes.
 *
 * @param[in] frame The valid packet to retain.
 * @param[out] out_frame Receives a new owned handle; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note Release the returned handle with xmax_media_frame_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_media_frame_retain(
    xmax_media_frame frame,
    xmax_media_frame* out_frame
);

/**
 * Returns a borrowed view of one owned or callback-borrowed audio/video packet.
 *
 * @param[in] frame The packet whose media remains retained throughout view use.
 * @param[in,out] view The destination structure, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note Pixel and PCM pointers remain valid only while their owning packet remains retained. Do not modify
 * them, release them separately, or infer that one packet contains a synchronized audio/video pair.
 */
XMAX_API xmax_result XMAX_CALL xmax_media_frame_get_view(
    xmax_media_frame frame,
    xmax_media_frame_view* view
);

/**
 * Releases a retained packet and its media when its last owner is released.
 *
 * @param[in] frame An owned packet handle or NULL; never pass the callback-borrowed handle itself.
 */
XMAX_API void XMAX_CALL xmax_media_frame_release(
    xmax_media_frame frame
);

/**
 * Binds external input and returns a receiver scoped to this source's lifetime.
 *
 * @param[in] realtime An idle or media-ready controller, or a connected controller with no local source.
 * @param[in] format The external input's exact dimensions and frame rate, copied during this call.
 * @param[out] out_sink Receives an owned source receiver; cleared to NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This call blocks; use a worker thread. Binding does not wait for a frame or preview. Source capture,
 * permissions, and pacing remain your
 * app's responsibility. Supply frames while startup is waiting for its first result. Replaced bindings
 * silently discard subsequent frames and errors. Release the receiver with xmax_external_frame_sink_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_bind_external_video(
    xmax_realtime realtime,
    const xmax_video_format* format,
    xmax_external_frame_sink* out_sink
);

/**
 * Returns the input format retained when this source receiver was created.
 *
 * @param[in] sink A valid source receiver.
 * @param[out] format Receives the required input dimensions and frame rate, even after unbinding.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 */
XMAX_API xmax_result XMAX_CALL
xmax_external_frame_sink_get_format(
    xmax_external_frame_sink sink,
    xmax_video_format* format
);

/**
 * Reports whether the current source binding accepts preview and publication frames.
 *
 * @param[in] sink A valid source receiver.
 * @param[out] requesting Receives 1 for a live binding, including while disconnected, or 0 after failure or unbinding.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This is a demand signal, not a frame-rate limiter. The receiver does not retain the controller between calls.
 */
XMAX_API xmax_result XMAX_CALL
xmax_external_frame_sink_is_requesting_frames(
    xmax_external_frame_sink sink,
    int32_t* requesting
);

/**
 * Copies and submits a source-bound video frame without scaling, rotation, or pixel mirroring.
 *
 * @param[in] sink The receiver returned when this source was bound.
 * @param[in] frame The borrowed BGRA, NV12, or I420 pixels matching the bound format. Negative, duplicate, or
 * decreasing monotonic microsecond timestamps are ignored. Pixels can be reused after return but must
 * not be changed concurrently.
 *
 * @return XMAX_OK for submitted or ignored frames, including invalid media reported asynchronously.
 * An invalid receiver or null frame pointer returns a negative API error.
 * Invalid media on the current binding schedules cleanup with XMAX_MEDIA_ERROR.
 */
XMAX_API xmax_result XMAX_CALL
xmax_external_frame_sink_push_video_frame(
    xmax_external_frame_sink sink,
    const xmax_video_frame* frame
);

/**
 * Reports an unrecoverable source failure and schedules cleanup of its media and realtime connection.
 *
 * @param[in] sink The receiver whose capture or processing chain failed; stale errors are ignored.
 * @param[in] error The copied failure details with struct_size initialized and a negative code. message
 * must contain NUL-terminated UTF-8; service and HTTP codes are retained when present.
 *
 * @return XMAX_OK when the report is accepted or stale, or a negative error code for invalid arguments.
 *
 * @note This call does not wait for cleanup. Observe the failure and idle state through event polling.
 * Reports are delivered as XMAX_MEDIA_ERROR. Duplicate reports for the same binding are ignored.
 * Your app retains ownership of its capture resources.
 */
XMAX_API xmax_result XMAX_CALL
xmax_external_frame_sink_report_error(
    xmax_external_frame_sink sink,
    const xmax_error_info* error
);

/**
 * Releases a source receiver without stopping caller-owned capture or unbinding the controller's source.
 *
 * @param[in] sink The receiver handle to release, or NULL.
 */
XMAX_API void XMAX_CALL xmax_external_frame_sink_release(
    xmax_external_frame_sink sink
);

#pragma pack(pop)
#if defined(__cplusplus)
static_assert(
    sizeof(xmax_state) == 4 && sizeof(xmax_pixel_format) == 4 && sizeof(xmax_event_type) == 4,
    "XmaxSDK requires 32-bit C enums; disable short-enum compiler flags"
);
#else
typedef char xmax_require_32bit_enums
    [(sizeof(xmax_state) == 4 && sizeof(xmax_pixel_format) == 4 && sizeof(xmax_event_type) == 4) ? 1 : -1];
#endif

/**
 * Binds caller-owned video with optional PCM and returns a source-scoped receiver.
 *
 * @param[in] realtime An idle or media-ready controller, or a connected controller with no local source.
 * @param[in] config The fixed source declaration; has_audio disables microphone capture for this source.
 * @param[out] out_sink Receives an owned receiver, or NULL on failure.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note This call blocks; use a worker thread. Capture, permissions, and pacing remain your app's responsibility.
 * Frames remain accepted for preview while disconnected. Release the receiver with xmax_external_frame_sink_release.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_bind_external_media(
    xmax_realtime realtime,
    const xmax_external_media_config* config,
    xmax_external_frame_sink* out_sink
);

/**
 * Prepares an external video stream before publication and returns a source-scoped receiver.
 * Install frame delivery and call xmax_external_frame_sink_complete_startup to publish READY.
 * The receiver can accept frames while the controller is preparing.
 *
 * @param[in] realtime The realtime controller with no local stream bound.
 * @param[in] source The source dimensions, frame rate and optional PCM declaration.
 * @param[in] processing_format Optional processing target. NULL uses the source format.
 * @param[out] resolved_format Receives the processing format aligned to the model area limits.
 * @param[out] out_sink Receives the receiver for frames at the original source dimensions.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_external_video_stream(
    xmax_realtime realtime,
    const xmax_external_media_config* source,
    const xmax_video_format* processing_format,
    xmax_video_format* resolved_format,
    xmax_external_frame_sink* out_sink
);

/**
 * Marks the prepared source ready after frame delivery has been installed.
 *
 * @param[in] sink The receiver returned by xmax_realtime_create_external_video_stream.
 */
XMAX_API xmax_result XMAX_CALL xmax_external_frame_sink_complete_startup(
    xmax_external_frame_sink sink
);

/**
 * Returns once capture starts. An attached preview and a usable camera frame publish READY.
 * A missing first frame is reported asynchronously.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_local_camera_preview_stream(
    xmax_realtime realtime,
    const xmax_local_camera_options* options
);

/**
 * Signals that the camera preview track is being consumed.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_complete_camera_preview(
    xmax_realtime realtime,
    uint64_t revision
);

/**
 * Lists camera endpoints without starting capture.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_list_cameras(
    xmax_realtime realtime,
    xmax_camera_list* devices
);

/**
 * Resolves local media for a camera (camera = 1) or external source (camera = 0).
 */
XMAX_API xmax_result XMAX_CALL xmax_resolve_media_format(
    const char* model,
    const xmax_video_format* source,
    int32_t camera,
    xmax_video_format* resolved
);

/**
 * Resolves the model's generation canvas from the local media format.
 */
XMAX_API xmax_result XMAX_CALL xmax_resolve_generation_format(
    const char* model,
    const xmax_video_format* source,
    xmax_video_format* resolved
);

/**
 * Resolves a target video format within the supplied downlink bounds.
 */
XMAX_API xmax_result XMAX_CALL xmax_resolve_downlink_format(
    const xmax_video_format* source,
    double maximum_width,
    double maximum_height,
    xmax_video_format* resolved
);

/** Resolves integer-pixel input dimensions for a camera (1) or other media (0). */
XMAX_API xmax_result XMAX_CALL xmax_resolve_media_size(
    const char* model,
    const xmax_media_size* source,
    int32_t camera,
    xmax_media_size* resolved
);

/** Selects the model canvas closest to the aspect ratio of positive, finite dimensions. */
XMAX_API xmax_result XMAX_CALL xmax_resolve_generation_size(
    const char* model,
    const xmax_media_size* source,
    xmax_media_size* resolved
);

/** Fits integer-pixel source dimensions within positive, finite bounds. */
XMAX_API xmax_result XMAX_CALL xmax_resolve_target_size(
    const xmax_media_size* source,
    const xmax_media_size* maximum,
    xmax_media_size* resolved
);

/**
 * Lists Windows microphone endpoints without opening a capture stream.
 * The returned device list uses the camera-list accessors and release function.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_list_microphones(
    xmax_realtime realtime,
    xmax_camera_list* devices
);

/**
 * Selects a physical or virtual recording endpoint for the camera stream.
 * NULL follows the system default. This does not restart video generation.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_switch_microphone(
    xmax_realtime realtime,
    const char* device_id
);

/**
 * Enables or disables physical microphone capture and RTC publication for the camera stream.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_set_microphone_enabled(
    xmax_realtime realtime,
    int32_t enabled
);

/**
 * Returns the camera stream's microphone intent, or zero when there is no camera stream.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_microphone_enabled(
    xmax_realtime realtime,
    int32_t* enabled
);

/**
 * Stops camera capture while no media is published. External input is unaffected.
 *
 * @param[in] realtime The realtime controller with no active publication.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_stop_local_camera_stream(
    xmax_realtime realtime
);

/**
 * Stops external input while no media is published. Camera input is unaffected.
 *
 * @param[in] realtime The realtime controller with no active publication.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_stop_external_video_stream(
    xmax_realtime realtime
);

/**
 * Copies, converts, and uploads source-bound PCM without playing it locally.
 *
 * @param[in] sink The source receiver created with has_audio enabled; stale receivers ignore input.
 * @param[in] frame Borrowed interleaved or planar PCM with a timestamp on the video timeline, copied before return.
 *
 * @return XMAX_OK for submitted or ignored buffers, including invalid media reported asynchronously.
 * An invalid receiver or null frame pointer returns a negative API error.
 *
 * @note PCM is converted to 48 kHz mono PCM16 in 10 ms packets and uploaded only while published.
 * No audio is queued for a future connection. A gap starts a new segment; overlapping or negative
 * timestamps are ignored. Format changes fail the binding. Audio submitted without opting in is ignored.
 * Use one serial source queue for audio submissions; do not release sink concurrently with a call.
 */
XMAX_API xmax_result XMAX_CALL xmax_external_frame_sink_push_audio_frame(
    xmax_external_frame_sink sink,
    const xmax_external_audio_frame* frame
);

/**
 * Returns the latest directional video statistics independently of event-queue consumption.
 *
 * @param[in] realtime The realtime controller.
 * @param[in] direction The transport direction: 0 for uplink or 1 for downlink.
 * @param[in,out] statistics The snapshot destination, with struct_size initialized.
 *
 * @return XMAX_OK on success, or a negative error code on failure.
 *
 * @note A snapshot with available = 0 has no current stream. Reads do not wait for lifecycle work.
 * Poll after video statistics events; disconnect clears both directions.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_get_video_statistics(
    xmax_realtime realtime,
    int32_t direction,
    xmax_video_statistics* statistics
);

/** Camera options matching the Web creation contract. Legacy option layouts remain unchanged. */
typedef struct xmax_camera_stream_options {
    /** Initialize with sizeof(xmax_camera_stream_options). */
    uint32_t struct_size;
    /** Optional UTF-8 device ID. Otherwise select by camera_position. */
    const char* device_id;
    /** Front/back preference, or unspecified for the system default. */
    int32_t camera_position;
    /** Output dimensions after rotation; all zeros uses camera_ratio or the model default. */
    xmax_video_format video_format;
    /** Model-specific output ratio. Leave video_format zero when selecting a ratio. */
    xmax_camera_ratio camera_ratio;
    /** Reserved for ABI compatibility. Must be zero. */
    uint32_t reserved;
    /** Reserved for ABI compatibility. Must be zero. */
    uint64_t reserved2;
    /** Clockwise rotation: 0, 90, 180, or 270. */
    int32_t rotation;
    /** -1 selects automatic front/default-device mirroring; 0/1 is an explicit override. */
    int32_t mirror;
    /** One of xmax_microphone_kind, disabled by default. */
    int32_t microphone;
    /** Recording endpoint ID required only for device selection. */
    const char* microphone_device_id;
    /**
     * Finite, non-negative warmup in milliseconds from the later of camera setup and connection startup.
     * Room entry can proceed during warmup. Local audio and video frames wait until it ends.
     */
    double warmup_ms;
    /** Optional encoder overrides; set struct_size to zero for defaults. */
    xmax_encoding_config encoding;
} xmax_camera_stream_options;

/**
 * Starts local video playback for preview.
 *
 * Blocks until the first frame is decoded or preparation fails. XmaxSDK derives the output format from
 * the file and the selected model. Preview starts playback without requiring a cloud session.
 * Generation publishes from the current position. Disconnecting retains playback.
 * Close the controller to release the file before replacing it.
 *
 * @param[in] realtime The realtime controller with no local stream bound.
 * @param[in] file A nonempty UTF-8 path to a local file. The path string is borrowed for this call.
 * @param[in] loop Pass 1 to repeat the video or 0 to hold the last frame at the end.
 * @param[in] include_audio Pass 1 to publish file audio or silence if absent, or 0 for video only.
 * @return XMAX_OK when the preview is ready, XMAX_INVALID_STATE if the controller is busy,
 *     XMAX_INVALID_ARGUMENT for an invalid path argument or flag, or another negative code on failure.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_local_video_stream(
    xmax_realtime realtime,
    const char* file,
    int32_t loop,
    int32_t include_audio
);

/**
 * Starts camera capture without a cloud session. Bind the returned local track to a preview for
 * first-frame readiness. Capture follows the output target before rotation. Pixels are
 * center-cropped, rotated, then mirrored in output orientation. Remote playback volume is retained.
 *
 * @param realtime The realtime controller.
 * @param options Sized options; use front preference and mirror = -1 for Web defaults.
 * @return XMAX_OK, or a negative result without replacing active local media for invalid arguments.
 */
XMAX_API xmax_result XMAX_CALL xmax_realtime_create_local_camera_stream_with_options(
    xmax_realtime realtime, const xmax_camera_stream_options* options);

#ifdef __cplusplus
}
#endif
#endif
