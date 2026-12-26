//
//  TrtcVideoBuffer.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/RTC/TRTC/TrtcVideoBuffer.hpp"
#include <algorithm>
#include <cstring>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace xmax::detail {
namespace {

#if defined(_M_X64) || defined(__SSE2__)
/**
 * Reverses sixteen samples by swapping bytes, words and halves of the vector.
 *
 * @param[in] bytes Sixteen adjacent samples from a single plane.
 *
 * @return The samples in reverse order.
 */
__m128i reverse_bytes(
    __m128i bytes
) {
    const auto words = _mm_or_si128(_mm_srli_epi16(bytes, 8), _mm_slli_epi16(bytes, 8));
    constexpr int reverse = _MM_SHUFFLE(0, 1, 2, 3);
    const auto halves = _mm_shufflehi_epi16(_mm_shufflelo_epi16(words, reverse), reverse);
    return _mm_shuffle_epi32(halves, _MM_SHUFFLE(1, 0, 3, 2));
}

/**
 * Holds eight adjacent pixels as unsigned 16-bit components for integer BT.601 conversion.
 */
struct ColorRow {

    /**
     * Blue samples in output order.
     */
    __m128i blue;

    /**
     * Green samples in output order.
     */
    __m128i green;

    /**
     * Red samples in output order.
     */
    __m128i red;
};

/**
 * Separates the three color channels without including alpha in the conversion.
 *
 * @param[in] pixels Eight readable BGRA pixels.
 * @param[in] mirror Whether to reverse the pixels before separating their channels.
 *
 * @return The component vectors in output order.
 */
ColorRow load_colors(
    const uint8_t* pixels,
    bool mirror
) {
    auto low = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels));
    auto high = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 16));
    if (mirror) {
        constexpr int reverse = _MM_SHUFFLE(0, 1, 2, 3);
        const auto first = _mm_shuffle_epi32(high, reverse);
        high = _mm_shuffle_epi32(low, reverse);
        low = first;
    }
    const auto mask = _mm_set1_epi32(255);
    const auto channel = [mask](__m128i a, __m128i b) {
        return _mm_packs_epi32(_mm_and_si128(a, mask), _mm_and_si128(b, mask));
    };
    return {
        channel(low, high),
        channel(_mm_srli_epi32(low, 8), _mm_srli_epi32(high, 8)),
        channel(_mm_srli_epi32(low, 16), _mm_srli_epi32(high, 16))
    };
}

/**
 * Writes eight limited-range luma bytes. The maximum biased sum is 60,324 and fits unsigned 16 bits.
 *
 * @param[in] row The color samples in output order.
 * @param[out] output The first destination luma byte.
 */
void store_luma(
    const ColorRow& row,
    uint8_t* output
) {
    const auto blue = _mm_mullo_epi16(row.blue, _mm_set1_epi16(25));
    const auto green = _mm_mullo_epi16(row.green, _mm_set1_epi16(129));
    const auto red = _mm_mullo_epi16(row.red, _mm_set1_epi16(66));
    const auto bias = _mm_set1_epi16(16 * 256 + 128);
    const auto sum = _mm_add_epi16(_mm_add_epi16(blue, green), _mm_add_epi16(red, bias));
    const auto y = _mm_srli_epi16(sum, 8);
    _mm_storel_epi64(reinterpret_cast<__m128i*>(output), _mm_packus_epi16(y, y));
}

/**
 * Sums each 2x2 source block before rounding to preserve the scalar chroma calculation.
 *
 * @param[in] top The first row of eight colors.
 * @param[in] bottom The second row of eight colors.
 * @param[out] u Four destination U samples.
 * @param[out] v Four destination V samples.
 */
void store_chroma(
    const ColorRow& top,
    const ColorRow& bottom,
    uint8_t* u,
    uint8_t* v
) {
    const auto blue = _mm_add_epi16(top.blue, bottom.blue);
    const auto green = _mm_add_epi16(top.green, bottom.green);
    const auto red = _mm_add_epi16(top.red, bottom.red);
    const auto write = [&](uint8_t* dst, short b, short g, short r) {
        const auto cb = _mm_madd_epi16(blue, _mm_set1_epi16(b));
        const auto cg = _mm_madd_epi16(green, _mm_set1_epi16(g));
        const auto cr = _mm_madd_epi16(red, _mm_set1_epi16(r));
        const auto bias = _mm_set1_epi32(131584);
        const auto sum = _mm_add_epi32(_mm_add_epi32(cb, cg), _mm_add_epi32(cr, bias));
        const auto value = _mm_srli_epi32(sum, 10);
        const auto words = _mm_packs_epi32(value, value);
        const auto bytes = _mm_cvtsi128_si32(_mm_packus_epi16(words, words));
        std::memcpy(
            dst,
            &bytes,
            sizeof(bytes)
        );
    };
    write(
        u,
        112,
        -74,
        -38
    );
    write(
        v,
        -18,
        -94,
        112
    );
}
#endif

/**
 * Copies one active row without reading its padding or reversing the order of rows.
 *
 * @param[in] source The first input byte.
 * @param[out] destination The corresponding output row.
 * @param[in] count The active byte count.
 * @param[in] mirror Whether to reverse the row.
 */
void copy_row(
    const uint8_t* source,
    uint8_t* destination,
    size_t count,
    bool mirror
) {
    if (!mirror) {
        std::memcpy(
            destination,
            source,
            count
        );
        return;
    }
    size_t x = 0;
#if defined(_M_X64) || defined(__SSE2__)
    for (; x + 16 <= count; x += 16) {
        const auto bytes = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source + x));
        auto* out = destination + count - x - 16;
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out), reverse_bytes(bytes));
    }
#endif
    std::reverse_copy(
        source + x,
        source + count,
        destination
    );
}

/**
 * Separates interleaved NV12 chroma while keeping each U sample paired with its V sample.
 *
 * @param[in] source The first interleaved UV pair.
 * @param[out] u The planar U row.
 * @param[out] v The planar V row.
 * @param[in] count The number of chroma samples per output row.
 * @param[in] mirror Whether to reverse the chroma sample order.
 */
void split_chroma(
    const uint8_t* source,
    uint8_t* u,
    uint8_t* v,
    size_t count,
    bool mirror
) {
    size_t i = 0;
#if defined(_M_X64) || defined(__SSE2__)
    const auto mask = _mm_set1_epi16(255);
    for (; i + 16 <= count; i += 16) {
        const auto* input = source + 2 * i;
        const auto a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input));
        const auto b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input + 16));
        const auto us = _mm_packus_epi16(_mm_and_si128(a, mask), _mm_and_si128(b, mask));
        const auto vs = _mm_packus_epi16(_mm_srli_epi16(a, 8), _mm_srli_epi16(b, 8));
        const size_t x = mirror ? count - i - 16 : i;
        _mm_storeu_si128(reinterpret_cast<__m128i*>(u + x), mirror ? reverse_bytes(us) : us);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(v + x), mirror ? reverse_bytes(vs) : vs);
    }
#endif
    for (; i < count; ++i) {
        const size_t x = mirror ? count - 1 - i : i;
        u[x] = source[2 * i];
        v[x] = source[2 * i + 1];
    }
}

} // namespace

/**
 * Packs external video into the contiguous I420 layout required by TRTC on Windows.
 */
void pack_trtc_video(
    const Frame& frame,
    bool mirror,
    std::vector<uint8_t>& buffer
) {
    const size_t width = frame.width;
    const size_t height = frame.height;
    require(
        width && height && !(width % 2) && !(height % 2),
        XMAX_MEDIA_ERROR,
        "Invalid TRTC video dimensions"
    );
    buffer.resize(width * height * 3 / 2);
    auto* y = buffer.data();
    auto* u = y + width * height;
    auto* v = u + width * height / 4;

    if (frame.format == XMAX_BGRA) {
        // Limited-range BT.601, averaging each 2x2 block before chroma subsampling.
        for (size_t row = 0; row < height; row += 2) {
            size_t col = 0;
#if defined(_M_X64) || defined(__SSE2__)
            const auto* input = frame.planes[0].data() + row * frame.strides[0];
            for (; col + 8 <= width; col += 8) {
                const auto top = load_colors(
                    input + col * 4,
                    mirror
                );
                const auto bottom = load_colors(
                    input + frame.strides[0] + col * 4,
                    mirror
                );
                const auto x = mirror ? width - col - 8 : col;
                const auto offset = row / 2 * (width / 2) + x / 2;
                store_luma(
                    top,
                    y + row * width + x
                );
                store_luma(
                    bottom,
                    y + (row + 1) * width + x
                );
                store_chroma(
                    top,
                    bottom,
                    u + offset,
                    v + offset
                );
            }
#endif
            for (; col < width; col += 2) {
                int r = 0, g = 0, b = 0;
                for (size_t dy = 0; dy < 2; ++dy) {
                    for (size_t dx = 0; dx < 2; ++dx) {
                        const auto* p =
                            frame.planes[0].data() + (row + dy) * frame.strides[0] + (col + dx) * 4;
                        b += p[0];
                        g += p[1];
                        r += p[2];
                        const size_t x = mirror ? width - 1 - col - dx : col + dx;
                        y[(row + dy) * width + x] =
                            uint8_t(16 + ((66 * p[2] + 129 * p[1] + 25 * p[0] + 128) >> 8));
                    }
                }
                const size_t offset = row / 2 * (width / 2) + (mirror ? width - 2 - col : col) / 2;
                u[offset] = uint8_t((131584 - 38 * r - 74 * g + 112 * b) >> 10);
                v[offset] = uint8_t((131584 + 112 * r - 94 * g - 18 * b) >> 10);
            }
        }
        return;
    }
    for (size_t row = 0; row < height; ++row)
        copy_row(
            frame.planes[0].data() + row * frame.strides[0],
            y + row * width,
            width,
            mirror
        );
    for (size_t row = 0; row < height / 2; ++row) {
        const auto* chroma = frame.planes[1].data() + row * frame.strides[1];
        if (frame.format == XMAX_NV12) {
            split_chroma(
                chroma,
                u,
                v,
                width / 2,
                mirror
            );
        } else {
            copy_row(
                chroma,
                u,
                width / 2,
                mirror
            );
            copy_row(
                frame.planes[2].data() + row * frame.strides[2],
                v,
                width / 2,
                mirror
            );
        }
        u += width / 2;
        v += width / 2;
    }
}
} // namespace xmax::detail
