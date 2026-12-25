//
//  XmaxRealtimeManager.Camera.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Core/Realtime/XmaxRealtimeManager.hpp"
#include "Foundation/Media/FrameConverter.hpp"
#include "Service/Media/MediaService.hpp"
#include <algorithm>
#include <thread>

namespace xmax::detail {

/**
 * Serializes camera preparation with realtime lifecycle operations.
 */
using Lifecycle = XmaxRealtimeLifecycleManager;

/**
 * Identifies the media operation being prepared.
 */
using OperationKind = Lifecycle::OperationKind;

/**
 * Defines cleanup required if camera preparation fails.
 */
using Scope = Lifecycle::TerminationScope;

/**
 * Starts capture and selects whether readiness is gated on the attached preview.
 *
 * @param[in] device The UTF-8 camera identifier; an empty string selects the default camera.
 * @param[in] format The input dimensions and frame rate; see xmax_video_format for limits.
 * @param[in] microphone Whether to start microphone capture when joining the RTC room.
 * @param[in] mirror Whether to mirror local preview and camera publication.
 * @param[in] microphone_device Recording endpoint identifier; empty selects the system default.
 */
void XmaxRealtimeManager::create_local_camera_stream(
    std::string device,
    xmax_video_format format,
    bool microphone,
    bool mirror,
    std::string microphone_device,
    bool wait_for_preview,
    std::optional<xmax_encoding_config> encoding,
    std::optional<CameraStreamSettings> settings
) {
    if (settings) {
        validate_camera_processing(*settings);
        require(settings->position >= XMAX_CAMERA_POSITION_UNSPECIFIED && settings->position <= XMAX_CAMERA_POSITION_BACK,
            XMAX_INVALID_ARGUMENT, "Invalid camera position preference");
    }
    lifecycle_.run(
        OperationKind::Media,
        [
            this,
            device = std::move(device),
            format,
            microphone,
            mirror,
            microphone_device = std::move(microphone_device),
            wait_for_preview,
            encoding,
            settings
        ](const Lifecycle::Token& token) {
            require(
                can_prepare_media() || (!wait_for_preview && lifecycle_.state() == XMAX_READY),
                XMAX_INVALID_STATE,
                "Disconnect before replacing local media"
            );
            const auto resolved = MediaService::camera_input(format, model_info());
            if (encoding)
                EncodingController::validate(*encoding);
            if (microphone)
                media_.microphone().validate(microphone_device);
            auto selected_device = device;
            auto selected_mirror = mirror;
            if (settings) {
                const auto devices = media_.devices();
                require(!devices.empty(), XMAX_CAMERA_CAPTURE_FAILED, "No camera is available");
                auto selected = devices.end();
                if (!device.empty()) {
                    selected = std::find_if(devices.begin(), devices.end(), [&](const auto& item) { return item.id == device; });
                    require(selected != devices.end(), XMAX_CAMERA_CAPTURE_FAILED, "The requested camera is unavailable");
                } else if (settings->position != XMAX_CAMERA_POSITION_UNSPECIFIED) {
                    selected = std::find_if(devices.begin(), devices.end(), [&](const auto& item) { return item.position == settings->position; });
                }
                if (selected == devices.end())
                    selected = std::find_if(devices.begin(), devices.end(), [](const auto& item) { return item.is_default; });
                if (selected == devices.end()) selected = devices.begin();
                selected_device = selected->id;
                const auto position = selected->position != XMAX_CAMERA_POSITION_UNSPECIFIED ? selected->position
                    : device.empty() ? settings->position : XMAX_CAMERA_POSITION_UNSPECIFIED;
                selected_mirror = settings->mirror.value_or(position == XMAX_CAMERA_POSITION_FRONT ||
                    (position == XMAX_CAMERA_POSITION_UNSPECIFIED && selected->is_default));
            }
            token.failure_scope(Scope::All);
            errors_.reset();
            const bool connected = lifecycle_.state() == XMAX_CONNECTED;
            if (!connected)
                change_state(XMAX_PREPARING);
            stream_.mirror(selected_mirror);
            render_.mirror(
                selected_mirror,
                mirror_.remote_view != 0
            );
            mirror_.local_preview = mirror_.published_video = selected_mirror ? 1 : 0;
            bind_local();
            camera_preview_pending_ = wait_for_preview && !connected;
            camera_warmup_start_ = Clock::now();
            media_.prepare_camera(
                selected_device,
                resolved,
                media_failure(media_epoch_),
                token.cancellation(),
                !wait_for_preview,
                settings ? static_cast<const CameraProcessingOptions&>(*settings) : CameraProcessingOptions{}
            );
            token.ensure_current();
            if (encoding)
                stream_.encoding(*encoding);
            media_.microphone().configure(microphone, std::move(microphone_device));
            camera_stream_settings_ = settings;
            if (!wait_for_preview && !connected)
                complete_state(
                    XMAX_READY,
                    token
                );
        }
    );
}

bool XmaxRealtimeManager::can_connect() const {
    const auto state = lifecycle_.state();
    return state == XMAX_READY || (state == XMAX_PREPARING && camera_preview_pending_ && media_.camera_active());
}

void XmaxRealtimeManager::complete_camera_preview(
    uint64_t revision
) {
    if (revision != local_stream_revision() || !camera_preview_pending_)
        return;
    lifecycle_.sync([this, revision] {
        if (revision != local_stream_revision() || !camera_preview_pending_)
            return;
        camera_preview_attached_ = true;
        publish_camera_ready();
    });
}

void XmaxRealtimeManager::publish_camera_ready() {
    if (camera_preview_pending_ && camera_preview_attached_ && camera_preview_has_frame_ &&
        media_.camera_active() && lifecycle_.state() == XMAX_PREPARING) {
        camera_preview_pending_ = false;
        change_state(XMAX_READY);
    }
}

/**
 * Converts SDK camera and file previews to BGRA after releasing the media binding lock.
 * Application-supplied frames retain their processing format.
 */
std::shared_ptr<Frame> XmaxRealtimeManager::acquire_local_frame(
    uint64_t revision
) {
    std::shared_ptr<Frame> frame;
    bool sdk_owned;

    {
        std::lock_guard<std::mutex> lock(media_binding_mutex_);
        if (revision && revision != local_stream_revision())
            return {};
        sdk_owned = media_.sdk_owned();
        frame = render_.acquire_local_frame();
    }

    if (sdk_owned && frame && frame->format != XMAX_BGRA)
        return std::make_shared<Frame>(bgra_frame(*frame));
    return frame;
}

/**
 * Switches the active camera and resumes generation with retained conditions.
 *
 * @param[in] device The UTF-8 identifier of an enumerated camera.
 */
void XmaxRealtimeManager::switch_camera(
    std::string device
) {
    lifecycle_.run(
        OperationKind::CameraSwitch,
        [this, device = std::move(device)](const Lifecycle::Token& token) {
            const auto state = lifecycle_.state();
            const bool connected = state == XMAX_CONNECTED || state == XMAX_GENERATING;
            require(
                media_.camera_active() && (state == XMAX_PREPARING || state == XMAX_READY || connected),
                XMAX_INVALID_STATE,
                "No switchable camera stream is active"
            );

            const bool generating = state == XMAX_GENERATING;
            const auto cancel = token.cancellation();
            const auto epoch = lifecycle_.epoch();
            if (generating) {
                token.failure_scope(Scope::Connection);
                stream_.stop_generation(cancel);
                change_state(XMAX_CONNECTED);
            }
            const auto devices = media_.devices();
            require(
                !device.empty() && std::any_of(devices.begin(), devices.end(), [&device](const auto& camera) {
                    return camera.id == device;
                }),
                device.empty() ? XMAX_MEDIA_ERROR : XMAX_CAMERA_CAPTURE_FAILED,
                "The requested camera is unavailable"
            );
            const auto old_mirror = mirror_;
            if (camera_stream_settings_ && !camera_stream_settings_->mirror) {
                const auto selected = std::find_if(devices.begin(), devices.end(), [&](const auto& item) { return item.id == device; });
                const bool mirrored = selected->position == XMAX_CAMERA_POSITION_FRONT ||
                    (selected->position == XMAX_CAMERA_POSITION_UNSPECIFIED && selected->is_default);
                stream_.mirror(mirrored);
                render_.mirror(mirrored, mirror_.remote_view != 0);
                mirror_.local_preview = mirror_.published_video = mirrored ? 1 : 0;
            }
            media_.stop();
            render_.unbind(epoch);
            bind_local(true);

            const auto resume_publication = [this, epoch] {
                auto connection_cancel = lifecycle_.cancellation(epoch);
                media_.external().start([this, connection_cancel](const Frame& frame) {
                    if (!connection_cancel())
                        stream_.push(frame);
                });
                render_.bind(epoch);
            };

            try {
                media_.switch_camera(
                    device,
                    media_failure(media_epoch_),
                    cancel
                );
                token.ensure_current();
            } catch (...) {
                stream_.mirror(old_mirror.published_video != 0);
                render_.mirror(old_mirror.local_preview != 0, old_mirror.remote_view != 0);
                mirror_ = old_mirror;
                if (!media_.camera_active())
                    token.failure_scope(Scope::All);
                else if (state == XMAX_CONNECTED && stream_.publishing() && !cancel())
                    resume_publication();
                throw;
            }

            if (stream_.publishing())
                resume_publication();
            else if (connected)
                camera_warmup_start_ = Clock::now();
            if (generating) {
                const auto settled = Clock::now() + std::chrono::milliseconds(500);
                while (Clock::now() < settled) {
                    token.ensure_current();
                    std::this_thread::sleep_until(std::min(
                        settled,
                        Clock::now() + std::chrono::milliseconds(10)
                    ));
                }
                token.ensure_current();
                const auto requested_at = Clock::now();
                token.begin_generation(requested_at);
                timing_.begin(requested_at);
                generate_impl(
                    *generation_.context,
                    cancel,
                    token
                );
            }

            complete_state(
                state,
                token,
                [this, generating] {
                    if (generating)
                        timing_.finish();
                }
            );
        }
    );
}

} // namespace xmax::detail
