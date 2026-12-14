//
//  ExternalVideoController.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"
#include "Media/Audio/ExternalAudioConverter.hpp"
#include <mutex>
#include <optional>

namespace xmax::detail {

/**
 * Receives frames synchronously; receivers must copy pixels needed after the callback returns.
 */
using VideoFrameSink = std::function<void(const Frame&)>;

/**
 * Manages external input binding, increasing timestamps, and publication and preview delivery.
 */
class ExternalVideoController {

  public:

    /**
     * Validates and binds an input format, resetting timestamp tracking for the binding.
     *
     * @param[in] format The input dimensions and frame rate; see xmax_video_format for limits.
     * @param[in] binding The source revision; zero reserves the channel for unversioned camera delivery.
     * @param[in] has_audio Whether this external source supplies PCM instead of microphone input.
     * @param[in] processing_format The resolved processing format, if the source requires normalization.
     */
    void prepare(
        xmax_video_format format,
        uint64_t binding = 0,
        bool has_audio = false,
        std::optional<xmax_video_format> processing_format = {}
    );

    /**
     * Installs a publication receiver and starts requesting input frames.
     *
     * @param[in] sink The synchronous frame receiver, invoked on the submitting media thread.
     * @param[in] audio The synchronous receiver for converted audio packets.
     */
    void start(
        VideoFrameSink sink,
        ExternalAudioConverter::Receiver audio = {}
    );

    /**
     * Stops publication delivery while retaining the input format and local preview.
     */
    void stop();

    /**
     * Releases the input binding, clearing format, publication state, and timestamp tracking.
     */
    void close();

    /**
     * Validates and copies a borrowed external frame, delivering it synchronously to publication and preview
     * receivers.
     *
     * @param[in] source The frame or borrowed view to read, with a valid pixel layout.
     * @param[in] binding The source revision; zero submits to the current input without revision matching. Stale revisions are ignored.
     */
    void push(
        const xmax_video_frame& source,
        uint64_t binding = 0
    );

    /**
     * Converts source-bound PCM only while publication is active, without queuing for reconnection.
     *
     * @param[in] frame The borrowed interleaved or planar PCM samples and source timestamp.
     * @param[in] binding The source revision; stale or audio-disabled bindings ignore input.
     */
    void push_audio(
        const xmax_external_audio_frame& frame,
        uint64_t binding
    );

    /**
     * Submits an already paced file packet without passing it through the external resampler.
     *
     * @param[in] packet The borrowed 10 ms mono PCM16 packet, valid until the call returns.
     * @param[in] binding The player revision, ignored after the input is replaced.
     * @param[in] deadline The last acceptable delivery time after waiting for video submission.
     */
    void push_file_audio(
        const ExternalAudioPacket& packet,
        uint64_t binding,
        Clock::time_point deadline
    );

    /**
     * Reports whether this source declares external PCM upload.
     */
    bool has_audio() const;

    /**
     * Reports whether this binding can use the RTC microphone instead of source audio.
     */
    bool allows_microphone() const;

    /**
     * Delivers camera frames at the configured media dimensions to publication and preview.
     *
     * @param[in] frame The frame or borrowed view to deliver; its pixels must remain valid until this
     * synchronous call returns.
     */
    void push_owned(
        Frame frame
    );

    /**
     * Reports whether a valid external input format is bound.
     */
    bool bound() const;

    /**
     * Reports whether the publication receiver currently requests frames without blocking.
     */
    bool requesting() const {
        return requesting_.load();
    }

    /**
     * Returns the input format under the binding lock.
     *
     * @return The bound input format; dimensions and frame rate are 0 when unbound.
     */
    xmax_video_format format() const;

    /**
     * Replaces the local preview receiver, invoked on the submitting media thread.
     *
     * @param[in] sink The synchronous frame receiver, invoked on the submitting media thread.
     * @param[in] binding A nonzero replacement revision invalidates previous sources before preview changes.
     */
    void preview(
        std::function<void(Frame)> sink,
        uint64_t binding = 0
    );

  private:

    /**
     * The mutex protecting binding, timestamps, and receivers while coordinating stop and delivery.
     */
    mutable std::mutex mutex_;

    /**
     * The media format shared by local preview and publication.
     */
    xmax_video_format format_{};

    /**
     * The dimensions that external frames must have before resizing.
     */
    xmax_video_format source_format_{};

    /**
     * The latest accepted monotonic timestamp for this input binding, in microseconds.
     */
    int64_t last_timestamp_ = -1;

    /**
     * The bound external source revision, checked under the delivery lock before pixels are read.
     */
    uint64_t binding_ = 0;

    /**
     * Whether this input currently delivers frames to an active RTC receiver.
     */
    std::atomic<bool> requesting_{false};

    /**
     * The publication receiver, invoked synchronously on the submitting media thread.
     */
    VideoFrameSink sink_;

    /**
     * Whether this binding opted into PCM upload.
     */
    bool has_audio_ = false;

    /**
     * Whether the application owns audio and video capture for this stream.
     */
    bool app_owned_capture_ = false;

    /**
     * The binding's serialized PCM conversion and packetization state.
     */
    ExternalAudioConverter audio_converter_;

    /**
     * The publication receiver for converted audio packets.
     */
    ExternalAudioConverter::Receiver audio_;

    /**
     * The local preview receiver, invoked synchronously on the submitting media thread.
     */
    std::function<void(Frame)> preview_;
};
} // namespace xmax::detail
