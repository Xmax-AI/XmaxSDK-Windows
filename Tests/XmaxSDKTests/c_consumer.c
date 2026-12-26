//
//  c_consumer.c
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#pragma pack(push, 1)
#include <xmax/xmax.h>
struct caller_packed {
    char tag;
    uint64_t value;
};
#pragma pack(pop)
typedef char packing_restored[offsetof(struct caller_packed, value) == 1 ? 1 : -1];
#if UINTPTR_MAX == UINT64_MAX
typedef char original_client_layout[sizeof(xmax_client_config) == 32 ? 1 : -1];
typedef char original_frame_layout[sizeof(xmax_video_frame) == 96 ? 1 : -1];
typedef char original_context_layout[sizeof(xmax_generation_context) == 32 ? 1 : -1];
typedef char original_event_layout[sizeof(xmax_event) == 856 ? 1 : -1];
typedef char original_event_info_prefix[offsetof(xmax_event_info, timing) == 1912 ? 1 : -1];
typedef char stage_event_info_prefix[
    offsetof(xmax_event_info, timing) + offsetof(xmax_realtime_timing, remote_publication_wait_ms) == 1984 ? 1 : -1
];
typedef char original_realtime_config_layout[sizeof(xmax_realtime_config) == 16 ? 1 : -1];
typedef char media_time_layout[sizeof(xmax_media_time) == 16 ? 1 : -1];
typedef char audio_frame_layout[sizeof(xmax_audio_frame) == 32 ? 1 : -1];
typedef char media_view_layout[sizeof(xmax_media_frame_view) == 200 ? 1 : -1];
typedef char media_task_offset[offsetof(xmax_media_frame_view, task_id) == 184 ? 1 : -1];
typedef char media_id_offset[offsetof(xmax_media_frame_view, frame_id) == 192 ? 1 : -1];
typedef char media_pcm_offset[offsetof(xmax_media_frame_view, audio) == 56 ? 1 : -1];
typedef char media_video_offset[offsetof(xmax_media_frame_view, video) == 88 ? 1 : -1];
#endif
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "C ABI failure at line %d: %s\n", __LINE__, #expr);                              \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static void XMAX_CALL offline_media_callback(void* user_data, xmax_media_frame frame) {
    (void)user_data;
    (void)frame;
}
static void XMAX_CALL release_offline_context(void* user_data) {
    ++*(int*)user_data;
}
int main(void) {
    uint32_t log_options = 99;
    xmax_log_language log_language = XMAX_LOG_ENGLISH;
    CHECK(xmax_logger_get_config(&log_options, &log_language) == XMAX_OK && log_options == XMAX_LOG_NONE);
    CHECK(sizeof(xmax_log_record) == 4160);
    CHECK(xmax_logger_configure(XMAX_LOG_ALL, XMAX_LOG_ENGLISH) == XMAX_OK);
    CHECK(xmax_logger_configure(8, XMAX_LOG_ENGLISH) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_logger_get_config(NULL, &log_language) == XMAX_INVALID_ARGUMENT);
    xmax_client client = NULL;
    xmax_realtime realtime = NULL;
    xmax_client_config c = {0};
    c.struct_size = sizeof(c);
    c.abi_version = 1;
    c.api_key = "\xe2\x80\x8b\xe3\x80\x80"; /* Foundation whitespace is normalized before key validation. */
    CHECK(xmax_client_create(&c, &client) == XMAX_INVALID_ARGUMENT && client == NULL);
    c.abi_version = XMAX_ABI_VERSION;
    CHECK(xmax_client_create(&c, &client) == XMAX_OK);
    struct {
        xmax_capabilities caps;
        uint64_t canary;
    } extended = {{0}, UINT64_C(0x123456789abcdef0)};
    extended.caps.struct_size = sizeof(extended);
    CHECK(xmax_client_get_capabilities(client, &extended.caps) == XMAX_OK);
    CHECK(extended.caps.abi_version == XMAX_ABI_VERSION && (extended.caps.flags & XMAX_CAP_STORAGE));
    CHECK(!!(extended.caps.flags & XMAX_CAP_EXTERNAL_AUDIO_INPUT) == !!(extended.caps.flags & XMAX_CAP_RTC));
    CHECK(extended.canary == UINT64_C(0x123456789abcdef0));
    xmax_storage storage = NULL;
    CHECK(xmax_storage_create(client, &storage) == XMAX_INVALID_API_KEY && storage == NULL);
    xmax_client storage_client = NULL;
    xmax_client_config storage_config = c;
    storage_config.api_key = "offline-test";
    CHECK(xmax_client_create(&storage_config, &storage_client) == XMAX_OK);
    CHECK(xmax_storage_create(storage_client, &storage) == XMAX_OK);
    xmax_client_destroy(storage_client);
    CHECK(xmax_realtime_create(client, &realtime) == XMAX_OK);
    xmax_video_mirror_config mirror = {sizeof(mirror), 0, 0, 0};
    CHECK(sizeof(mirror) == 16);
    CHECK(xmax_realtime_get_video_mirror(realtime, &mirror) == XMAX_OK && !mirror.local_preview);
    mirror.local_preview = mirror.remote_view = 1;
    CHECK(xmax_realtime_set_video_mirror(realtime, &mirror) == XMAX_OK);
    mirror.published_video = 2;
    CHECK(xmax_realtime_set_video_mirror(realtime, &mirror) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_realtime_get_video_mirror(realtime, &mirror) == XMAX_OK && !mirror.published_video);
    CHECK(xmax_realtime_set_video_mirror(realtime, NULL) == XMAX_INVALID_ARGUMENT);
    mirror.struct_size = 1;
    CHECK(xmax_realtime_get_video_mirror(realtime, &mirror) == XMAX_INVALID_ARGUMENT);
    /* New creation options and source-bound failures work through the shared-library C boundary. */
    xmax_realtime configured = NULL;
    /* The ABI v2 prefix may be supplied by a caller built before provider selection. */
    xmax_realtime_options realtime_options = {offsetof(xmax_realtime_options, provider), "x2.1", 0, "ignored"};
    CHECK(xmax_realtime_create_with_options(client, &realtime_options, &configured) == XMAX_OK);
    xmax_realtime_destroy(configured);
    realtime_options.struct_size = sizeof(realtime_options);
    CHECK(xmax_realtime_create_with_options(client, &realtime_options, &configured) == XMAX_INVALID_ARGUMENT);
    CHECK(!configured && !xmax_rtc_provider_available("unknown") && !xmax_rtc_provider_available(NULL));
    const char* providers[] = {"agora", "trtc", "vertc"};
    for (int index = 0; index < 3; ++index) {
        realtime_options.provider = providers[index];
        const int available = xmax_rtc_provider_available(providers[index]);
        CHECK(xmax_realtime_create_with_options(client, &realtime_options, &configured) ==
              (available ? XMAX_OK : XMAX_UNSUPPORTED));
        if (configured) xmax_realtime_destroy(configured);
    }
    realtime_options.provider = NULL;
    CHECK(xmax_realtime_create_with_options(client, &realtime_options, &configured) == XMAX_OK);
    xmax_quality_status configured_quality = {0};
    configured_quality.struct_size = sizeof(configured_quality);
    CHECK(xmax_realtime_get_quality(configured, &configured_quality) == XMAX_OK);
    CHECK(!configured_quality.adaptive_enabled);
    {
        xmax_video_statistics statistics = {0};
        xmax_external_media_config media = {0};
        xmax_external_frame_sink audio_sink = NULL;
        xmax_external_audio_frame pcm = {0};
        int16_t samples[480] = {0};
        int32_t accepting = 0;
        statistics.struct_size = sizeof(statistics);
        CHECK(xmax_realtime_get_video_statistics(configured, 0, &statistics) == XMAX_OK);
        CHECK(!statistics.available && statistics.capture_fps == -1);
        CHECK(xmax_realtime_get_video_statistics(configured, 2, &statistics) == XMAX_INVALID_ARGUMENT);
        media.struct_size = sizeof(media);
        media.video_format.width = 640;
        media.video_format.height = 480;
        media.video_format.fps = 30;
        media.has_audio = 1;
        CHECK(xmax_realtime_bind_external_media(configured, &media, &audio_sink) == XMAX_OK);
        CHECK(xmax_external_frame_sink_is_requesting_frames(audio_sink, &accepting) == XMAX_OK && accepting);
        pcm.struct_size = sizeof(pcm);
        pcm.sample_format = XMAX_AUDIO_PCM16;
        pcm.sample_rate = 48000;
        pcm.channels = 1;
        pcm.samples_per_channel = 480;
        pcm.data = samples;
        pcm.data_size = sizeof(samples);
        CHECK(xmax_external_frame_sink_push_audio_frame(audio_sink, &pcm) == XMAX_OK);
        CHECK(xmax_realtime_close(configured) == XMAX_OK);
        CHECK(xmax_external_frame_sink_is_requesting_frames(audio_sink, &accepting) == XMAX_OK && !accepting);
        xmax_external_frame_sink_release(audio_sink);
    }
    int released_contexts = 0;
    xmax_remote_media_listener listener = {
        sizeof(listener), offline_media_callback, &released_contexts, release_offline_context
    };
    CHECK(xmax_realtime_set_remote_media_frame_listener(configured, &listener) == XMAX_OK);
    xmax_external_frame_sink previous_sink = NULL, current_sink = NULL;
    xmax_video_format small_format = {4, 4, 30};
    CHECK(xmax_realtime_bind_external_video(configured, &small_format, &previous_sink) == XMAX_OK);
    CHECK(xmax_realtime_bind_external_video(configured, &small_format, &current_sink) == XMAX_OK);
    xmax_error_info source_failure = {0};
    source_failure.struct_size = sizeof(source_failure);
    source_failure.code = XMAX_MEDIA_ERROR;
    strcpy(source_failure.message, "Capture failed");
    CHECK(xmax_external_frame_sink_report_error(previous_sink, &source_failure) == XMAX_OK);
    xmax_event_info source_state = {0};
    source_state.struct_size = sizeof(source_state);
    CHECK(xmax_realtime_get_state_info(configured, &source_state) == XMAX_OK);
    CHECK(source_state.event.state == XMAX_READY && source_state.reason == XMAX_REASON_NONE);
    CHECK(xmax_external_frame_sink_report_error(current_sink, &source_failure) == XMAX_OK);
    for (int attempt = 0; attempt < 1000; ++attempt) {
        CHECK(xmax_realtime_get_state_info(configured, &source_state) == XMAX_OK);
        if (source_state.event.state == XMAX_IDLE)
            break;
#ifdef _WIN32
        Sleep(1);
#else
        const struct timespec delay = {0, 1000000};
        nanosleep(&delay, NULL);
#endif
    }
    CHECK(source_state.event.state == XMAX_IDLE && source_state.error.code == XMAX_MEDIA_ERROR);
    CHECK(xmax_realtime_set_remote_media_frame_listener(configured, NULL) == XMAX_OK);
    CHECK(released_contexts == 1);
    xmax_realtime_destroy(configured);
    int32_t demand = 1;
    CHECK(xmax_external_frame_sink_is_requesting_frames(current_sink, &demand) == XMAX_OK && demand == 0);
    CHECK(xmax_external_frame_sink_get_format(current_sink, &small_format) == XMAX_OK && small_format.width == 4);
    xmax_external_frame_sink_release(previous_sink);
    xmax_external_frame_sink_release(current_sink);
    xmax_external_frame_sink_release(NULL);
    xmax_media_frame packet = (xmax_media_frame)1;
    CHECK(xmax_media_frame_retain(NULL, &packet) == XMAX_INVALID_ARGUMENT && packet == NULL);
    CHECK(xmax_media_frame_get_view(NULL, NULL) == XMAX_INVALID_ARGUMENT);
    xmax_media_frame_release(NULL);
    xmax_client_destroy(client); /* Children own their configuration and transport. */
    xmax_video_format f = {1920, 1024, 30};
    CHECK(xmax_realtime_prepare_external(realtime, &f) == XMAX_OK);
    xmax_log_record log_record = {0};
    CHECK(xmax_logger_poll(&log_record) == XMAX_INVALID_ARGUMENT);
    log_record.struct_size = sizeof(log_record);
    CHECK(xmax_logger_poll(&log_record) == XMAX_OK);
    CHECK(log_record.timestamp_us > 0 && log_record.message[0] && log_record.category[0]);
    CHECK(xmax_logger_configure(XMAX_LOG_NONE, XMAX_LOG_ENGLISH) == XMAX_OK);
    CHECK(xmax_logger_poll(&log_record) == XMAX_NO_EVENT);
    /* Older v2 clients must not receive writes past their original event buffer. */
    xmax_event_info legacy = {0};
    legacy.struct_size = (uint32_t)offsetof(xmax_event_info, timing);
    legacy.timing.total_ms = 1234;
    CHECK(xmax_realtime_get_state_info(realtime, &legacy) == XMAX_OK);
    CHECK(legacy.event.state == XMAX_READY && legacy.timing.total_ms == 1234);
    CHECK(legacy.struct_size == offsetof(xmax_event_info, timing));
    legacy.struct_size--;
    CHECK(xmax_realtime_poll_event_info(realtime, &legacy) == XMAX_INVALID_ARGUMENT);
    legacy.struct_size = (uint32_t)(offsetof(xmax_event_info, timing) +
                                    offsetof(xmax_realtime_timing, remote_publication_wait_ms));
    legacy.timing.remote_publication_wait_ms = 1234;
    CHECK(xmax_realtime_get_state_info(realtime, &legacy) == XMAX_OK);
    CHECK(legacy.timing.remote_publication_wait_ms == 1234);
    xmax_event e = {0};
    e.struct_size = sizeof(e);
    CHECK(xmax_realtime_get_state(realtime, &e) == XMAX_OK && e.state == XMAX_READY);
    CHECK(xmax_realtime_poll_event(realtime, &e) == XMAX_OK && e.state == XMAX_PREPARING);
    CHECK(xmax_realtime_poll_event(realtime, &e) == XMAX_OK && e.state == XMAX_READY);
    CHECK(xmax_realtime_poll_event(realtime, &e) == XMAX_NO_EVENT);
    xmax_video_format actual = {0};
    CHECK(xmax_realtime_get_format(realtime, &actual) == XMAX_OK && actual.width == 1920);
    CHECK(xmax_realtime_set_remote_volume(realtime, 0.5f) == XMAX_OK);
    float volume = 0;
    CHECK(xmax_realtime_get_remote_volume(realtime, &volume) == XMAX_OK && volume == 0.5f);
    xmax_quality_status quality = {0};
    quality.struct_size = sizeof(quality);
    CHECK(xmax_realtime_set_adaptive_quality(realtime, 0) == XMAX_OK);
    CHECK(xmax_realtime_get_quality(realtime, &quality) == XMAX_OK && !quality.adaptive_enabled);
    xmax_encoding_config encoding = {sizeof(encoding), -1, 50, XMAX_ENCODER_AUTO};
    CHECK(xmax_realtime_set_encoding(realtime, &encoding) == XMAX_OK);
    CHECK(xmax_realtime_generate(realtime, NULL) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_realtime_connect(realtime, 0) == XMAX_INVALID_API_KEY); /* Empty key; no network. */
    const size_t stride = 1920 * 4, size = stride * 1024;
    uint8_t* pixels = (uint8_t*)calloc(size, 1);
    CHECK(pixels != NULL);
    pixels[0] = 41;
    xmax_video_frame input = {0};
    input.struct_size = sizeof(input);
    input.pixel_format = XMAX_BGRA;
    input.width = 1920;
    input.height = 1024;
    input.timestamp_us = 1;
    input.planes[0] = pixels;
    input.strides[0] = stride;
    input.plane_sizes[0] = size;
    CHECK(xmax_realtime_push_video_frame(realtime, &input) == XMAX_OK);
    pixels[0] = 99;
    free(pixels);
    xmax_frame held = NULL, absent = NULL;
    CHECK(xmax_realtime_acquire_local_frame(realtime, &held) == XMAX_OK && held != NULL);
    CHECK(xmax_realtime_acquire_local_frame(realtime, &absent) == XMAX_NO_EVENT && absent == NULL);
    xmax_video_frame view = {0};
    view.struct_size = sizeof(view);
    CHECK(xmax_frame_get_view(held, &view) == XMAX_OK && view.planes[0][0] == 41);
    int32_t mirrored = 0;
    CHECK(xmax_frame_get_mirrored(held, &mirrored) == XMAX_OK && mirrored == 1);
    CHECK(xmax_frame_get_mirrored(held, NULL) == XMAX_INVALID_ARGUMENT);
    CHECK(xmax_frame_get_mirrored(NULL, &mirrored) == XMAX_INVALID_ARGUMENT && mirrored == 0);
    mirror.struct_size = sizeof(mirror);
    mirror.local_preview = 0;
    CHECK(xmax_realtime_set_video_mirror(realtime, &mirror) == XMAX_OK);
    CHECK(xmax_frame_get_mirrored(held, &mirrored) == XMAX_OK && mirrored == 1);
    CHECK(xmax_realtime_set_remote_volume(realtime, 2.0f) == XMAX_INVALID_ARGUMENT);
    CHECK(strlen(xmax_last_error()) > 0);
    CHECK(xmax_realtime_close(realtime) == XMAX_OK);
    CHECK(xmax_realtime_close(realtime) == XMAX_OK);
    xmax_realtime_destroy(realtime);
    CHECK(xmax_frame_get_view(held, &view) == XMAX_OK && view.planes[0][0] == 41);
    xmax_frame_release(held);
    xmax_transfer_progress progress = {0};
    progress.struct_size = sizeof(progress);
    CHECK(xmax_storage_get_progress(storage, &progress) == XMAX_OK && progress.state == XMAX_TRANSFER_IDLE);
    xmax_uploaded_file uploaded = NULL;
    xmax_upload_options options = {sizeof(options), "bad.txt", NULL, 0};
    const uint8_t data = 1;
    CHECK(xmax_storage_upload_data(storage, &data, 1, &options, &uploaded) == XMAX_INVALID_ARGUMENT &&
          uploaded == NULL);
    CHECK(xmax_storage_get_progress(storage, &progress) == XMAX_OK && progress.state == XMAX_TRANSFER_FAILED);
    xmax_storage_cancel(storage);
    xmax_storage_destroy(storage);
    CHECK(xmax_client_create(NULL, &client) == XMAX_INVALID_ARGUMENT && client == NULL);
    c.struct_size = 1;
    CHECK(xmax_client_create(&c, &client) == XMAX_INVALID_ARGUMENT);
    xmax_realtime_destroy(NULL);
    xmax_frame_release(NULL);
    xmax_string_release(NULL);
    xmax_storage_destroy(NULL);
    xmax_storage_cancel(NULL);
    xmax_camera_list_release(NULL);
    xmax_uploaded_file_release(NULL);
    CHECK(xmax_camera_list_count(NULL) == 0);
    puts("C ABI consumer passed");
    return 0;
}
