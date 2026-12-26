//
//  VideoPlaneResampler.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Media/Video/VideoPlaneResampler.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace xmax::detail {
namespace {

/** The source span and normalized weights contributing to one destination sample. */
struct Filter {
    /** The first source sample in the span. */
    int first;
    /** The weights in source order. */
    std::vector<float> weights;
};

/** Evaluates the normalized sinc used by the Lanczos window. */
double sinc(double value) {
    constexpr double pi = 3.14159265358979323846;
    const auto angle = pi * value;
    return angle == 0 ? 1 : std::sin(angle) / angle;
}

/** Computes pixel-centered Lanczos weights and expands the filter support when reducing an axis. */
std::vector<Filter> filters(int source, int target) {
    const double scale = double(source) / target;
    const auto footprint = std::max(1.0, scale);
    std::vector<Filter> result;
    result.reserve(target);
    for (int i = 0; i < target; ++i) {
        if (source == target) {
            result.push_back({i, {1}});
            continue;
        }
        const auto center = (i + 0.5) * scale - 0.5;
        const auto first = std::max(0, int(std::ceil(center - 3 * footprint)));
        const auto last = std::min(source - 1, int(std::floor(center + 3 * footprint)));
        Filter filter{first, {}};
        filter.weights.reserve(last - first + 1);
        double sum = 0;
        for (int sample = first; sample <= last; ++sample) {
            const auto distance = (sample - center) / footprint;
            const auto weight = sinc(distance) * sinc(distance / 3);
            filter.weights.push_back(float(weight));
            sum += weight;
        }
        for (auto& weight : filter.weights)
            weight = float(weight / sum);
        result.push_back(std::move(filter));
    }
    return result;
}

/** Reuses coefficients for full-resolution and subsampled planes on the processing thread. */
struct FilterCache {
    struct Entry {
        uint32_t source = 0, target = 0;
        std::vector<Filter> values;
    };

    std::array<Entry, 2> entries;
    size_t next = 0;

    const std::vector<Filter>& get(uint32_t source, uint32_t target) {
        for (const auto& entry : entries)
            if (entry.source == source && entry.target == target)
                return entry.values;
        auto& entry = entries[next];
        entry = {source, target, filters(source, target)};
        next = (next + 1) % entries.size();
        return entry.values;
    }
};

/**
 * Rounds a filtered sample and saturates it to the unsigned byte range.
 */
uint8_t rounded_byte(
    float value
) {
    return uint8_t(std::clamp(value + 0.5f, 0.0f, 255.0f));
}

#if defined(_M_X64) || defined(__SSE2__)
/**
 * Expands sixteen unsigned samples to floats in their original byte order.
 *
 * @param[in] packed The sixteen input samples.
 * @param[out] output Storage for sixteen floats, with no alignment requirement.
 */
inline void expand_samples(
    __m128i packed,
    float* output
) {
    const auto zero = _mm_setzero_si128();
    const auto low = _mm_unpacklo_epi8(packed, zero);
    const auto high = _mm_unpackhi_epi8(packed, zero);
    _mm_storeu_ps(output, _mm_cvtepi32_ps(_mm_unpacklo_epi16(low, zero)));
    _mm_storeu_ps(output + 4, _mm_cvtepi32_ps(_mm_unpackhi_epi16(low, zero)));
    _mm_storeu_ps(output + 8, _mm_cvtepi32_ps(_mm_unpacklo_epi16(high, zero)));
    _mm_storeu_ps(output + 12, _mm_cvtepi32_ps(_mm_unpackhi_epi16(high, zero)));
}

/**
 * Filters BGRA pixels horizontally with one SIMD lane per channel, including alpha.
 * Each row accumulates taps in source order and stays in pixel order for the vertical pass.
 *
 * @tparam RowCount The number of rows sharing each horizontal weight.
 * @param[in] source The first BGRA pixel in the cropped batch.
 * @param[in] stride The byte distance between consecutive source rows.
 * @param[in] width The cropped source width in pixels.
 * @param[in] horizontal The filter for each destination pixel.
 * @param[out] samples Scratch space for four floats per source pixel in the batch.
 * @param[out] rows The corresponding rows in the vertical filter's rolling cache.
 */
template <size_t RowCount>
void filter_bgra_rows(
    const uint8_t* source,
    size_t stride,
    size_t width,
    const std::vector<Filter>& horizontal,
    float* samples,
    const std::array<float*, RowCount>& rows
) {
    const auto pitch = width * 4;
    for (size_t row = 0; row < RowCount; ++row) {
        const auto* input = source + row * stride;
        auto* output = samples + row * pitch;
        size_t x = 0;
        for (; x + 16 <= pitch; x += 16)
            expand_samples(
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(input + x)),
                output + x
            );
        for (; x < pitch; ++x)
            output[x] = input[x];
    }

    for (size_t x = 0; x < horizontal.size(); ++x) {
        const auto& filter = horizontal[x];
        const auto* first = samples + 4 * filter.first;
        __m128 sums[RowCount]{};
        for (size_t tap = 0; tap < filter.weights.size(); ++tap) {
            const auto weight = _mm_set1_ps(filter.weights[tap]);
            const auto* pixel = first + 4 * tap;
            for (size_t row = 0; row < RowCount; ++row) {
                const auto channels = _mm_loadu_ps(pixel + row * pitch);
                sums[row] = _mm_add_ps(sums[row], _mm_mul_ps(channels, weight));
            }
        }
        for (size_t row = 0; row < RowCount; ++row)
            _mm_storeu_ps(rows[row] + 4 * x, sums[row]);
    }
}

/**
 * Groups corresponding bytes from four source rows into the lanes of each float vector.
 *
 * @param[in] source The first row of a four-row block inside the crop.
 * @param[in] stride The byte distance between consecutive source rows.
 * @param[in] count The number of active bytes per row, excluding padding.
 * @param[out] columns Storage for four floats per active byte.
 */
void load_columns(
    const uint8_t* source,
    size_t stride,
    size_t count,
    float* columns
) {
    const auto load = [](const uint8_t* bytes) {
        int word;
        std::memcpy(
            &word,
            bytes,
            sizeof(word)
        );
        return _mm_cvtsi32_si128(word);
    };
    size_t x = 0;
    for (; x + 4 <= count; x += 4) {
        const auto* p = source + x;
        const auto top = _mm_unpacklo_epi8(load(p), load(p + stride));
        const auto bottom = _mm_unpacklo_epi8(load(p + 2 * stride), load(p + 3 * stride));
        expand_samples(
            _mm_unpacklo_epi16(top, bottom),
            columns + 4 * x
        );
    }
    for (; x < count; ++x)
        for (size_t row = 0; row < 4; ++row)
            columns[4 * x + row] = source[row * stride + x];
}

/**
 * Applies each horizontal weight to groups of four rows in source tap order.
 *
 * @tparam Channels The number of interleaved bytes per source sample.
 * @tparam RowCount The number of source rows in the batch, a multiple of four.
 * @param[in] source The first source row of the batch.
 * @param[in] stride The source row stride in bytes.
 * @param[in] width The cropped source width in samples.
 * @param[in] horizontal The filter for each destination sample.
 * @param[out] columns Scratch space for one float per source byte in the batch.
 * @param[out] rows Horizontal results in the vertical filter's rolling row cache.
 */
template <size_t Channels, size_t RowCount>
void filter_rows(
    const uint8_t* source,
    size_t stride,
    size_t width,
    const std::vector<Filter>& horizontal,
    float* columns,
    const std::array<float*, RowCount>& rows
) {
    static_assert(RowCount % 4 == 0);
    constexpr size_t groups = RowCount / 4;
    const auto pitch = width * Channels * 4;
    for (size_t group = 0; group < groups; ++group) {
        load_columns(
            source + group * 4 * stride,
            stride,
            width * Channels,
            columns + group * pitch
        );
    }

    // Each vector holds one column across four rows. Share the broadcast weight across
    // groups, then transpose four adjacent columns for contiguous writes to each row.
    __m128 block[groups][4];
    const auto count = horizontal.size() * Channels;
    for (size_t x = 0; x < count; ++x) {
        const auto& filter = horizontal[x / Channels];
        const auto* pixel = columns + 4 * (filter.first * Channels + x % Channels);
        __m128 sums[groups]{};
        for (size_t i = 0; i < filter.weights.size(); ++i) {
            const auto weight = _mm_set1_ps(filter.weights[i]);
            const auto* tap = pixel + i * Channels * 4;
            for (size_t group = 0; group < groups; ++group) {
                const auto values = _mm_loadu_ps(tap + group * pitch);
                sums[group] = _mm_add_ps(sums[group], _mm_mul_ps(values, weight));
            }
        }
        for (size_t group = 0; group < groups; ++group)
            block[group][x % 4] = sums[group];

        if (x % 4 != 3)
            continue;
        for (size_t group = 0; group < groups; ++group) {
            auto& values = block[group];
            _MM_TRANSPOSE4_PS(values[0], values[1], values[2], values[3]);
            for (size_t row = 0; row < 4; ++row)
                _mm_storeu_ps(rows[4 * group + row] + (x - 3), values[row]);
        }
    }

    // A partial block contains only the remaining columns and has not been transposed.
    for (size_t x = count - count % 4; x < count; ++x) {
        for (size_t group = 0; group < groups; ++group) {
            float values[4];
            _mm_storeu_ps(values, block[group][x % 4]);
            for (size_t row = 0; row < 4; ++row)
                rows[4 * group + row][x] = values[row];
        }
    }
}

/**
 * Filters complete blocks of one output row, sharing each weight across independent samples.
 *
 * @tparam Bytes The number of output bytes per block, either 32 or 16.
 * @param[in] rows The horizontally filtered rows in source order.
 * @param[in] weights One vertical coefficient per source row.
 * @param[out] destination The start of the packed output row.
 * @param[in] x The first unprocessed byte offset in the output row.
 * @param[in] row_bytes The active output row length in bytes, including all channels.
 *
 * @return The first byte offset left for a smaller block or the scalar tail.
 */
template <size_t Bytes>
size_t filter_vertical_blocks(
    const float* const* rows,
    const std::vector<float>& weights,
    uint8_t* destination,
    size_t x,
    size_t row_bytes
) {
    static_assert(Bytes == 32 || Bytes == 16);
    constexpr size_t vectors = Bytes / 4;
    const auto rounded = [](
        __m128 value
    ) {
        return _mm_cvttps_epi32(_mm_add_ps(value, _mm_set1_ps(0.5f)));
    };

    for (; x + Bytes <= row_bytes; x += Bytes) {
        // Accumulate each lane in tap order to preserve the scalar filter's rounding.
        __m128 sums[vectors]{};
        for (size_t tap = 0; tap < weights.size(); ++tap) {
            const auto weight = _mm_set1_ps(weights[tap]);
            const auto* row = rows[tap] + x;
            for (size_t i = 0; i < vectors; ++i) {
                const auto values = _mm_loadu_ps(row + 4 * i);
                sums[i] = _mm_add_ps(sums[i], _mm_mul_ps(values, weight));
            }
        }

        const auto store = [&](
            size_t i
        ) {
            const auto low = _mm_packs_epi32(rounded(sums[i]), rounded(sums[i + 1]));
            const auto high = _mm_packs_epi32(rounded(sums[i + 2]), rounded(sums[i + 3]));
            _mm_storeu_si128(
                reinterpret_cast<__m128i*>(destination + x + 4 * i),
                _mm_packus_epi16(low, high)
            );
        };
        store(0);
        if constexpr (Bytes == 32)
            store(4);
    }
    return x;
}
#endif

/**
 * Resamples a cropped plane using separable Lanczos filters and a rolling row cache.
 *
 * @tparam Channels The number of bytes in a planar sample, UV pair or BGRA pixel.
 * @param[in] source The first sample of the crop.
 * @param[in] stride The byte distance between consecutive source rows.
 * @param[in] source_width The crop width in samples.
 * @param[in] source_height The crop height in rows.
 * @param[out] destination The tightly packed output plane.
 * @param[in] width The output width in samples.
 * @param[in] height The output height in rows.
 */
template <size_t Channels>
void resample(
    const uint8_t* source,
    size_t stride,
    uint32_t source_width,
    uint32_t source_height,
    uint8_t* destination,
    uint32_t width,
    uint32_t height
) {
    const auto row_bytes = width * Channels;
    if (source_width == width && source_height == height) {
        for (uint32_t row = 0; row < height; ++row)
            std::memcpy(destination + row * row_bytes, source + row * stride, row_bytes);
        return;
    }

    thread_local FilterCache horizontal_cache;
    thread_local FilterCache vertical_cache;
    thread_local std::vector<float> rows;

    const auto& horizontal = horizontal_cache.get(source_width, width);
    const auto& vertical = vertical_cache.get(source_height, height);
    const auto widest = std::max_element(vertical.begin(), vertical.end(), [](const auto& a, const auto& b) {
        return a.weights.size() < b.weights.size();
    });
    auto row_count = widest->weights.size();
#if defined(_M_X64) || defined(__SSE2__)
    // BGRA needs one vector accumulator per row. Planar and UV filters share one across four rows.
    constexpr size_t batch_rows = Channels == 4 ? 8 : 16;
    // A full batch can extend past the current filter. Keep all rows in the span until
    // the vertical pass consumes them, including when the next batch wraps the cache.
    row_count = std::min<size_t>(source_height, row_count + batch_rows - 1);
    thread_local std::vector<float> scratch;
    thread_local std::vector<const float*> vertical_rows;
    scratch.resize(source_width * Channels * std::min<size_t>(source_height, batch_rows));
#else
    thread_local std::vector<float> output;
    output.resize(row_bytes);
#endif
    rows.resize(row_count * row_bytes);

    // Filter spans advance monotonically. Reuse a row after it leaves the current span.
    size_t cached_end = 0;
    for (const auto& filter : vertical) {
        const auto first = size_t(filter.first);
        const auto end = first + filter.weights.size();
        cached_end = std::max(first, cached_end);
#if defined(_M_X64) || defined(__SSE2__)
        const auto cache_rows = [&](
            auto block
        ) {
            for (size_t i = 0; i < block.size(); ++i)
                block[i] = rows.data() + ((cached_end + i) % row_count) * row_bytes;
            const auto* input = source + cached_end * stride;
            if constexpr (Channels == 4)
                filter_bgra_rows(
                    input,
                    stride,
                    source_width,
                    horizontal,
                    scratch.data(),
                    block
                );
            else
                filter_rows<Channels>(
                    input,
                    stride,
                    source_width,
                    horizontal,
                    scratch.data(),
                    block
                );
            cached_end += block.size();
        };
        while (cached_end < end && cached_end + batch_rows <= source_height)
            cache_rows(std::array<float*, batch_rows>{});
        while (cached_end < end && cached_end + 4 <= source_height)
            cache_rows(std::array<float*, 4>{});
#endif
        for (; cached_end < end; ++cached_end) {
            const auto* input = source + cached_end * stride;
            auto* row = rows.data() + (cached_end % row_count) * row_bytes;
            for (size_t x = 0; x < horizontal.size(); ++x) {
                const auto& samples = horizontal[x];
                const auto* pixel = input + samples.first * Channels;
                std::array<float, Channels> color{};
                for (auto weight : samples.weights) {
                    for (size_t channel = 0; channel < Channels; ++channel)
                        color[channel] += *pixel++ * weight;
                }
                std::copy(color.begin(), color.end(), row + x * Channels);
            }
        }
#if defined(_M_X64) || defined(__SSE2__)
        vertical_rows.resize(filter.weights.size());
        for (size_t tap = 0; tap < filter.weights.size(); ++tap)
            vertical_rows[tap] = rows.data() + ((first + tap) % row_count) * row_bytes;

        size_t x = filter_vertical_blocks<32>(
            vertical_rows.data(),
            filter.weights,
            destination,
            0,
            row_bytes
        );
        if (x + 16 <= row_bytes)
            x = filter_vertical_blocks<16>(
                vertical_rows.data(),
                filter.weights,
                destination,
                x,
                row_bytes
            );
        for (; x < row_bytes; ++x) {
            float value = 0;
            for (size_t tap = 0; tap < filter.weights.size(); ++tap)
                value += vertical_rows[tap][x] * filter.weights[tap];
            destination[x] = rounded_byte(value);
        }
#else
        std::fill(output.begin(), output.end(), 0.0f);
        for (size_t tap = 0; tap < filter.weights.size(); ++tap) {
            const auto weight = filter.weights[tap];
            const auto* row = rows.data() + ((first + tap) % row_count) * row_bytes;
            for (size_t x = 0; x < row_bytes; ++x)
                output[x] += row[x] * weight;
        }
        for (size_t x = 0; x < row_bytes; ++x)
            destination[x] = rounded_byte(output[x]);
#endif
        destination += row_bytes;
    }
}

} // namespace

void resample_video_plane(
    const uint8_t* source,
    size_t stride,
    uint32_t source_width,
    uint32_t source_height,
    uint8_t* destination,
    uint32_t width,
    uint32_t height,
    size_t channels
) {
    switch (channels) {
    case 4:
        resample<4>(source, stride, source_width, source_height, destination, width, height);
        break;
    case 2:
        resample<2>(source, stride, source_width, source_height, destination, width, height);
        break;
    default:
        resample<1>(source, stride, source_width, source_height, destination, width, height);
        break;
    }
}

} // namespace xmax::detail
