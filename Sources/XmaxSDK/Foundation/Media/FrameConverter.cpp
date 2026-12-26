//
//  FrameConverter.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/FrameConverter.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace xmax::detail {
namespace {

/**
 * Converts two luma rows sharing one row of 4:2:0 chroma to opaque BGRA.
 *
 * @tparam Nv12 Whether U and V are interleaved in the same plane.
 * @param[in] y0 The upper luma row.
 * @param[in] y1 The lower luma row.
 * @param[in] u The interleaved UV row or the planar U row.
 * @param[in] v The planar V row, unused for NV12.
 * @param[out] output0 The upper BGRA row.
 * @param[out] output1 The lower BGRA row.
 * @param[in] width The even number of pixels in each row.
 */
template <bool Nv12>
void convert_yuv_rows(
    const uint8_t* y0,
    const uint8_t* y1,
    const uint8_t* u,
    const uint8_t* v,
    uint8_t* output0,
    uint8_t* output1,
    uint32_t width
) {
    uint32_t x = 0;
#if defined(_M_X64) || defined(__SSE2__)
    const auto zero = _mm_setzero_si128();
    const auto center = _mm_set1_epi16(128);
    const auto alpha = _mm_set1_epi8(-1);

    // Halve the coefficients and center the output at 128 so the rounded luma fits in signed
    // lanes. The unsigned product fits in 16 bits and the biased result is in [-18704, 19291].
    const auto luma = [zero](
        const uint8_t* input
    ) {
        const auto bytes = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(input));
        const auto scaled = _mm_mullo_epi16(_mm_unpacklo_epi8(bytes, zero), _mm_set1_epi16(149));
        return _mm_sub_epi16(scaled, _mm_set1_epi16(149 * 16 + 128 * 128 - 64));
    };

    // Saturation here only affects values outside the final byte range. Restore the unsigned
    // offset after packing both rows, with eight pixels from each row in one register.
    const auto channel = [](
        __m128i top,
        __m128i bottom,
        __m128i chroma
    ) {
        const auto low = _mm_srai_epi16(_mm_adds_epi16(top, chroma), 7);
        const auto high = _mm_srai_epi16(_mm_adds_epi16(bottom, chroma), 7);
        return _mm_xor_si128(_mm_packs_epi16(low, high), _mm_set1_epi8(-128));
    };

    const auto store = [](
        uint8_t* output,
        __m128i bg,
        __m128i ra
    ) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output), _mm_unpacklo_epi16(bg, ra));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output + 16), _mm_unpackhi_epi16(bg, ra));
    };

    const auto convert_eight = [&](
        uint32_t column,
        __m128i blue_low,
        __m128i blue_high,
        __m128i green_chroma,
        __m128i red_chroma
    ) {
        const auto top = luma(y0 + column);
        const auto bottom = luma(y1 + column);
        const auto blue = channel(
            _mm_add_epi16(top, blue_low),
            _mm_add_epi16(bottom, blue_low),
            blue_high
        );
        const auto green = channel(
            top,
            bottom,
            green_chroma
        );
        const auto red = channel(
            top,
            bottom,
            red_chroma
        );
        store(
            output0 + column * 4,
            _mm_unpacklo_epi8(blue, green),
            _mm_unpacklo_epi8(red, alpha)
        );
        store(
            output1 + column * 4,
            _mm_unpackhi_epi8(blue, green),
            _mm_unpackhi_epi8(red, alpha)
        );
    };

    // Compute each chroma contribution once, then share it across a 2x2 group of luma samples.
    while (x + 8 <= width) {
        const bool full_block = x + 16 <= width;
        __m128i us, vs;
        if constexpr (Nv12) {
            const auto* pairs = reinterpret_cast<const __m128i*>(u + x);
            const auto uv = full_block ? _mm_loadu_si128(pairs) : _mm_loadl_epi64(pairs);
            us = _mm_and_si128(uv, _mm_set1_epi16(255));
            vs = _mm_srli_epi16(uv, 8);
        } else {
            const auto load = [&](
                const uint8_t* plane
            ) {
                const auto* samples = plane + x / 2;
                if (full_block)
                    return _mm_loadl_epi64(reinterpret_cast<const __m128i*>(samples));
                int packed;
                std::memcpy(
                    &packed,
                    samples,
                    sizeof(packed)
                );
                return _mm_cvtsi32_si128(packed);
            };
            us = _mm_unpacklo_epi8(load(u), zero);
            vs = _mm_unpacklo_epi8(load(v), zero);
        }
        us = _mm_sub_epi16(us, center);
        vs = _mm_sub_epi16(vs, center);

        // Split 258 * U so neither intermediate overflows before the final saturating add.
        const auto blue_low = _mm_slli_epi16(us, 1);
        const auto blue_high = _mm_slli_epi16(us, 8);
        const auto green_u = _mm_mullo_epi16(us, _mm_set1_epi16(-50));
        const auto green_v = _mm_mullo_epi16(vs, _mm_set1_epi16(-104));
        const auto green = _mm_add_epi16(green_u, green_v);
        // Arithmetic shift preserves floor(409 * V / 2) for odd negative V.
        const auto red_v = _mm_mullo_epi16(vs, _mm_set1_epi16(204));
        const auto red = _mm_add_epi16(red_v, _mm_srai_epi16(vs, 1));
        convert_eight(
            x,
            _mm_unpacklo_epi16(blue_low, blue_low),
            _mm_unpacklo_epi16(blue_high, blue_high),
            _mm_unpacklo_epi16(green, green),
            _mm_unpacklo_epi16(red, red)
        );
        if (full_block)
            convert_eight(
                x + 8,
                _mm_unpackhi_epi16(blue_low, blue_low),
                _mm_unpackhi_epi16(blue_high, blue_high),
                _mm_unpackhi_epi16(green, green),
                _mm_unpackhi_epi16(red, red)
            );
        x += full_block ? 16 : 8;
    }
#endif
    const auto byte = [](
        int value
    ) {
        return uint8_t(std::clamp(value, 0, 255));
    };
    for (; x < width; x += 2) {
        const int cb = int(u[Nv12 ? x : x / 2]) - 128;
        const int cr = int(Nv12 ? u[x + 1] : v[x / 2]) - 128;
        const int blue = 516 * cb + 128, green = -100 * cb - 208 * cr + 128, red = 409 * cr + 128;
        const auto convert = [&](
            const uint8_t* input,
            uint8_t* output
        ) {
            for (uint32_t column = x; column < x + 2; ++column) {
                const int luma = 298 * (int(input[column]) - 16);
                auto* pixel = output + column * 4;
                pixel[0] = byte((luma + blue) >> 8);
                pixel[1] = byte((luma + green) >> 8);
                pixel[2] = byte((luma + red) >> 8);
                pixel[3] = 255;
            }
        };
        convert(
            y0,
            output0
        );
        convert(
            y1,
            output1
        );
    }
}

#if defined(_M_X64) || defined(__SSE2__)
/**
 * Reverses one vector of samples while preserving the byte order within each UV pair or BGRA pixel.
 *
 * @tparam Bytes The size of a luma sample, UV pair or BGRA pixel.
 * @param[in] samples Sixteen bytes from a single source row.
 *
 * @return The samples in reverse order.
 */
template <size_t Bytes>
inline __m128i reverse_samples(
    __m128i samples
) {
    static_assert(Bytes == 1 || Bytes == 2 || Bytes == 4);
    constexpr int reverse = _MM_SHUFFLE(0, 1, 2, 3);
    if constexpr (Bytes == 4) {
        return _mm_shuffle_epi32(samples, reverse);
    } else {
        if constexpr (Bytes == 1)
            samples = _mm_or_si128(_mm_srli_epi16(samples, 8), _mm_slli_epi16(samples, 8));
        const auto halves = _mm_shufflehi_epi16(_mm_shufflelo_epi16(samples, reverse), reverse);
        return _mm_shuffle_epi32(halves, _MM_SHUFFLE(1, 0, 3, 2));
    }
}

/**
 * Transposes an 8x8 block of NV12 samples or a 4x4 block of BGRA pixels.
 *
 * @tparam Bytes One for luma, two for interleaved chroma or four for BGRA.
 * @param[in] source The start of the first row in read order.
 * @param[in] input_step The signed byte distance to the next input row.
 * @param[out] destination The start of the first row in write order.
 * @param[in] output_step The signed byte distance to the next output row.
 */
template <size_t Bytes>
inline void transpose_camera_block(
    const uint8_t* source,
    ptrdiff_t input_step,
    uint8_t* destination,
    ptrdiff_t output_step
) {
    static_assert(Bytes == 1 || Bytes == 2 || Bytes == 4);
    const auto load = [&](
        int row
    ) {
        const auto* address = reinterpret_cast<const __m128i*>(source + row * input_step);
        if constexpr (Bytes == 1)
            return _mm_loadl_epi64(address);
        else
            return _mm_loadu_si128(address);
    };
    const auto store = [&](
        int row,
        __m128i pixels
    ) {
        auto* address = reinterpret_cast<__m128i*>(destination + row * output_step);
        if constexpr (Bytes == 1)
            _mm_storel_epi64(address, pixels);
        else
            _mm_storeu_si128(address, pixels);
    };

    const auto r0 = load(0), r1 = load(1), r2 = load(2), r3 = load(3);
    if constexpr (Bytes == 1) {
        const auto r4 = load(4), r5 = load(5), r6 = load(6), r7 = load(7);
        const auto rows01 = _mm_unpacklo_epi8(r0, r1);
        const auto rows23 = _mm_unpacklo_epi8(r2, r3);
        const auto rows45 = _mm_unpacklo_epi8(r4, r5);
        const auto rows67 = _mm_unpacklo_epi8(r6, r7);
        const auto top_left = _mm_unpacklo_epi16(rows01, rows23);
        const auto top_right = _mm_unpackhi_epi16(rows01, rows23);
        const auto bottom_left = _mm_unpacklo_epi16(rows45, rows67);
        const auto bottom_right = _mm_unpackhi_epi16(rows45, rows67);
        const auto store_pair = [&](
            int row,
            __m128i pair
        ) {
            store(
                row,
                pair
            );
            store(
                row + 1,
                _mm_srli_si128(pair, 8)
            );
        };
        store_pair(
            0,
            _mm_unpacklo_epi32(top_left, bottom_left)
        );
        store_pair(
            2,
            _mm_unpackhi_epi32(top_left, bottom_left)
        );
        store_pair(
            4,
            _mm_unpacklo_epi32(top_right, bottom_right)
        );
        store_pair(
            6,
            _mm_unpackhi_epi32(top_right, bottom_right)
        );
    } else {
        const auto store_four = [&](
            int row,
            __m128i first,
            __m128i second,
            __m128i third,
            __m128i fourth
        ) {
            const auto top_left = _mm_unpacklo_epi32(first, second);
            const auto top_right = _mm_unpackhi_epi32(first, second);
            const auto bottom_left = _mm_unpacklo_epi32(third, fourth);
            const auto bottom_right = _mm_unpackhi_epi32(third, fourth);
            store(
                row,
                _mm_unpacklo_epi64(top_left, bottom_left)
            );
            store(
                row + 1,
                _mm_unpackhi_epi64(top_left, bottom_left)
            );
            store(
                row + 2,
                _mm_unpacklo_epi64(top_right, bottom_right)
            );
            store(
                row + 3,
                _mm_unpackhi_epi64(top_right, bottom_right)
            );
        };
        if constexpr (Bytes == 4) {
            store_four(
                0,
                r0,
                r1,
                r2,
                r3
            );
        } else {
            const auto r4 = load(4), r5 = load(5), r6 = load(6), r7 = load(7);
            store_four(
                0,
                _mm_unpacklo_epi16(r0, r1),
                _mm_unpacklo_epi16(r2, r3),
                _mm_unpacklo_epi16(r4, r5),
                _mm_unpacklo_epi16(r6, r7)
            );
            store_four(
                4,
                _mm_unpackhi_epi16(r0, r1),
                _mm_unpackhi_epi16(r2, r3),
                _mm_unpackhi_epi16(r4, r5),
                _mm_unpackhi_epi16(r6, r7)
            );
        }
    }
}
#endif

/**
 * Transposes a plane in small blocks so reads stay local and writes follow a destination row.
 *
 * @tparam Bytes The size of one luma sample, UV pair or BGRA pixel.
 * @tparam Clockwise True for 90 degrees and false for 270 degrees.
 * @param[in] source The first byte of the source plane.
 * @param[in] stride The source row stride in bytes, including padding.
 * @param[out] destination The tightly packed plane with exchanged dimensions.
 * @param[in] width The number of source samples per row.
 * @param[in] height The number of source rows.
 */
template <size_t Bytes, bool Clockwise>
void rotate_quarter_turn(
    const uint8_t* source,
    size_t stride,
    uint8_t* destination,
    size_t width,
    size_t height
) {
#if defined(_M_X64) || defined(__SSE2__)
    constexpr size_t block_width = Bytes == 4 ? 32 : 64;
    constexpr size_t block_height = Bytes == 4 ? 4 : 8;
#else
    constexpr size_t block_width = 32;
    constexpr size_t block_height = 32;
#endif
    for (size_t left = 0; left < width; left += block_width) {
        const auto right = std::min(left + block_width, width);
        for (size_t top = 0; top < height; top += block_height) {
            const auto bottom = std::min(top + block_height, height);
            size_t x = left;
#if defined(_M_X64) || defined(__SSE2__)
            if (bottom - top == block_height) {
                // Reverse the source rows for 90 degrees, or the destination rows for 270 degrees.
                const auto* input = source + (Clockwise ? bottom - 1 : top) * stride;
                const auto column = Clockwise ? height - bottom : top;
                const auto input_step = static_cast<ptrdiff_t>(stride);
                const auto output_step = static_cast<ptrdiff_t>(height * Bytes);
                for (; x + block_height <= right; x += block_height) {
                    const auto row = Clockwise ? x : width - 1 - x;
                    transpose_camera_block<Bytes>(
                        input + x * Bytes,
                        Clockwise ? -input_step : input_step,
                        destination + (row * height + column) * Bytes,
                        Clockwise ? output_step : -output_step
                    );
                }
            }
#endif
            // Handle partial blocks without reading past the active samples of any row.
            for (; x < right; ++x) {
                const auto* input = source + x * Bytes;
                auto* row = destination + (Clockwise ? x : width - 1 - x) * height * Bytes;
                for (size_t y = top; y < bottom; ++y) {
                    const auto column = Clockwise ? height - 1 - y : y;
                    std::memcpy(
                        row + column * Bytes,
                        input + y * stride,
                        Bytes
                    );
                }
            }
        }
    }
}

/**
 * Rotates one camera plane without separating the bytes of an interleaved sample.
 *
 * @tparam Bytes The number of bytes per sample.
 * @param[in] source The captured frame with potentially padded rows.
 * @param[out] result The frame receiving tightly packed rotated samples.
 * @param[in] plane The luma or BGRA plane at index zero, or the NV12 chroma plane at index one.
 * @param[in] degrees The clockwise rotation in degrees, either 90, 180 or 270.
 */
template <size_t Bytes>
void rotate_plane(
    const Frame& source,
    Frame& result,
    size_t plane,
    unsigned degrees
) {
    const size_t divisor = plane == 0 ? 1 : 2;
    const size_t width = source.width / divisor;
    const size_t height = source.height / divisor;
    const auto* input = source.planes[plane].data();
    const auto stride = source.strides[plane];
    result.strides[plane] = result.width / divisor * Bytes;
    result.prepare_plane(
        plane,
        width * height * Bytes
    );
    auto* output = result.planes[plane].data();

    if (degrees == 180) {
        for (size_t y = 0; y < height; ++y) {
            const auto* source_row = input + y * stride;
            auto* row = output + (height - 1 - y) * width * Bytes;
            size_t x = 0;
#if defined(_M_X64) || defined(__SSE2__)
            constexpr size_t samples = 16 / Bytes;
            for (; x + samples <= width; x += samples) {
                const auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source_row + x * Bytes));
                _mm_storeu_si128(
                    reinterpret_cast<__m128i*>(row + (width - x - samples) * Bytes),
                    reverse_samples<Bytes>(pixels)
                );
            }
#endif
            for (; x < width; ++x)
                std::memcpy(
                    row + (width - 1 - x) * Bytes,
                    source_row + x * Bytes,
                    Bytes
                );
        }
        return;
    }

    if (degrees == 90)
        rotate_quarter_turn<Bytes, true>(
            input,
            stride,
            output,
            width,
            height
        );
    else
        rotate_quarter_turn<Bytes, false>(
            input,
            stride,
            output,
            width,
            height
        );
}

} // namespace

/**
 * Reads only active pixels, including on the last row of a bottom-up surface.
 */
void copy_camera_rgb32(
    const uint8_t* source,
    ptrdiff_t pitch,
    uint8_t* destination,
    uint32_t width,
    uint32_t height
) noexcept {
#if defined(_M_X64) || defined(__SSE2__)
    const auto alpha = _mm_slli_epi32(_mm_set1_epi32(-1), 24);
#endif
    for (uint32_t y = 0; y < height; ++y) {
        const auto* input = source + ptrdiff_t(y) * pitch;
        auto* output = destination + size_t(y) * width * 4;
        uint32_t x = 0;
#if defined(_M_X64) || defined(__SSE2__)
        for (; x + 4 <= width; x += 4) {
            const auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input + 4 * x));
            _mm_storeu_si128(
                reinterpret_cast<__m128i*>(output + 4 * x),
                _mm_or_si128(pixels, alpha)
            );
        }
#endif
        for (; x < width; ++x) {
            std::memcpy(
                output + 4 * x,
                input + 4 * x,
                3
            );
            output[4 * x + 3] = 255;
        }
    }
}

/**
 * Converts or copies a supported frame to owned BGRA pixels.
 *
 * @param[in] source The valid source frame; its pixels must remain valid until this synchronous call
 * returns.
 *
 * @return An independently owned BGRA frame preserving source dimensions and timestamp.
 */
Frame bgra_frame(
    const Frame& source
) {
    auto result = bgra_frame(
        source.view(),
        source.buffers
    );
    result.color_primaries = source.color_primaries;
    result.color_transfer = source.color_transfer;
    result.presentation_mirrored = source.presentation_mirrored;
    return result;
}

/**
 * Reads each pair of rows using the decoder's original plane strides.
 */
Frame bgra_frame(
    const xmax_video_frame& source,
    const std::weak_ptr<FrameBufferPool>& buffers
) {
    if (source.pixel_format == XMAX_BGRA)
        return Frame::copy(source);

    validate_frame(source);

    Frame result;
    result.buffers = buffers;
    result.width = source.width;
    result.height = source.height;
    result.timestamp_us = source.timestamp_us;
    result.strides[0] = size_t(result.width) * 4;
    result.prepare_plane(
        0,
        result.strides[0] * result.height
    );

    for (uint32_t y = 0; y < source.height; y += 2) {
        const auto* y0 = source.planes[0] + y * source.strides[0];
        const auto* y1 = y0 + source.strides[0];
        const auto* u = source.planes[1] + y / 2 * source.strides[1];
        auto* output0 = result.planes[0].data() + y * result.strides[0];
        auto* output1 = output0 + result.strides[0];
        if (source.pixel_format == XMAX_NV12) {
            convert_yuv_rows<true>(
                y0,
                y1,
                u,
                nullptr,
                output0,
                output1,
                source.width
            );
        } else {
            convert_yuv_rows<false>(
                y0,
                y1,
                u,
                source.planes[2] + y / 2 * source.strides[2],
                output0,
                output1,
                source.width
            );
        }
    }

    return result;
}

/**
 * Preserves the camera timestamp, color tags and mirror setting across rotation.
 */
Frame rotate_camera_frame(
    Frame frame,
    unsigned degrees
) {
    if (degrees != 90 && degrees != 180 && degrees != 270)
        return frame;

    Frame result;
    result.buffers = frame.buffers;
    result.format = frame.format;
    result.width = degrees == 180 ? frame.width : frame.height;
    result.height = degrees == 180 ? frame.height : frame.width;
    result.timestamp_us = frame.timestamp_us;
    result.presentation_mirrored = frame.presentation_mirrored;
    result.color_primaries = frame.color_primaries;
    result.color_transfer = frame.color_transfer;

    if (frame.format == XMAX_NV12) {
        rotate_plane<1>(
            frame,
            result,
            0,
            degrees
        );
        rotate_plane<2>(
            frame,
            result,
            1,
            degrees
        );
    } else {
        rotate_plane<4>(
            frame,
            result,
            0,
            degrees
        );
    }
    return result;
}

} // namespace xmax::detail
