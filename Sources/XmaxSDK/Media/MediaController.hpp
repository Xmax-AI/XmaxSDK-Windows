//
//  MediaController.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Media/Audio/MicrophoneCaptureController.hpp"
#include "Media/Camera/CameraController.hpp"
#include "Media/Interaction/InteractionController.hpp"
#include "Media/External/ExternalVideoController.hpp"
#include "Media/Video/LocalVideoPlayer.hpp"
#include <algorithm>

namespace xmax::detail {

/**
 * Manages camera, file and application inputs through one shared frame delivery channel.
 */
class MediaController {

  public:

    /**
     * The local interaction samples waiting for generation-task delivery.
     */
    InteractionController interaction;

    /**
     * Returns the borrowed file player on the lifecycle queue, or null for other inputs.
     *
     * Closing or replacing the current source invalidates the pointer.
     */
    LocalVideoPlayer* file() const {
        return file_.get();
    }

    /**
     * Replaces the current input with a prepared player and delivers its first preview frame.
     *
     * @param[in] player Transfers ownership of the decoder workers to this controller.
     * @param[in] format The output dimensions and frame rate resolved during file preparation.
     * @param[in] binding The media revision used to reject stale audio.
     * @param[in] audio Whether the channel accepts audio from the player.
     */
    void prepare_file(
        std::unique_ptr<LocalVideoPlayer> player,
        xmax_video_format format,
        uint64_t binding,
        bool audio
    ) {
        close();
        source_ = Source::File;
        external_.prepare(
            format,
            binding,
            audio,
            format
        );

        file_ = std::move(player);
        file_->preview();
    }

    /**
     * Combines camera capture and external frame delivery using the supplied camera factory.
     */
    explicit MediaController(
        CameraFactory factory = make_camera_capture,
        MicrophoneValidator validator = {},
        MicrophoneFactory microphone = {}
    )
        : camera_(std::move(factory)), microphone_(std::move(validator), std::move(microphone)) {
    }

    /**
     * Stops camera callbacks, clears external input binding, and releases local media resources.
     */
    ~MediaController() {
        close();
    }

    /**
     * Returns a borrowed reference to the shared frame-delivery controller.
     *
     * @return The internal frame-delivery controller; invalid after its containing object is destroyed.
     */
    ExternalVideoController& external() {
        return external_;
    }

    /**
     * Returns a borrowed reference to the shared frame-delivery controller.
     *
     * @return The internal frame-delivery controller; invalid after its containing object is destroyed.
     */
    const ExternalVideoController& external() const {
        return external_;
    }

    MicrophoneCaptureController& microphone() { return microphone_; }

    /**
     * Stops publication delivery while retaining bound media and local preview.
     */
    void stop() {
        external_.stop();
    }

    /** Starts releasing SDK-owned capture while leaving binding cleanup to the lifecycle worker. */
    std::future<void> stop_local_capture() {
        return camera_.stop_async();
    }

    /**
     * Joins the file workers before releasing the shared delivery channel and any capture devices.
     */
    void close() {
        file_.reset();
        microphone_.close();
        camera_.stop();
        external_.close();
        interaction.clear();
        source_ = Source::External;
        device_.clear();
    }

    /**
     * Replaces the media source and binds a supported external format.
     *
     * @param[in] format The input dimensions and frame rate; see xmax_video_format for limits.
     * @param[in] binding The revision rejecting frames from replaced external sources.
     * @param[in] has_audio Whether this source supplies PCM instead of microphone input.
     * @param[in] processing_format The normalized output format, or omitted for exact source dimensions.
     */
    void prepare_external(
        xmax_video_format format,
        uint64_t binding = 0,
        bool has_audio = false,
        std::optional<xmax_video_format> processing_format = {}
    ) {
        close();
        external_.prepare(
            format,
            binding,
            has_audio,
            processing_format
        );
    }

    /**
     * Replaces the media source and starts SDK camera capture.
     *
     * @param[in] device The UTF-8 camera identifier; an empty string selects the default camera.
     * @param[in] format The input dimensions and frame rate; see xmax_video_format for limits.
     * @param[in] failure The asynchronous failure callback; delivery must finish before stop returns.
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     */
    void prepare_camera(
        const std::string& device,
        xmax_video_format format,
        std::function<void(Error)> failure,
        const Cancel& cancel,
        bool wait_for_first_frame = true,
        CameraProcessingOptions processing = {}
    ) {
        validate_camera_processing(processing);
        close();
        processing_ = processing;
        external_.prepare(format);
        source_ = Source::Camera;

        try {
            device_ = device;
            if (device_.empty()) {
                if (const auto selected = current_camera())
                    device_ = selected->id;
            }
            camera_.start(
                device_,
                format,
                {[this](Frame frame) { external_.push_owned(std::move(frame)); }, std::move(failure)},
                cancel,
                wait_for_first_frame,
                processing_
            );
        } catch (...) {
            close();
            throw;
        }
    }

    /**
     * Switches camera capture using the current input format.
     *
     * @param[in] device The UTF-8 identifier of an enumerated camera.
     * @param[in] failure The asynchronous failure callback; delivery must finish before stop returns.
     * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
     */
    void switch_camera(
        const std::string& device,
        std::function<void(Error)> failure,
        const Cancel& cancel
    ) {
        reconfigure_camera(
            device,
            external_.format(),
            std::move(failure),
            cancel
        );
        device_ = device;
    }

    /**
     * Updates the camera target format while retaining device selection and preview callbacks.
     *
     * @param[in] format The new encoding target dimensions and frame rate.
     * @param[in] failure The current media binding's failure callback.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void update_camera_format(
        xmax_video_format format,
        std::function<void(Error)> failure,
        const Cancel& cancel
    ) {
        reconfigure_camera(
            device_,
            format,
            std::move(failure),
            cancel
        );
    }

    /**
     * Reports whether SDK camera input is bound.
     */
    bool camera_active() const {
        return source_ == Source::Camera;
    }

    /**
     * Reports whether XmaxSDK supplies the frames and must reject application submissions.
     */
    bool sdk_owned() const {
        return source_ != Source::External;
    }

    double camera_warmup_ms() const { return camera_active() ? processing_.warmup_ms : 0; }

    /**
     * Enumerates camera devices without starting capture.
     *
     * @return A camera information snapshot, or an empty collection if no cameras are available.
     */
    std::vector<CameraDevice> devices() {
        return camera_.devices();
    }

    /** Reads the selected camera from the current device enumeration. */
    std::optional<CameraDevice> current_camera() {
        if (!camera_active())
            return {};
        const auto cameras = devices();
        if (cameras.empty())
            return {};
        const auto selected = std::find_if(cameras.begin(), cameras.end(), [this](const auto& camera) {
            return device_.empty() ? camera.is_default : camera.id == device_;
        });
        if (selected != cameras.end())
            return *selected;
        if (device_.empty())
            return cameras.front();
        return {};
    }

  private:

    /**
     * Restarts capture on the requested device and restores the previous capture on failure.
     *
     * @param[in] device The requested device identifier; empty selects the default camera.
     * @param[in] format The new encoding target.
     * @param[in] failure The current media binding's failure callback.
     * @param[in] cancel The cooperative cancellation predicate.
     */
    void reconfigure_camera(
        const std::string& device,
        xmax_video_format format,
        std::function<void(Error)> failure,
        const Cancel& cancel
    ) {
        require(
            camera_active(),
            XMAX_INVALID_STATE,
            "No camera stream is active"
        );

        const auto previous = external_.format();
        camera_.stop();
        const CaptureCallbacks callbacks{
            [this](Frame frame) { external_.push_owned(std::move(frame)); },
            std::move(failure)
        };
        try {
            external_.prepare(format);
            camera_.start(
                device,
                format,
                callbacks,
                cancel,
                true,
                processing_
            );
        } catch (...) {
            const auto original = std::current_exception();
            if (cancel()) {
                close();
            } else {
                try {
                    external_.prepare(previous);
                    camera_.start(
                        device_,
                        previous,
                        callbacks,
                        cancel,
                        true,
                        processing_
                    );
                } catch (...) {
                    close();
                }
            }
            std::rethrow_exception(original);
        }
    }

    /**
     * The shared controller for input publication and local preview delivery.
     */
    ExternalVideoController external_;

    /**
     * The controller for native SDK camera capture and frame delivery.
     */
    CameraController camera_;
    MicrophoneCaptureController microphone_;

    /**
     * The producer allowed to submit frames to the channel.
     */
    enum class Source {

        /**
         * The application supplies frames when the channel is bound.
         */
        External,

        /**
         * The SDK camera supplies captured frames.
         */
        Camera,

        /**
         * The file player supplies decoded frames.
         */
        File
    };

    /**
     * The source kind visible to frame consumers outside the lifecycle queue.
     */
    std::atomic<Source> source_{Source::External};

    /**
     * The file player owned by the current binding and accessed only on the lifecycle queue.
     */
    std::unique_ptr<LocalVideoPlayer> file_;

    /**
     * The current camera's device identifier.
     */
    std::string device_;
    CameraProcessingOptions processing_;
};
} // namespace xmax::detail
