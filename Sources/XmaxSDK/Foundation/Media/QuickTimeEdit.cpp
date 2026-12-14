//
//  QuickTimeEdit.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/QuickTimeEdit.hpp"
#include <array>
#include <cstring>
#include <istream>
#include <cstdint>

namespace xmax::detail {
namespace {

/**
 * Stops optional metadata parsing without rejecting a file the platform can otherwise decode.
 */
struct InvalidMetadata {};

/**
 * A half-open range of bytes within the containing atom.
 */
struct Range {

    /**
     * The first byte of the payload and the byte immediately after it.
     */
    int64_t begin, end;
};

/**
 * Reads bounded fields at fixed depths, skipping sample data and unneeded tables by size.
 */
class MovieFile {

  public:

    /**
     * Borrows the stream for the duration of the metadata lookup.
     *
     * @param[in,out] file The seekable movie file.
     */
    explicit MovieFile(
        std::istream& file
    )
        : file_(file) {
    }

    /**
     * Finds a direct child and advances the parent's cursor past the complete atom.
     *
     * @param[in,out] parent The remaining siblings within one container.
     * @param[in] name The four-byte atom type to find.
     * @return The matching payload, or no value at the end of the container.
     */
    std::optional<Range> next(
        Range& parent,
        const char* name
    ) {
        while (parent.begin < parent.end) {
            if (++visited_ > 4096)
                throw InvalidMetadata{};

            std::array<uint8_t, 8> header{};
            read_bytes(
                parent,
                header.data(),
                header.size()
            );
            auto size = value(
                header.data(),
                4
            );
            int64_t prefix = 8;
            if (size == 1) {
                size = number(
                    parent,
                    8,
                    8
                );
                prefix = 16;
            } else if (size == 0) {
                size = static_cast<uint64_t>(parent.end - parent.begin);
            }
            if (size < static_cast<uint64_t>(prefix) ||
                size > static_cast<uint64_t>(parent.end - parent.begin))
                throw InvalidMetadata{};

            const auto begin = parent.begin;
            parent.begin += static_cast<int64_t>(size);
            if (std::memcmp(
                    header.data() + 4,
                    name,
                    4
                ) == 0)
                return Range{begin + prefix, parent.begin};
        }
        return std::nullopt;
    }

    /**
     * Requires a named child in an otherwise optional metadata hierarchy.
     *
     * @param[in] parent The enclosing payload.
     * @param[in] name The required four-byte atom type.
     * @return The child's payload range.
     * @throws InvalidMetadata If the child cannot be read.
     */
    Range child(
        Range parent,
        const char* name
    ) {
        const auto result = next(
            parent,
            name
        );
        if (!result)
            throw InvalidMetadata{};
        return *result;
    }

    /**
     * Finds a single track by its media handler without assuming the decoder's stream order.
     *
     * @param[in] tracks The movie payload containing the track atoms.
     * @param[in] track The kind requested by this decoder.
     * @return No track when the handler is absent or ambiguous.
     */
    std::optional<Range> select_track(
        Range tracks,
        FileTrack track
    ) {
        std::optional<Range> selected;
        const auto kind = track == FileTrack::Audio ? 0x736f756eU : 0x76696465U; // soun or vide
        while (const auto candidate = next(
                   tracks,
                   "trak"
               )) {
            const auto media = child(
                *candidate,
                "mdia"
            );
            const auto handler = child(
                media,
                "hdlr"
            );
            if (number(
                    handler,
                    8
                ) == kind) {
                // Do not apply one track's edit list to another track of the same kind.
                if (selected)
                    return std::nullopt;
                selected = *candidate;
            }
        }
        return selected;
    }

    /**
     * Reads an unsigned big-endian field that must fit wholly inside the payload.
     *
     * @param[in] box The atom payload.
     * @param[in] offset The byte offset from its beginning.
     * @param[in] width The number of bytes in the field, at most eight.
     */
    uint64_t number(
        Range box,
        int64_t offset,
        size_t width = 4
    ) {
        std::array<uint8_t, 8> bytes{};
        if (width > bytes.size() || offset < 0 || offset > box.end - box.begin)
            throw InvalidMetadata{};
        box.begin += offset;
        read_bytes(
            box,
            bytes.data(),
            width
        );
        return value(
            bytes.data(),
            width
        );
    }

    /**
     * Returns the time units per second from a movie or media header.
     *
     * @param[in] header The mvhd or mdhd payload.
     */
    uint64_t timescale(
        Range header
    ) {
        const auto version = number(
            header,
            0,
            1
        );
        if (version > 1)
            throw InvalidMetadata{};
        return number(
            header,
            version ? 20 : 12
        );
    }

  private:

    /**
     * Converts up to eight network-order bytes to an unsigned integer.
     *
     * @param[in] data The first byte of the field.
     * @param[in] count The field size in bytes.
     */
    static uint64_t value(
        const uint8_t* data,
        size_t count
    ) {
        uint64_t result = 0;
        for (size_t i = 0; i < count; ++i)
            result = (result << 8) | data[i];
        return result;
    }

    /**
     * Reads a fixed-length prefix without crossing the enclosing range.
     *
     * @param[in] range The remaining payload.
     * @param[out] data Storage for the requested bytes.
     * @param[in] count The number of bytes to copy.
     */
    void read_bytes(
        Range range,
        uint8_t* data,
        size_t count
    ) {
        if (range.end - range.begin < static_cast<int64_t>(count) ||
            !file_.seekg(range.begin) ||
            !file_.read(
                reinterpret_cast<char*>(data),
                static_cast<std::streamsize>(count)
            ))
            throw InvalidMetadata{};
    }

    /**
     * The stream borrowed from the reader preparing this track.
     */
    std::istream& file_;

    /**
     * A shared traversal budget for files containing many small or unrelated atoms.
     */
    unsigned visited_ = 0;
};

/**
 * Converts track or movie ticks to the nearest microsecond without multiplying a 64-bit duration.
 *
 * @param[in] ticks A nonnegative time in the supplied scale.
 * @param[in] scale The 32-bit count of time units per second.
 * @throws InvalidMetadata If the time cannot be represented safely on the playback clock.
 */
int64_t microseconds(
    uint64_t ticks,
    uint64_t scale
) {
    constexpr auto limit = std::chrono::duration_cast<std::chrono::seconds>(Clock::duration::max() / 4);
    if (!scale || ticks / scale > static_cast<uint64_t>(limit.count()))
        throw InvalidMetadata{};
    return static_cast<int64_t>(ticks / scale * 1000000 + (ticks % scale * 1000000 + scale / 2) / scale);
}

/**
 * Reads the first composition offset when samples are stored in decode order.
 *
 * @param[in,out] file The movie metadata reader.
 * @param[in] media The mdia payload of the selected track.
 * @param[in] scale The track time units per second.
 * @return The unedited first presentation time in microseconds.
 */
int64_t first_composition(
    MovieFile& file,
    Range media,
    uint64_t scale
) {
    const auto info = file.child(
        media,
        "minf"
    );
    auto table = file.child(
        info,
        "stbl"
    );
    const auto offsets = file.next(
        table,
        "ctts"
    );
    if (!offsets)
        return 0;

    const auto version = file.number(
        *offsets,
        0,
        1
    );
    const auto count = file.number(
        *offsets,
        4
    );
    if (version > 1 || count > static_cast<uint64_t>(offsets->end - offsets->begin - 8) / 8)
        throw InvalidMetadata{};
    if (!count)
        return 0;
    const auto ticks = file.number(
        *offsets,
        12
    );
    const bool negative = version == 1 && ticks >= (uint64_t{1} << 31);
    const auto us = microseconds(
        negative ? (uint64_t{1} << 32) - ticks : ticks,
        scale
    );
    return negative ? -us : us;
}
} // namespace

/**
 * Maps only a single media segment, optionally preceded by an empty edit.
 * Other edit patterns retain the platform's timeline.
 */
std::optional<QuickTimeEdit> QuickTimeEdit::read(
    std::istream& file,
    FileTrack track
) {
    try {
        file.seekg(
            0,
            std::ios::end
        );
        Range root{0, static_cast<int64_t>(file.tellg())};
        MovieFile boxes(file);
        const auto movie = boxes.next(
            root,
            "moov"
        );
        if (!movie)
            return std::nullopt;

        const auto selected = boxes.select_track(
            *movie,
            track
        );
        if (!selected)
            return std::nullopt;

        const auto edits = boxes.child(
            *selected,
            "edts"
        );
        const auto list = boxes.child(
            edits,
            "elst"
        );
        const auto version = boxes.number(
            list,
            0,
            1
        );
        const auto count = boxes.number(
            list,
            4
        );
        if (version > 1 || (count != 1 && count != 2))
            return std::nullopt;

        const auto media = boxes.child(
            *selected,
            "mdia"
        );
        const auto movie_scale = boxes.timescale(
            boxes.child(
                *movie,
                "mvhd"
            )
        );
        const auto media_header = boxes.child(
            media,
            "mdhd"
        );
        const auto track_scale = boxes.timescale(media_header);
        const auto wide = boxes.number(
            media_header,
            0,
            1
        );
        const auto media_duration = boxes.number(
            media_header,
            wide ? 24 : 16,
            wide ? 8 : 4
        );

        const size_t width = version ? 8 : 4;
        const auto empty = version ? UINT64_MAX : UINT32_MAX;
        int64_t start = 0;
        for (uint64_t i = 0; i < count; ++i) {
            const auto pos = static_cast<int64_t>(8 + i * (2 * width + 4));
            const auto duration = microseconds(
                boxes.number(
                    list,
                    pos,
                    width
                ),
                movie_scale
            );
            const auto time = boxes.number(
                list,
                pos + width,
                width
            );
            const auto rate = boxes.number(
                list,
                pos + 2 * width
            );
            if (!duration || rate != 0x00010000)
                return std::nullopt;
            if (time == empty && i == 0 && count == 2) {
                start = duration;
                continue;
            }
            if (i != count - 1 || time > (empty >> 1) || time >= media_duration)
                return std::nullopt;

            const auto trim = microseconds(
                time,
                track_scale
            );
            const auto first = first_composition(
                boxes,
                media,
                track_scale
            );
            return QuickTimeEdit{start, start + duration, trim, first};
        }
    } catch (const InvalidMetadata&) {
        return std::nullopt;
    } catch (const std::ios_base::failure&) {
        return std::nullopt;
    }
    return std::nullopt;
}

/**
 * Distinguishes raw composition time from a decoder that has applied all or part of the edit.
 */
int64_t QuickTimeEdit::offset_us(
    int64_t first_pts_us
) const {
    // Track times are rounded to microseconds while decoder timestamps are truncated.
    const auto matches =
        [first_pts_us](
            int64_t time
        ) { return first_pts_us >= time - 1 && first_pts_us <= time + 1; };
    const auto shift = start_us - media_us;
    if (matches(first_us + shift))
        return 0;
    if (matches(first_us))
        return shift;
    if (matches(first_us - media_us))
        return start_us;
    if (matches(first_us + start_us))
        return -media_us;
    return 0;
}
} // namespace xmax::detail
