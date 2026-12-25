//
//  TrtcRtcManager.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/NativeRtcManager.hpp"
#include "Foundation/RTC/TRTC/TrtcVideoBuffer.hpp"
#include <ITRTCCloud.h>
#include <TRTCCloudCallback.h>
#include <charconv>
#include <cmath>

namespace xmax::detail {
namespace {
using namespace liteav;

/**
 * Protects the shared TRTCCloud instance from overlapping sessions.
 */
std::atomic<bool> trtc_in_use{false};

/**
 * The reserved TRTC command ID for Xmax room messages.
 */
constexpr uint32_t command_id = 1;

/**
 * Maps the capture aspect ratio, then dimensions, to the nearest native encoder preset.
 */
TRTCVideoResolution resolution(
    xmax_video_format format
) {

    /**
     * A landscape encoder preset, rotated separately for portrait input.
     */
    struct Preset {

        /**
         * Encoded width in pixels.
         */
        int width;

        /**
         * Encoded height in pixels.
         */
        int height;

        /**
         * Native TRTC resolution identifier.
         */
        TRTCVideoResolution id;
    };

    static constexpr Preset presets[] = {
        {120, 120, TRTCVideoResolution_120_120},   {160, 160, TRTCVideoResolution_160_160},
        {270, 270, TRTCVideoResolution_270_270},   {480, 480, TRTCVideoResolution_480_480},
        {160, 120, TRTCVideoResolution_160_120},   {240, 180, TRTCVideoResolution_240_180},
        {280, 210, TRTCVideoResolution_280_210},   {320, 240, TRTCVideoResolution_320_240},
        {400, 300, TRTCVideoResolution_400_300},   {480, 360, TRTCVideoResolution_480_360},
        {640, 480, TRTCVideoResolution_640_480},   {960, 720, TRTCVideoResolution_960_720},
        {160, 90, TRTCVideoResolution_160_90},     {256, 144, TRTCVideoResolution_256_144},
        {320, 180, TRTCVideoResolution_320_180},   {480, 270, TRTCVideoResolution_480_270},
        {640, 360, TRTCVideoResolution_640_360},   {960, 540, TRTCVideoResolution_960_540},
        {1280, 720, TRTCVideoResolution_1280_720}, {1920, 1080, TRTCVideoResolution_1920_1080}
    };
    const int w = int(std::max(format.width, format.height));
    const int h = int(std::min(format.width, format.height));
    auto rank = [&](const Preset& p) {
        return std::make_pair(
            std::abs(double(p.width) / p.height - double(w) / h),
            std::abs(p.width - w) + std::abs(p.height - h)
        );
    };
    return std::min_element(
               std::begin(presets), std::end(presets),
               [&](const Preset& a, const Preset& b) { return rank(a) < rank(b); }
    )->id;
}

/**
 * Tencent transport with custom capture, string room IDs and a single custom renderer.
 */
class TrtcRtcManager final : public NativeRtcManager,
                             private ITRTCCloudCallback,
                             private ITRTCVideoRenderCallback,
                             private ITRTCAudioFrameCallback {
  public:

    /**
     * Reserves exclusive use of the process-wide TRTC engine.
     */
    TrtcRtcManager() : NativeRtcManager(trtc_in_use) {
    }

    /**
     * Drains native callbacks before releasing the adapter.
     */
    ~TrtcRtcManager() override {
        leave_room();
    }

    /**
     * Identifies the transport used for room signaling and encoding.
     */
    RtcProvider provider() const noexcept override {
        return RtcProvider::trtc;
    }

    /**
     * Prepares the TRTC engine and external inputs. TRTC uses the application ID at room entry.
     *
     * @param[in] encoding The initial uplink video settings.
     */
    void initialize_engine(
        const std::string&,
        VideoEncodingConfiguration encoding,
        bool
    ) override {
        cloud_ = getTRTCShareInstance();
        require(
            cloud_ != nullptr,
            XMAX_RTC_ERROR,
            "TRTC engine creation failed"
        );
        cloud_->addCallback(this);
        cloud_->setDefaultStreamRecvMode(
            false,
            false
        );
        cloud_->enableCustomVideoCapture(
            TRTCVideoStreamTypeBig,
            true
        );
        cloud_->enableCustomAudioCapture(true);
        cloud_->setAudioPlayoutVolume(0);
        check(
            cloud_->setAudioFrameCallback(this),
            "setAudioFrameCallback"
        );
        configure_video_encoding(encoding);
    }

    /**
     * Binds session credentials and requests manual track subscription.
     */
    void enter_room(
        const RtcRoomJoinConfiguration& c
    ) override {
        TRTCParams params;
        const auto* end = c.app_id.data() + c.app_id.size();
        auto parsed = std::from_chars(c.app_id.data(), end, params.sdkAppId);
        require(
            parsed.ec == std::errc{} && parsed.ptr == end && params.sdkAppId != 0, XMAX_SESSION_ERROR,
            "Invalid TRTC application ID"
        );
        const auto& auth = std::get<TrtcCredentials>(c.credentials);
        params.strRoomId = c.room.c_str();
        params.userId = c.user.c_str();
        params.userSig = auth.user_sig.c_str();
        params.privateMapKey = auth.private_map_key.c_str();
        cloud_->enterRoom(params, TRTCAppSceneVideoCall);
    }

    /**
     * Starts local publication once room entry succeeds.
     */
    void publish(
        bool audio
    ) override {
        publish_local_audio(audio);
    }

    /**
     * Changes external microphone publication while keeping the video track active.
     */
    void publish_local_audio(
        bool enabled
    ) override {
        std::lock_guard lock(engine_mutex_);
        check_active();
        if (sending_audio_ == enabled)
            return;
        if (enabled)
            cloud_->startLocalAudio(TRTCAudioQualityDefault);
        else
            cloud_->stopLocalAudio();
        sending_audio_ = enabled;
    }

    /**
     * Applies the current video profile and uplink mirror policy.
     */
    void configure_video_encoding(
        VideoEncodingConfiguration value
    ) override {
        TRTCVideoEncParam params;
        params.videoResolution = resolution(value.format);
        params.resMode = value.format.width < value.format.height ? TRTCVideoResolutionModePortrait
                                                                  : TRTCVideoResolutionModeLandscape;
        params.videoFps = value.format.fps;
        params.videoBitrate = value.maximum_bitrate;
        params.minVideoBitrate = value.minimum_bitrate;
        params.enableAdjustRes = false;
        std::lock_guard lock(engine_mutex_);
        require(
            cloud_ != nullptr,
            XMAX_INVALID_STATE,
            "TRTC engine is not initialized"
        );
        mirrored_ = value.mirrored;
        cloud_->setVideoEncoderParam(params);
    }

    /**
     * Submits a UTF-8 room command using the native signaling channel.
     */
    void send_room_message(
        const std::string& bytes
    ) override {
        std::lock_guard lock(engine_mutex_);
        check_active();
        require(
            cloud_->sendCustomCmdMsg(
                command_id, reinterpret_cast<const uint8_t*>(bytes.data()), uint32_t(bytes.size()), true, true
            ),
            XMAX_RTC_ERROR, "TRTC room message rejected"
        );
    }

    /**
     * Submits one frame synchronously while the source planes remain valid.
     */
    void push_external_video_frame(
        const Frame& source
    ) override {
        std::lock_guard video_lock(video_mutex_);
        if (stopped_)
            return;
        pack_trtc_video(source, mirrored_, packed_);
        TRTCVideoFrame frame;
        frame.videoFormat = TRTCVideoPixelFormat_I420;
        frame.bufferType = TRTCVideoBufferType_Buffer;
        frame.width = source.width;
        frame.height = source.height;
        frame.length = uint32_t(packed_.size());
        frame.data = reinterpret_cast<char*>(packed_.data());
        std::unique_lock lock(engine_mutex_);
        if (stopped_)
            return;
        frame.timestamp = timestamp(source.timestamp_us);
        const auto revision = listener_.local_revision ? listener_.local_revision() : 0;
        const auto metadata = video_frames_.next();
        // TRTC queues SEI for the next frame. A rejected marking must not interrupt video.
        const bool marked =
            metadata.size && cloud_->sendSEIMsg(metadata.bytes.data(), uint32_t(metadata.size), 1);
        cloud_->sendCustomVideoData(TRTCVideoStreamTypeBig, &frame);
        lock.unlock();
        if (marked)
            listener_.submitted(source, revision, metadata);
    }

    /**
     * Records publication when TRTC sends the first main-stream frame.
     */
    void onSendFirstLocalVideoFrame(
        TRTCVideoStreamType stream
    ) override {
        if (stream == TRTCVideoStreamTypeBig)
            published();
    }

    /**
     * Submits a 10 ms mono PCM16 packet on the video timeline.
     */
    void push_external_audio_frame(
        const ExternalAudioPacket& source
    ) override {
        std::lock_guard lock(engine_mutex_);
        if (stopped_ || !sending_audio_)
            return;
        TRTCAudioFrame frame;
        frame.audioFormat = TRTCAudioFrameFormatPCM;
        frame.data = reinterpret_cast<char*>(const_cast<int16_t*>(source.samples.data()));
        frame.length = uint32_t(source.samples.size() * sizeof(int16_t));
        frame.sampleRate = 48000;
        frame.channel = 1;
        frame.timestamp = timestamp(source.timestamp_us);
        cloud_->sendCustomAudioData(&frame);
    }

    /**
     * Applies the remote playback level as a percentage of original volume.
     */
    void set_playback_volume(
        int percent
    ) override {
        cloud_->setAudioPlayoutVolume(percent);
    }

    /**
     * Binds or releases the selected remote renderer and subscription.
     */
    void receive_video(
        const std::string& id,
        bool enabled
    ) override {
        const auto* user = id.c_str();
        if (enabled)
            cloud_->startRemoteView(user, TRTCVideoStreamTypeBig, nullptr);
        else
            cloud_->stopRemoteView(user, TRTCVideoStreamTypeBig);
        check(
            cloud_->setRemoteVideoRenderCallback(
                user, TRTCVideoPixelFormat_I420, TRTCVideoBufferType_Buffer, enabled ? this : nullptr
            ),
            "setRemoteVideoRenderCallback"
        );
    }

    /**
     * Changes playback independently of the remote video subscription.
     */
    void receive_audio(
        const std::string& id,
        bool enabled
    ) override {
        cloud_->muteRemoteAudio(id.c_str(), !enabled);
    }

    /**
     * Detaches observers and destroys the native engine after submissions stop.
     */
    void close() noexcept override {
        if (!cloud_)
            return;
        cloud_->removeCallback(this);
        cloud_->setAudioFrameCallback(nullptr);
        cloud_->stopAllRemoteView();
        if (sending_audio_)
            cloud_->stopLocalAudio();
        cloud_->exitRoom();
        destroyTRTCShareInstance();
        cloud_ = nullptr;
    }

  private:

    /**
     * Maps both tracks into the same TRTC millisecond clock.
     */
    uint64_t timestamp(
        int64_t us
    ) {
        if (!offset_ms_)
            offset_ms_ = int64_t(cloud_->generateCustomPTS()) - us / 1000;
        return uint64_t(std::max<int64_t>(0, us / 1000 + *offset_ms_));
    }

    /**
     * Completes the pending join or propagates the server rejection.
     */
    void onEnterRoom(
        int result
    ) override {
        if (result > 0)
            joined();
        else
            failed("TRTC room entry", result);
    }

    /**
     * Reports an unexpected departure after the native room closes.
     */
    void onExitRoom(
        int reason
    ) override {
        failed("TRTC room exited", reason);
    }

    /**
     * Propagates a terminal native error without exposing vendor diagnostics or credentials.
     */
    void onError(
        TXLiteAVError code,
        const char*,
        void*
    ) override {
        failed("TRTC", int(code));
    }

    /**
     * Leaves recoverable engine warnings outside the session failure path.
     */
    void onWarning(
        TXLiteAVWarning,
        const char*,
        void*
    ) override {
    }

    /**
     * Tracks changes in remote camera availability.
     */
    void onUserVideoAvailable(
        const char* id,
        bool available
    ) override {
        publication(id, id, true, available);
    }

    /**
     * Tracks changes in remote microphone availability.
     */
    void onUserAudioAvailable(
        const char* id,
        bool available
    ) override {
        publication(id, id, false, available);
    }

    /**
     * Invalidates both remote tracks when their publisher leaves.
     */
    void onRemoteUserLeaveRoom(
        const char* id,
        int
    ) override {
        publication(id, id, true, false);
        publication(id, id, false, false);
    }

    /**
     * Copies bytes from the Xmax command channel before the callback returns.
     */
    void onRecvCustomCmdMsg(
        const char* user,
        int32_t id,
        uint32_t,
        const uint8_t* data,
        uint32_t size
    ) override {
        if (!stopped_ && user && id == command_id && data && size && listener_.message)
            listener_.message(user, std::string(reinterpret_cast<const char*>(data), size));
    }

    /**
     * Validates and splits the borrowed contiguous I420 frame into three planes.
     */
    void onRenderVideoFrame(
        const char* user,
        TRTCVideoStreamType stream,
        TRTCVideoFrame* input
    ) override {
        if (!input || stream != TRTCVideoStreamTypeBig || !selected(user) || !rendering_ ||
            input->videoFormat != TRTCVideoPixelFormat_I420 || !input->data)
            return;
        xmax_video_frame frame{};
        frame.width = input->width;
        frame.height = input->height;
        const auto pixels = size_t(frame.width) * frame.height;
        if (!pixels || pixels > input->length || pixels + pixels / 2 > input->length)
            return;
        frame.timestamp_us = int64_t(input->timestamp) * 1000;
        frame.planes[0] = reinterpret_cast<const uint8_t*>(input->data);
        frame.planes[1] = frame.planes[0] + pixels;
        frame.planes[2] = frame.planes[1] + pixels / 4;
        frame.strides[0] = frame.width;
        frame.strides[1] = frame.strides[2] = frame.width / 2;
        video(frame);
    }

    /**
     * Forwards pre-mix PCM only for the selected remote account.
     */
    void onPlayAudioFrame(
        TRTCAudioFrame* frame,
        const char* user
    ) override {
        if (frame && selected(user))
            audio(frame->data, frame->length, frame->sampleRate, frame->channel, int64_t(frame->timestamp));
    }

    /**
     * Converts vendor network quality levels into directional samples.
     */
    void onNetworkQuality(
        TRTCQualityInfo local,
        TRTCQualityInfo* remote,
        uint32_t count
    ) override {
        int down = 0;
        for (uint32_t i = 0; remote && i < count; ++i)
            if (selected(remote[i].userId))
                down = int(remote[i].quality);
        quality(int(local.quality), down);
    }

    /**
     * Reports main-track statistics for the local sender and selected receiver.
     */
    void onStatistics(
        const TRTCStatistics& report
    ) override {
        for (uint32_t i = 0; i < report.localStatisticsArraySize; ++i) {
            const auto& s = report.localStatisticsArray[i];
            if (s.streamType != TRTCVideoStreamTypeBig)
                continue;
            auto up = counters();
            up.width = s.width;
            up.height = s.height;
            up.send_fps = s.frameRate;
            up.bitrate_kbps = s.videoBitrate;
            up.packet_loss_percent = report.upLoss;
            statistics(up);
        }
        for (uint32_t i = 0; i < report.remoteStatisticsArraySize; ++i) {
            const auto& s = report.remoteStatisticsArray[i];
            if (s.streamType != TRTCVideoStreamTypeBig || !selected(s.userId))
                continue;
            auto down = counters(s.userId);
            down.width = s.width;
            down.height = s.height;
            down.decode_fps = s.frameRate;
            down.bitrate_kbps = s.videoBitrate;
            down.packet_loss_percent = s.videoPacketLoss;
            down.e2e_ms = s.point2PointDelay;
            statistics(down);
        }
    }

    /**
     * Shared TRTC engine owned until synchronous destruction.
     */
    ITRTCCloud* cloud_ = nullptr;

    /**
     * Serializes packing without blocking concurrent audio submission.
     */
    std::mutex video_mutex_;

    /**
     * Reusable packed I420 frame.
     */
    std::vector<uint8_t> packed_;

    /**
     * Active uplink mirror configuration.
     */
    std::atomic<bool> mirrored_{false};

    /**
     * Current custom microphone publication state.
     */
    bool sending_audio_ = false;

    /**
     * Offset from SDK timestamps to the TRTC clock.
     */
    std::optional<int64_t> offset_ms_;
};
} // namespace

std::shared_ptr<RtcManaging> make_trtc_rtc() {
    return std::make_shared<TrtcRtcManager>();
}
} // namespace xmax::detail
