//
//  LocalVideoPlayer.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFileReader.hpp"
#include "Media/External/ExternalVideoController.hpp"
#include <atomic>
#include <condition_variable>
#include <future>
#include <thread>

namespace xmax::detail {

/**
 * A file source that plays continuously from preview until the local stream closes.
 *
 * Preview and publication share one playback clock. Each worker owns one decoder.
 */
class LocalVideoPlayer {

  public:

    /**
     * Binds the player to a delivery channel that must outlive it.
     *
     * @param[in] output The shared preview and publication channel.
     * @param[in] binding The media revision used for audio delivery.
     * @param[in] failure Receives playback errors on the worker after startup succeeds.
     */
    LocalVideoPlayer(
        ExternalVideoController& output,
        uint64_t binding,
        std::function<void(Error)> failure
    );

    /**
     * Stops playback and joins both workers before the delivery channel is released.
     */
    ~LocalVideoPlayer();

    /**
     * Prepares the requested tracks and waits for the first video frame.
     *
     * @param[in] path The UTF-8 path to the local file.
     * @param[in] loop Whether to restart at end of file or hold the last frame.
     * @param[in] audio Whether to publish file audio, using silence if the track is absent.
     * @param[in] model The input size limits and frame rate cap for playback.
     * @param[in] factory Creates an independent decoder on each track worker.
     * @param[in] cancelled Reports cancellation while the lifecycle queue waits for startup.
     * @return The model-aligned output format for the delivery channel.
     * @throws Error If startup is cancelled or the file has no usable video frame.
     */
    xmax_video_format open(
        const std::string& path,
        bool loop,
        bool audio,
        const xmax_model_info& model,
        VideoFileFactory factory,
        const Cancel& cancelled
    );

    /**
     * Delivers the first frame and starts both track workers on the same clock.
     */
    void preview();

  private:

    /**
     * Determines the shared cycle length and retains the first frame for preview.
     *
     * @param[in,out] reader The opened video decoder, advanced to its first frame.
     * @param[in] model The model limits applied to the decoded format.
     * @param[in] audio Whether to align both tracks to complete audio packets.
     */
    void prepare_video(
        VideoFileReader& reader,
        const xmax_model_info& model,
        bool audio
    );

    /**
     * Waits for preview to begin and runs the selected track until completion or closure.
     *
     * @param[in,out] reader The decoder owned by this thread.
     * @param[in] track The track responsible for video or audio delivery.
     */
    void run(
        VideoFileReader& reader,
        FileTrack track
    );

    /**
     * Publishes frames at their file timestamps and holds the final frame for nonlooping input.
     *
     * @param[in,out] reader The video worker's decoder.
     * @param[in] base The first cycle's start in microseconds since the player origin.
     */
    void play_video(
        VideoFileReader& reader,
        int64_t base
    );

    /**
     * Paces complete audio packets independently of video decoding on the shared clock.
     *
     * @param[in,out] reader The audio worker's decoder, possibly without an audio track.
     * @param[in] base The first cycle's start in microseconds since the player origin.
     */
    void play_audio(
        VideoFileReader& reader,
        int64_t base
    );

    /**
     * Stops both tracks and reports the first playback error outside the playback lock.
     *
     * @param[in] error The decoder or publication error to forward to the lifecycle queue.
     */
    void fail(
        Error error
    );

    /**
     * Returns elapsed microseconds on the clock shared by preview, video and audio.
     */
    int64_t now_us() const;

    /**
     * The borrowed channel shared by preview and publication.
     */
    ExternalVideoController& output_;

    /**
     * The revision that prevents audio delivery to a replacement source.
     */
    const uint64_t binding_;

    /**
     * The worker's asynchronous playback error receiver.
     */
    std::function<void(Error)> failure_;

    /**
     * The video worker and the optional audio worker, joined before closing the channel.
     */
    std::thread video_worker_, audio_worker_;

    /**
     * The shared monotonic origin retained across connections.
     */
    const Clock::time_point origin_ = Clock::now();

    /**
     * The current playback start in microseconds since the shared origin.
     */
    int64_t start_us_ = 0;

    /**
     * The duration of one pass in microseconds, rounded up to a whole packet for audio playback.
     */
    int64_t cycle_us_ = 0;

    /**
     * The negotiated video dimensions and frame rate, fixed before playback starts.
     */
    xmax_video_format format_{};

    /**
     * Whether both workers restart at the end of each cycle.
     */
    bool loop_ = false;

    /**
     * Protects the start of playback and synchronizes shutdown with frame delivery.
     */
    std::mutex mutex_;

    /**
     * Wakes the workers when preview starts or the player closes.
     */
    std::condition_variable wake_;

    /**
     * Whether preview has established the shared time origin for both tracks.
     */
    bool started_ = false;

    /**
     * Interrupts both workers on closure or a terminal decoder failure.
     */
    std::atomic<bool> closed_{false};

    /**
     * The first decoded frame, retained for nonlooping files until a second frame arrives.
     */
    Frame still_;
};

} // namespace xmax::detail
