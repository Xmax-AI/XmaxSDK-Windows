//
//  FileAudioPacketizer.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/ExternalAudioPacket.hpp"
#include "Foundation/Media/VideoFileReader.hpp"
#include <algorithm>

namespace xmax::detail {

/**
 * Reads one pass of a file's 48 kHz PCM track in 10 ms packets on the video timeline.
 *
 * A single decoded buffer is retained between calls. Missing samples are silent and overlapping
 * samples are skipped, including decoder preroll before the start of the file.
 */
class FileAudioPacketizer {

  public:

    /**
     * The interval between consecutive RTC packets in microseconds.
     */
    static constexpr int64_t interval_us = 10000;

    /**
     * Starts at sample zero with the reader positioned at the beginning of the track.
     *
     * @param[in,out] reader The borrowed audio reader, used only on its owning worker.
     */
    explicit FileAudioPacketizer(
        VideoFileReader& reader
    )
        : reader_(reader), ended_(!reader.channels) {
    }

    /**
     * Mixes the next packet to mono, preserving silence through the end of a short track.
     *
     * @param[out] packet Receives 480 PCM16 samples. The scheduler supplies the timestamp.
     * @param[in] cancelled Checks for a new playback command between decoder reads.
     * @return False if a command interrupted the read.
     */
    bool next(
        ExternalAudioPacket& packet,
        const Cancel& cancelled
    ) {
        constexpr int64_t samples_per_ms = VideoFileReader::sample_rate / 1000;
        constexpr int64_t count = samples_per_ms * interval_us / 1000;
        packet.samples.assign(
            count,
            0
        );
        const auto end = position_ + count;
        const auto channels = reader_.channels;
        while (position_ < end && !ended_) {
            if (position_ >= buffer_end_) {
                if (cancelled())
                    return false;
                if (!reader_.read(buffer_)) {
                    ended_ = true;
                    break;
                }

                buffer_start_ = VideoFileReader::sample_position(buffer_.time_us);
                buffer_end_ = buffer_start_ + static_cast<int64_t>(buffer_.pcm.size() / channels);
                continue;
            }

            position_ = std::min(end, std::max(position_, buffer_start_));
            const auto until = std::min(end, buffer_end_);
            for (; position_ < until; ++position_) {
                const auto offset = static_cast<size_t>(position_ - buffer_start_) * channels;
                int32_t sum = 0;
                for (uint32_t channel = 0; channel < channels; ++channel)
                    sum += buffer_.pcm[offset + channel];
                packet.samples[static_cast<size_t>(position_ % count)] =
                    static_cast<int16_t>(sum / static_cast<int32_t>(channels));
            }
        }
        position_ = end;
        return true;
    }

  private:

    /**
     * The audio decoder for this playback cycle.
     */
    VideoFileReader& reader_;

    /**
     * Whether only silence remains in the current cycle.
     */
    bool ended_;

    /**
     * The next output sample offset relative to the start of the file.
     */
    int64_t position_ = 0;

    /**
     * The decoded PCM buffer spanning the half-open sample range below.
     */
    FileSample buffer_;

    /**
     * The inclusive start and exclusive end of the decoded buffer, in samples per channel.
     */
    int64_t buffer_start_ = 0, buffer_end_ = 0;
};
} // namespace xmax::detail
