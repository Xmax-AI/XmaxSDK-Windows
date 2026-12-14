//
//  VideoFileReader.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFrame.hpp"
#include <memory>

namespace xmax::detail {

/**
 * The visible rectangle within a decoded NV12 surface, before rotation.
 */
struct FileVideoLayout {

    /**
     * The full surface dimensions in pixels, including decoder padding.
     */
    uint32_t coded_width, coded_height;

    /**
     * The origin and dimensions of the visible image in pixels, aligned to chroma samples.
     */
    uint32_t left, top, width, height;

    /**
     * Copies the visible pixels into an owned frame with tightly packed planes.
     *
     * @param[in] data The first luma row, valid for the duration of the copy.
     * @param[in] size The number of accessible bytes starting at data.
     * @param[in] pitch The distance in bytes between rows in either plane.
     * @throws Error If the visible rectangle or plane layout exceeds the supplied storage.
     */
    Frame copy_nv12(
        const uint8_t* data,
        size_t size,
        size_t pitch
    ) const;
};

/**
 * The single track selected by a file decoder.
 */
enum class FileTrack {

    /**
     * The first video track, required for preview and playback.
     */
    Video,

    /**
     * The first audio track, if present.
     */
    Audio
};

/**
 * A decoded video frame or audio buffer on the file's presentation timeline.
 */
struct FileSample {

    /**
     * The presentation timestamp in microseconds from the start of the file.
     */
    int64_t time_us = 0;

    /**
     * The owned video pixels, with zero width for an audio sample.
     */
    Frame video;

    /**
     * The interleaved 48 kHz signed 16-bit audio samples, empty for a video frame.
     */
    std::vector<int16_t> pcm;
};

/**
 * A single-track decoder created, used and released on its own playback worker.
 */
struct VideoFileReader {

    /**
     * The visible dimensions after rotation and the nominal frame rate in frames per second.
     */
    xmax_video_format format{};

    /**
     * The presentation duration in microseconds.
     */
    int64_t duration_us = 0;

    /**
     * The decoded PCM rate in samples per second per channel.
     */
    static constexpr uint32_t sample_rate = 48000;

    /**
     * Rounds a movie timestamp to the nearest decoded sample without accumulating buffer drift.
     *
     * @param[in] time_us The signed presentation time in microseconds, including audio preroll.
     * @return The sample offset per channel from the start of the movie.
     */
    static int64_t sample_position(
        int64_t time_us
    ) {
        constexpr int64_t samples_per_ms = sample_rate / 1000;
        return (time_us / 1000) * samples_per_ms +
               (time_us % 1000 * samples_per_ms + (time_us < 0 ? -500 : 500)) / 1000;
    }

    /**
     * The interleaved channel count, or zero for video or an absent audio track.
     */
    uint32_t channels = 0;

    /**
     * Releases the file and decoder resources on their owning thread.
     */
    virtual ~VideoFileReader() = default;

    /**
     * Decodes the next sample from a selected track.
     *
     * @param[out] sample Receives owned pixels or PCM on success.
     * @return False at the end of all selected tracks.
     * @throws Error If decoding fails or the stream layout becomes incompatible.
     */
    virtual bool read(
        FileSample& sample
    ) = 0;

    /**
     * Seeks the selected track to the start of the file.
     *
     * @throws Error If the decoder cannot seek.
     */
    virtual void rewind() = 0;
};

/**
 * Creates independent readers for a UTF-8 path, one per requested track.
 */
using VideoFileFactory = std::function<std::unique_ptr<VideoFileReader>(const std::string&, FileTrack)>;

/**
 * Opens a local file for sequential decoding on the calling thread.
 *
 * @param[in] path The UTF-8 path to a regular file.
 * @param[in] track The track to decode. An absent audio track produces an empty reader.
 * @return A reader owned by the calling worker.
 * @throws Error If the file cannot be opened or the platform cannot decode the requested tracks.
 */
std::unique_ptr<VideoFileReader> open_video_file(
    const std::string& path,
    FileTrack track
);

} // namespace xmax::detail
