//
//  TrtcVideoBuffer.hpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#pragma once

#include "Foundation/Media/VideoFrame.hpp"
#include <algorithm>
#include <cstring>

namespace xmax::detail {

/**
 * Packs external video into the contiguous I420 layout required by TRTC on Windows.
 */
inline void pack_trtc_video(
    const Frame& frame,
    bool mirror,
    std::vector<uint8_t>& buffer
) {
    const size_t width = frame.width;
    const size_t height = frame.height;
    require(
        width && height && !(width % 2) && !(height % 2), XMAX_MEDIA_ERROR, "Invalid TRTC video dimensions"
    );
    buffer.resize(width * height * 3 / 2);
    auto* y = buffer.data();
    auto* u = y + width * height;
    auto* v = u + width * height / 4;
    const auto copy = [mirror](uint8_t* dst, const uint8_t* src, size_t count) {
        if (mirror)
            std::reverse_copy(src, src + count, dst);
        else
            std::memcpy(dst, src, count);
    };
    if (frame.format == XMAX_BGRA) {
        // Limited-range BT.601, averaging each 2x2 block before chroma subsampling.
        for (size_t row = 0; row < height; row += 2) {
            for (size_t col = 0; col < width; col += 2) {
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
        copy(y + row * width, frame.planes[0].data() + row * frame.strides[0], width);
    for (size_t row = 0; row < height / 2; ++row) {
        const auto* chroma = frame.planes[1].data() + row * frame.strides[1];
        if (frame.format == XMAX_NV12) {
            for (size_t i = 0; i < width / 2; ++i) {
                const size_t x = mirror ? width / 2 - 1 - i : i;
                u[x] = chroma[2 * i];
                v[x] = chroma[2 * i + 1];
            }
        } else {
            copy(u, chroma, width / 2);
            copy(v, frame.planes[2].data() + row * frame.strides[2], width / 2);
        }
        u += width / 2;
        v += width / 2;
    }
}
} // namespace xmax::detail
