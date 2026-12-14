//
//  QuickTimeEdit.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once
#include "Foundation/Media/VideoFileReader.hpp"
#include <iosfwd>
#include <optional>

namespace xmax::detail {

/**
 * One continuous, normal-speed media segment on a QuickTime or MP4 movie timeline.
 */
struct QuickTimeEdit {

    /**
     * The segment's inclusive start after any empty edit, in movie microseconds.
     */
    int64_t start_us;

    /**
     * The exclusive end of the segment, in movie microseconds.
     */
    int64_t end_us;

    /**
     * The media time presented at the segment start, in track microseconds.
     */
    int64_t media_us;

    /**
     * The composition timestamp of the first coded sample, in track microseconds.
     */
    int64_t first_us;

    /**
     * Reads the selected track's edit list without loading the media payload.
     *
     * @param[in,out] file A seekable binary stream whose position may change.
     * @param[in] track The requested media kind.
     * @return No mapping for an absent, ambiguous, unsupported or malformed edit list.
     */
    static std::optional<QuickTimeEdit> read(
        std::istream& file,
        FileTrack track
    );

    /**
     * Resolves only the edits missing from the decoder's first timestamp after a seek.
     *
     * @param[in] first_pts_us The first decoded presentation time in microseconds.
     * @return The signed shift to apply to every sample in this pass, or zero for an unknown origin.
     */
    int64_t offset_us(
        int64_t first_pts_us
    ) const;
};
} // namespace xmax::detail
