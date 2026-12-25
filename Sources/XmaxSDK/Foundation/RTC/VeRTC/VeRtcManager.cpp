//
//  VeRtcManager.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/NativeRtcManager.hpp"
#include <bytertc_engine.h>
#include <cmath>

namespace xmax::detail {
namespace {
using namespace bytertc;

/**
 * Prevents one controller from destroying another controller's Volcengine engine.
 */
std::atomic<bool> ve_in_use{false};

/**
 * Volcengine external-track transport. Remote stream IDs differ from account IDs.
 */
class VeRtcManager final : public NativeRtcManager,
                           private IRTCEngineEventHandler,
                           private IRTCRoomEventHandler,
                           private IVideoSink,
                           private IAudioFrameObserver {
  public:

    /**
     * Reserves exclusive use of the process-wide Volcengine engine.
     */
    VeRtcManager() : NativeRtcManager(ve_in_use) {
    }

    /**
     * Drains native callbacks before releasing the adapter.
     */
    ~VeRtcManager() override {
        leave_room();
    }

    /**
     * Identifies the transport used for room signaling and encoding.
     */
    RtcProvider provider() const noexcept override {
        return RtcProvider::vertc;
    }

    /**
     * Creates the Volcengine instance and configures external capture before room entry.
     *
     * @param[in] app_id The application ID bound to the engine until destruction.
     * @param[in] encoding The initial uplink video settings.
     */
    void initialize_engine(
        const std::string& app_id,
        VideoEncodingConfiguration encoding,
        bool
    ) override {
        app_id_ = app_id;
        initial_encoding_ = encoding;
        EngineConfig config{};
        config.app_id = app_id_.c_str();
        engine_ = IRTCEngine::createRTCEngine(
            config,
            this
        );
        require(
            engine_ != nullptr,
            XMAX_RTC_ERROR,
            "VeRTC engine creation failed"
        );
        check(
            engine_->setVideoSourceType(kVideoSourceTypeExternal),
            "setVideoSourceType"
        );
        check(
            engine_->setAudioSourceType(kAudioSourceTypeExternal),
            "setAudioSourceType"
        );
        check(
            engine_->registerAudioFrameObserver(this),
            "registerAudioFrameObserver"
        );
        check(
            engine_->enableAudioFrameCallback(
                AudioFrameCallbackMethod::kRemoteUser,
                AudioFormat{}
            ),
            "enableAudioFrameCallback"
        );
        configure_video_encoding(encoding);
    }

    /**
     * Binds session credentials and requests manual track subscription.
     */
    void enter_room(
        const RtcRoomJoinConfiguration& c
    ) override {
        // Room tokens are scoped to the application that issued them.
        if (app_id_ != c.app_id) {
            close();
            initialize_engine(
                c.app_id,
                initial_encoding_,
                false
            );
        }

        room_ = engine_->createRTCRoom(c.room.c_str());
        require(room_ != nullptr, XMAX_RTC_ERROR, "VeRTC room creation failed");
        check(room_->setRTCRoomEventHandler(this), "setRTCRoomEventHandler");
        RTCRoomConfig options{};
        options.is_auto_publish_audio = options.is_auto_publish_video = false;
        options.is_auto_subscribe_audio = options.is_auto_subscribe_video = false;
        UserInfo user{};
        user.uid = c.user.c_str();
        check(room_->joinRoom(c.room_token().c_str(), user, true, options), "joinRoom");
    }

    /**
     * Starts local publication once room entry succeeds.
     */
    void publish(
        bool audio
    ) override {
        check(room_->publishStreamVideo(true), "publishStreamVideo");
        if (audio)
            publish_local_audio(true);
    }

    /**
     * Changes external microphone publication while keeping the video track active.
     */
    void publish_local_audio(
        bool enabled
    ) override {
        std::lock_guard lock(engine_mutex_);
        check_active();
        if (enabled == sending_audio_)
            return;
        check(room_->publishStreamAudio(enabled), "publishStreamAudio");
        sending_audio_ = enabled;
    }

    /**
     * Applies the current video profile and uplink mirror policy.
     */
    void configure_video_encoding(
        VideoEncodingConfiguration value
    ) override {
        VideoEncoderConfig config{};
        config.width = int(value.format.width);
        config.height = int(value.format.height);
        config.frame_rate = int(value.format.fps);
        config.max_bitrate = value.maximum_bitrate;
        config.min_bitrate = value.minimum_bitrate;
        config.encoder_preference = value.preference == XMAX_ENCODER_AUTO
                                        ? VideoEncodePreference::kVideoEncodePreferenceAuto
                                    : value.preference == XMAX_ENCODER_MAINTAIN_QUALITY
                                        ? VideoEncodePreference::kVideoEncodePreferenceQuality
                                        : VideoEncodePreference::kVideoEncodePreferenceFramerate;
        std::lock_guard lock(engine_mutex_);
        require(
            engine_ != nullptr,
            XMAX_INVALID_STATE,
            "VeRTC engine is not initialized"
        );
        check(
            engine_->setVideoEncoderConfig(config),
            "setVideoEncoderConfig"
        );
        check(
            engine_->setLocalVideoMirrorType(value.mirrored ? kMirrorTypeEncoder : kMirrorTypeNone),
            "setLocalVideoMirrorType"
        );
    }

    /**
     * Renews the joined room token without replacing its tracks.
     */
    void update_credentials(
        const RtcRoomJoinConfiguration& config
    ) override {
        std::lock_guard lock(engine_mutex_);
        if (!stopped_ && room_)
            check(room_->updateToken(config.room_token().c_str()), "updateToken");
    }

    /**
     * Submits a UTF-8 room command using the native signaling channel.
     */
    void send_room_message(
        const std::string& bytes
    ) override {
        std::lock_guard lock(engine_mutex_);
        check_active();
        require(room_->sendRoomMessage(bytes.c_str()) > 0, XMAX_RTC_ERROR, "VeRTC room message rejected");
    }

    /**
     * Submits one frame synchronously while the source planes remain valid.
     */
    void push_external_video_frame(
        const Frame& source
    ) override {
        VideoFrameData frame{};
        frame.pixel_format = source.format == XMAX_BGRA   ? kVideoPixelFormatBGRA
                             : source.format == XMAX_NV12 ? kVideoPixelFormatNV12
                                                          : kVideoPixelFormatI420;
        frame.number_of_planes = source.format == XMAX_BGRA ? 1 : source.format == XMAX_NV12 ? 2 : 3;
        frame.width = int(source.width);
        frame.height = int(source.height);
        frame.timestamp_us = source.timestamp_us;
        for (int i = 0; i < frame.number_of_planes; ++i) {
            frame.plane_data[i] = const_cast<uint8_t*>(source.planes[i].data());
            frame.plane_stride[i] = int(source.strides[i]);
        }
        std::unique_lock lock(engine_mutex_);
        if (stopped_)
            return;
        const auto revision = listener_.local_revision ? listener_.local_revision() : 0;
        auto metadata = video_frames_.next();
        if (metadata.size) {
            frame.sei_data = metadata.bytes.data();
            frame.sei_data_size = metadata.size;
        }
        const auto result = engine_->pushExternalVideoFrame(frame);
        lock.unlock();
        // VeRTC can accept a frame even when its timestamp interval differs from the push interval.
        if (result != kReturnStatusVideoTimeStampWarning &&
            !accepted_submission(
                result,
                "pushExternalVideoFrame"
            ))
            return;
        listener_.submitted(
            source,
            revision,
            metadata
        );
    }

    /**
     * Submits a 10 ms mono PCM16 packet on the video timeline.
     */
    void push_external_audio_frame(
        const ExternalAudioPacket& source
    ) override {
        std::unique_lock lock(engine_mutex_);
        if (stopped_ || !sending_audio_)
            return;
        AudioFrameBuilder builder{};
        builder.sample_rate = kAudioSampleRate48000;
        builder.channel = kAudioChannelMono;
        builder.timestamp_us = source.timestamp_us;
        builder.data = reinterpret_cast<uint8_t*>(const_cast<int16_t*>(source.samples.data()));
        builder.data_size = int64_t(source.samples.size() * sizeof(int16_t));
        builder.deep_copy = true;
        auto* frame = buildAudioFrame(builder);
        require(frame != nullptr, XMAX_RTC_ERROR, "VeRTC PCM frame creation failed");
        const int result = engine_->pushExternalAudioFrame(frame);
        frame->release();
        lock.unlock();
        accepted_submission(
            result,
            "pushExternalAudioFrame"
        );
    }

    /**
     * Applies the remote playback level as a percentage of original volume.
     */
    void set_playback_volume(
        int percent
    ) override {
        check(engine_->setPlaybackVolume(percent), "setPlaybackVolume");
    }

    /**
     * Binds or releases the selected remote renderer and subscription.
     */
    void receive_video(
        const std::string& id,
        bool enabled
    ) override {
        RemoteVideoSinkConfig config{};
        config.pixel_format = kVideoPixelFormatI420;
        if (enabled) {
            check(engine_->setRemoteVideoSink(id.c_str(), this, config), "setRemoteVideoSink");
            check(room_->subscribeStreamVideo(id.c_str(), true), "subscribeStreamVideo");
        } else {
            room_->subscribeStreamVideo(id.c_str(), false);
            engine_->setRemoteVideoSink(id.c_str(), nullptr, config);
        }
    }

    /**
     * Changes playback independently of the remote video subscription.
     */
    void receive_audio(
        const std::string& id,
        bool enabled
    ) override {
        const int result = room_->subscribeStreamAudio(id.c_str(), enabled);
        if (enabled)
            check(result, "subscribeStreamAudio");
    }

    /**
     * Detaches observers and destroys the native engine after submissions stop.
     */
    void close() noexcept override {
        if (room_) {
            room_->setRTCRoomEventHandler(nullptr);
            room_->leaveRoom();
            room_->destroy();
            room_ = nullptr;
        }
        if (engine_) {
            engine_->registerAudioFrameObserver(nullptr);
            IRTCEngine::destroyRTCEngine();
            engine_ = nullptr;
        }
    }

  private:

    /**
     * Passes temporary push failures to the stream and reports permanent errors to the room.
     *
     * @param[in] result The native frame submission result.
     * @param[in] operation The name of the native push operation.
     * @return Whether the transport accepted the frame.
     * @throws Error with XMAX_RTC_ERROR for a temporary rejection.
     */
    bool accepted_submission(
        int result,
        const char* operation
    ) {
        if (result >= 0)
            return true;

        switch (result) {
        case kReturnStatusFailure:
        case kReturnStatusWrongState:
        case kReturnStatusResourceOverflow:
        case kReturnStatusAudioNoFrame:
            throw Error(
                XMAX_RTC_ERROR,
                std::string(operation) + " failed (" + std::to_string(result) + ")"
            );
        default:
            failed(
                operation,
                result
            );
            return false;
        }
    }

    /**
     * Propagates a terminal native error without exposing vendor diagnostics or credentials.
     */
    void onError(
        int code
    ) override {
        failed("VeRTC", code);
    }

    /**
     * Completes room entry or propagates an unexpected failure.
     */
    void onRoomStateChangedWithReason(
        const char*,
        const char*,
        RoomState state,
        RoomStateChangeReason reason
    ) override {
        if (state == kRoomStateJoinSuccess)
            joined();
        else
            failed("VeRTC room entry", int(reason));
    }

    /**
     * Requests fresh credentials on the session heartbeat worker.
     */
    void onTokenWillExpire() override {
        if (!stopped_ && listener_.credentials_required)
            listener_.credentials_required();
    }

    /**
     * Refreshes the room token before publishing privileges expire.
     */
    void onPublishPrivilegeTokenWillExpire() override {
        onTokenWillExpire();
    }

    /**
     * Refreshes the room token before subscription privileges expire.
     */
    void onSubscribePrivilegeTokenWillExpire() override {
        onTokenWillExpire();
    }

    /**
     * Copies the sender and UTF-8 signaling payload before returning.
     */
    void onRoomMessageReceived(
        const char* user,
        const char* message
    ) override {
        if (!stopped_ && user && message && listener_.message)
            listener_.message(user, message);
    }

    /**
     * Checks the asynchronous room-message receipt against the vendor success code.
     */
    void onRoomMessageSendResult(
        int64_t,
        int error
    ) override {
        if (error != kRoomMessageSendResultSuccess)
            failed("VeRTC room message", error);
    }

    /**
     * Reports failed camera publication separately from normal initial and stopped states.
     */
    void onVideoPublishStateChanged(
        const char*,
        const StreamInfo& info,
        PublishState state,
        PublishStateChangeReason reason
    ) override {
        if (info.is_screen)
            return;
        if (state == kPublishStateUnpublished && reason != kPublishStateChangeReasonUnpublish &&
            reason != kPublishStateChangeReasonPublish)
            failed("VeRTC video publication", int(reason));
    }

    /**
     * Reports the first transmitted camera frame to the connection timer.
     */
    void onVideoFrameSendStateChanged(
        const char*,
        const StreamInfo& info,
        const RtcUser&,
        FirstFrameSendState state
    ) override {
        if (!info.is_screen && state == kFirstFrameSendStateSent)
            published();
    }

    /**
     * Reports rejected subscriptions only for the selected result stream.
     */
    void onVideoSubscribeStateChanged(
        const char*,
        const StreamInfo& info,
        SubscribeState state,
        SubscribeStateChangeReason reason
    ) override {
        if (state != kSubscribeStateUnsubscribed || info.is_screen || !rendering_ || !selected(info.user_id))
            return;
        if (reason == kSubscribeStateChangeReasonStreamFailed5xx ||
            reason == kSubscribeStateChangeReasonStreamFailed404 ||
            reason == kSubscribeStateChangeReasonOverStreamSubscribeLimit ||
            reason == kSubscribeStateChangeReasonNoSubscribePermission)
            failed("VeRTC video subscription", int(reason));
    }

    /**
     * Associates a remote camera stream ID with the selected account.
     */
    void onUserPublishStreamVideo(
        const char* stream,
        const StreamInfo& info,
        bool available
    ) override {
        if (!info.is_screen)
            publication(info.user_id, stream, true, available);
    }

    /**
     * Associates a remote microphone stream ID with the selected account.
     */
    void onUserPublishStreamAudio(
        const char* stream,
        const StreamInfo& info,
        bool available
    ) override {
        if (!info.is_screen)
            publication(info.user_id, stream, false, available);
    }

    /**
     * Copies borrowed I420 planes while the remote renderer is active.
     */
    bool onFrame(
        IVideoFrame* input
    ) override {
        if (!input || !rendering_ || input->pixelFormat() != kVideoPixelFormatI420)
            return false;
        xmax_video_frame frame{};
        frame.width = uint32_t(input->width());
        frame.height = uint32_t(input->height());
        frame.timestamp_us = input->timestampUs();
        for (int i = 0; i < 3; ++i) {
            frame.planes[i] = input->planeData(i);
            frame.strides[i] = size_t(input->planeStride(i));
        }
        int size = 0;
        const auto* sei = input->seiData(size);
        video(frame, sei, size);
        return true;
    }

    /**
     * Returns zero because the sink forwards frames without drawing them.
     */
    int getRenderElapse() override {
        return 0;
    }

    /**
     * Ignores native microphone samples during external capture.
     */
    void onRecordAudioFrameOriginal(
        const IAudioFrame&
    ) override {
    }

    /**
     * Ignores locally processed audio.
     */
    void onRecordAudioFrame(
        const IAudioFrame&
    ) override {
    }

    /**
     * Ignores mixed playback in favor of per-user PCM.
     */
    void onPlaybackAudioFrame(
        const IAudioFrame&
    ) override {
    }

    /**
     * Ignores the combined local and remote mix.
     */
    void onMixedAudioFrame(
        const IAudioFrame&
    ) override {
    }

    /**
     * Ignores local capture mixes.
     */
    void onCaptureMixedAudioFrame(
        const IAudioFrame&
    ) override {
    }

    /**
     * Copies the selected remote samples at their reported sample rate and channel count.
     */
    void onRemoteUserAudioFrame(
        const char*,
        const StreamInfo& info,
        const IAudioFrame& frame
    ) override {
        if (!info.is_screen && selected(info.user_id))
            audio(
                frame.data(), size_t(frame.dataSize()), frame.sampleRate(), frame.channel(),
                frame.timestampUs() / 1000
            );
    }

    /**
     * Converts vendor network quality levels into directional samples.
     */
    void onNetworkQuality(
        const NetworkQualityStats& local,
        const NetworkQualityStats*,
        int
    ) override {
        quality(local.tx_quality, local.rx_quality);
    }

    /**
     * Maps the camera encoder counters into uplink statistics.
     */
    void onLocalStreamStats(
        const char*,
        const StreamInfo& info,
        const LocalStreamStats& stats
    ) override {
        if (info.is_screen)
            return;
        const auto& s = stats.video_stats;
        auto up = counters();
        up.width = s.encoded_frame_width;
        up.height = s.encoded_frame_height;
        up.capture_fps = s.input_frame_rate;
        up.encode_fps = s.encoder_output_frame_rate;
        up.send_fps = s.sent_frame_rate;
        up.bitrate_kbps = s.sent_kbitrate;
        up.packet_loss_percent = int(std::lround(s.video_loss_rate * 100));
        statistics(up);
    }

    /**
     * Maps the selected camera decoder counters into downlink statistics.
     */
    void onRemoteStreamStats(
        const char*,
        const StreamInfo& info,
        const RemoteStreamStats& stats
    ) override {
        if (info.is_screen || !selected(info.user_id))
            return;
        const auto& s = stats.video_stats;
        auto down = counters(info.user_id);
        down.width = s.width;
        down.height = s.height;
        down.decode_fps = s.decoder_output_frame_rate;
        down.render_fps = s.renderer_output_frame_rate;
        down.bitrate_kbps = s.received_kbitrate;
        down.packet_loss_percent = int(std::lround(s.video_loss_rate * 100));
        down.e2e_ms = s.e2e_delay;
        statistics(down);
    }

    /**
     * The application ID bound to the current Volcengine instance.
     */
    std::string app_id_;

    /**
     * The initial settings to restore if the session uses a different application ID.
     */
    VideoEncodingConfiguration initial_encoding_{};

    /**
     * Single Volcengine engine held until all callbacks have drained.
     */
    IRTCEngine* engine_ = nullptr;

    /**
     * Explicitly joined room owned by the engine.
     */
    IRTCRoom* room_ = nullptr;

    /**
     * Current external PCM publication state.
     */
    bool sending_audio_ = false;
};
} // namespace

std::shared_ptr<RtcManaging> make_ve_rtc() {
    return std::make_shared<VeRtcManager>();
}
} // namespace xmax::detail
