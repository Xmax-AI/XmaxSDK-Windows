//
//  LocalVideoPlayer.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Media/Video/LocalVideoPlayer.hpp"
#include "Media/Audio/FileAudioPacketizer.hpp"
#include "Media/Video/VideoFrameScaler.hpp"
#include "Service/Media/MediaService.hpp"
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#endif

namespace xmax::detail {
using namespace std::chrono;

/**
 * Preserves the full image when scaling decoded frames to the negotiated dimensions.
 *
 * @param[in] frame The decoded frame, moved through unchanged when its dimensions already match.
 * @param[in] format The target dimensions for preview and publication.
 */
static Frame fit_frame(
    Frame frame,
    xmax_video_format format
) {
    if (frame.width == format.width && frame.height == format.height)
        return frame;

    return copy_scaled_video_frame(
        frame.view(),
        format,
        true,
        false
    );
}

/**
 * Retains the channel binding and the error receiver for the lifetime of the worker.
 */
LocalVideoPlayer::LocalVideoPlayer(
    ExternalVideoController& output,
    uint64_t binding,
    std::function<void(Error)> failure
)
    : output_(output), binding_(binding), failure_(std::move(failure)) {
}

/**
 * Wakes both workers and waits for their decoders to be released on the owning threads.
 */
LocalVideoPlayer::~LocalVideoPlayer() {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        closed_ = true;
        wake_.notify_all();
    }
    if (audio_worker_.joinable())
        audio_worker_.join();
    if (video_worker_.joinable())
        video_worker_.join();
}

/**
 * Returns the media clock in microseconds.
 */
int64_t LocalVideoPlayer::now_us() const {
    return duration_cast<microseconds>(Clock::now() - origin_).count();
}

/**
 * Interrupts the other decoder before forwarding a terminal failure.
 */
void LocalVideoPlayer::fail(
    Error error
) {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        if (closed_.exchange(true))
            return;
        wake_.notify_all();
    }
    failure_(std::move(error));
}

/**
 * Negotiates the output once and rounds the shared loop length up to a whole audio packet.
 */
void LocalVideoPlayer::prepare_video(
    VideoFileReader& reader,
    const xmax_model_info& model,
    bool audio
) {
    format_ = MediaService::external_input(
        reader.format,
        model
    );
    format_.fps = std::min(format_.fps, model.default_frame_rate);

    constexpr auto interval = FileAudioPacketizer::interval_us;
    cycle_us_ = reader.duration_us;
    require(
        cycle_us_ > 0 && cycle_us_ < duration_cast<microseconds>(Clock::duration::max() / 2).count(),
        XMAX_MEDIA_ERROR,
        "Invalid video duration"
    );
    if (audio)
        cycle_us_ = ((cycle_us_ + interval - 1) / interval) * interval;

    FileSample sample;
    require(
        reader.read(sample) && sample.video.width,
        XMAX_MEDIA_ERROR,
        "File has no decodable video frames"
    );
    still_ = fit_frame(
        std::move(sample.video),
        format_
    );
}

/**
 * Validates both tracks before binding the preview. Startup errors propagate to the caller.
 */
xmax_video_format LocalVideoPlayer::open(
    const std::string& path,
    bool loop,
    bool audio,
    const xmax_model_info& model,
    VideoFileFactory factory,
    const Cancel& cancelled
) {
    loop_ = loop;
    const auto start =
        [&](
            std::thread& worker,
            FileTrack track
        ) {
            std::promise<void> opened;
            auto ready = opened.get_future();
            worker = std::thread(
                [this, path, audio, model, factory, track, opened = std::move(opened)]() mutable {
                    std::unique_ptr<VideoFileReader> reader;
                    try {
                        reader = factory(
                            path,
                            track
                        );
                        if (track == FileTrack::Video)
                            prepare_video(
                                *reader,
                                model,
                                audio
                            );
                    } catch (...) {
                        opened.set_exception(std::current_exception());
                        return;
                    }
                    opened.set_value();

                    try {
                        run(
                            *reader,
                            track
                        );
                    } catch (const Error& error) {
                        fail(error);
                    } catch (...) {
                        fail(
                            Error(
                                XMAX_MEDIA_ERROR,
                                "Video file playback failed"
                            )
                        );
                    }
                }
            );

            while (ready.wait_for(milliseconds(15)) != std::future_status::ready)
                require(
                    !cancelled(),
                    XMAX_CANCELLED,
                    "Video file startup cancelled"
                );
            ready.get();
        };

    start(
        video_worker_,
        FileTrack::Video
    );
    if (audio)
        start(
            audio_worker_,
            FileTrack::Audio
        );
    return format_;
}

/**
 * Starts the file timeline once, independently of room entry and generation.
 */
void LocalVideoPlayer::preview() {
    start_us_ = now_us();
    still_.timestamp_us = start_us_;
    if (loop_)
        output_.push_owned(std::move(still_));
    else
        output_.push_owned(still_);

    std::lock_guard<std::mutex> guard(mutex_);
    started_ = true;
    wake_.notify_all();
}

/**
 * Runs one decoder on the common preview timeline until the file ends or closes.
 *
 * @param[in,out] reader The decoder owned by this worker.
 * @param[in] track The track this worker delivers.
 */
void LocalVideoPlayer::run(
    VideoFileReader& reader,
    FileTrack track
) {
    std::unique_lock<std::mutex> lock(mutex_);
    wake_.wait(
        lock,
        [this] { return started_ || closed_; }
    );
    if (closed_)
        return;
    const auto base = start_us_;
    lock.unlock();

    if (track == FileTrack::Video)
        play_video(
            reader,
            base
        );
    else
        play_audio(
            reader,
            base
        );
}

/**
 * Schedules video on the shared cycle boundaries even when decoding runs behind audio.
 */
void LocalVideoPlayer::play_video(
    VideoFileReader& reader,
    int64_t base
) {
    const auto closed = [this] { return closed_.load(); };
    const int64_t frame_interval = 1000000 / format_.fps;
    // Preview already consumed the first sample. Keep it for a nonlooping, single-frame file.
    Frame last = std::move(still_);
    bool got_video = true;
    int64_t last_video = base;
    int64_t next_video = base + frame_interval;
    const auto publish =
        [&](
            Frame frame,
            int64_t pts
        ) {
            std::unique_lock<std::mutex> lock(mutex_);
            if (wake_.wait_until(
                    lock,
                    origin_ + microseconds(pts),
                    closed
                ))
                return false;
            last_video = std::max(last_video + 1, pts);
            frame.timestamp_us = last_video;
            output_.push_owned(std::move(frame));
            return true;
        };

    while (!closed()) {
        FileSample sample;
        while (!closed() && reader.read(sample)) {
            if (closed())
                return;
            require(
                sample.time_us >= 0 && sample.time_us <= reader.duration_us + 1000000,
                XMAX_MEDIA_ERROR,
                "Invalid file presentation timestamp"
            );
            if (sample.time_us >= reader.duration_us)
                continue;

            const int64_t pts = base + sample.time_us;
            if (got_video && (pts + 1000 < next_video || pts + 2 * frame_interval < now_us()))
                continue;
            got_video = true;
            auto frame = fit_frame(
                std::move(sample.video),
                format_
            );
            if (!loop_)
                last = frame;
            if (!publish(
                    std::move(frame),
                    pts
                ))
                return;
            next_video = std::max(next_video + frame_interval, pts + frame_interval - 1000);
        }
        if (closed())
            return;
        require(
            got_video,
            XMAX_MEDIA_ERROR,
            "No video frames after seeking"
        );

        base += cycle_us_;
        if (!loop_) {
            while (publish(
                last,
                base
            ))
                base += frame_interval;
            return;
        }
        reader.rewind();
        got_video = false;
    }
}

/**
 * Waits for one audio deadline without changing the process-wide timer resolution.
 *
 * Deadlines are at most one packet ahead, bounding the wait on shutdown.
 */
class FileAudioTimer {

  public:

    /**
     * Waits on a high-resolution timer when available, with the monotonic clock as a fallback.
     *
     * @param[in] target The packet's absolute presentation time.
     */
    void wait_until(
        Clock::time_point target
    ) {
        const auto remaining = target - Clock::now();
        if (remaining <= Clock::duration::zero())
            return;
#ifdef _WIN32
        if (timer_) {
            LARGE_INTEGER due{};
            due.QuadPart = -std::max<int64_t>(1, duration_cast<nanoseconds>(remaining).count() / 100);
            const auto armed = SetWaitableTimer(
                timer_.get(),
                &due,
                0,
                nullptr,
                nullptr,
                FALSE
            );
            if (armed) {
                const auto result = WaitForSingleObject(
                    timer_.get(),
                    20
                );
                if (result == WAIT_OBJECT_0)
                    return;
            }
        }
#endif
        std::this_thread::sleep_until(target);
    }

#ifdef _WIN32
  private:

    /**
     * The worker's optional one-shot timer, released when playback ends.
     */
    std::unique_ptr<void, decltype(&CloseHandle)> timer_{
        CreateWaitableTimerExW(
            nullptr,
            nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_MODIFY_STATE | SYNCHRONIZE
        ),
        &CloseHandle
    };
#endif
};

/**
 * Paces one packet at a time, allowing the next cycle to seek before its first deadline.
 */
void LocalVideoPlayer::play_audio(
    VideoFileReader& reader,
    int64_t base
) {
    const Cancel closed = [this] { return closed_.load(); };
    constexpr auto interval = FileAudioPacketizer::interval_us;
    FileAudioTimer timer;
    ExternalAudioPacket packet;
    while (!closed()) {
        reader.rewind();
        FileAudioPacketizer packets(reader);
        for (int64_t offset = 0; offset < cycle_us_; offset += interval) {
            if (closed())
                return;
            if (!packets.next(
                    packet,
                    closed
                ))
                return;

            packet.timestamp_us = base + offset;
            const auto target = origin_ + microseconds(packet.timestamp_us);
            timer.wait_until(target);
            std::lock_guard<std::mutex> guard(mutex_);
            if (closed())
                return;
            output_.push_file_audio(
                packet,
                binding_,
                target + milliseconds(30)
            );
        }
        if (!loop_)
            return;
        base += cycle_us_;
    }
}
} // namespace xmax::detail
