//
//  frame_conversion_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Foundation/Media/FrameConverter.hpp"
#include "Media/MediaController.hpp"
#include "Media/Video/VideoFrameScaler.hpp"
#include "Media/Video/VideoPlaneResampler.hpp"
#include "Render/Video/RemoteMediaFrameDispatcher.hpp"
#include "Service/Media/MediaService.hpp"
#include "TestSupport.hpp"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <thread>

/**
 * 构造具有独立存储的测试帧，保留像素格式和字节步幅。
 */
static Frame native_frame(uint32_t width, uint32_t height, xmax_pixel_format format, int64_t timestamp) {
    Frame frame;
    frame.width = width;
    frame.height = height;
    frame.format = format;
    frame.timestamp_us = timestamp;
    const int planes = format == XMAX_BGRA ? 1 : (format == XMAX_NV12 ? 2 : 3);

    for (int p = 0; p < planes; ++p) {
        const auto rows = p == 0 ? height : height / 2;
        frame.strides[p] =
            format == XMAX_BGRA ? width * 4 : (p == 0 || format == XMAX_NV12 ? width : width / 2);
        frame.planes[p].assign(frame.strides[p] * rows, p == 0 ? 235 : 128);
    }

    return frame;
}

/**
 * 将测试帧按原生采集回调交付，避免依赖硬件或网络。
 */
struct CaptureProbe {

    Frame first;

    CaptureCallbacks callbacks;
};

struct ProbeCamera final : CameraCapture {
    std::shared_ptr<CaptureProbe> probe;

    explicit ProbeCamera(std::shared_ptr<CaptureProbe> value) : probe(std::move(value)) {
    }

    std::vector<CameraDevice> devices() override {
        return {{"native", "Native camera", true}};
    }

    void start(const std::string&, xmax_video_format, CaptureCallbacks callbacks, const Cancel&) override {
        probe->callbacks = std::move(callbacks);
        probe->callbacks.frame(std::move(probe->first));
    }

    void stop() noexcept override {
        probe->callbacks = {};
    }
};

/**
 * 横向采集帧在预览和发布前使用同一份竖向居中裁切；尺寸匹配时复用原像素。
 */
static void camera_output_format(xmax_pixel_format pixel_format) {
    auto probe = std::make_shared<CaptureProbe>();
    probe->first = native_frame(18, 32, pixel_format, 1);
    const auto* first_pixels = probe->first.planes[0].data();
    const auto first_stride = probe->first.strides[0];
    MediaController media([probe] { return std::make_unique<ProbeCamera>(probe); });
    Frame preview;
    media.external().preview([&](Frame frame) { preview = std::move(frame); });
    media.prepare_camera("native", {18, 32, 30}, [](Error error) { throw error; }, [] { return false; });

    CHECK(preview.width == 18 && preview.height == 32);
    CHECK(preview.format == pixel_format && preview.timestamp_us == 1);
    CHECK(preview.planes[0].data() == first_pixels && preview.strides[0] == first_stride);

    const uint8_t* published = nullptr;
    media.external().start([&](const Frame& frame) {
        CHECK(frame.width == 18 && frame.height == 32 && frame.format == pixel_format);
        CHECK(frame.timestamp_us == 2 && frame.color_primaries == 1);
        published = frame.planes[0].data();
    });
    auto next = native_frame(32, 18, pixel_format, 2);
    next.color_primaries = 1;
    const auto pixel_size = pixel_format == XMAX_BGRA ? 4u : 1u;
    for (uint32_t y = 0; y < next.height; ++y)
        for (uint32_t x = 0; x < next.width; ++x)
            next.planes[0][y * next.strides[0] + x * pixel_size] = uint8_t(x * 6);
    probe->callbacks.frame(std::move(next));
    CHECK(published && preview.planes[0].data() == published);
    CHECK(preview.width == 18 && preview.height == 32 && preview.color_primaries == 1);
    const auto* center_row = preview.planes[0].data() + 16 * preview.strides[0];
    CHECK(center_row[0] >= 54 && center_row[17 * pixel_size] <= 114);
    CHECK(center_row[17 * pixel_size] > center_row[0]);

    media.close();
    media.prepare_external({18, 32, 30});
    const auto mismatched = native_frame(32, 18, pixel_format, 3);
    expect_error(XMAX_INVALID_ARGUMENT, [&] { media.external().push(mismatched.view()); });
}

/**
 * 模型尺寸用于摄像头编码和生成画布，1080p 兼容参数映射至支持的尺寸。
 */
static void model_formats() {
    for (const auto& preset : MediaService::formats) {
        const auto input = MediaService::camera_input(preset);
        const auto canvas = MediaService::generation(input);
        CHECK(input.width == preset.width && input.height == preset.height);
        CHECK(canvas.width == preset.width && canvas.height == preset.height);
    }

    CHECK(MediaService::camera_input({1920, 1080, 24}).height == 1080);
    CHECK(MediaService::camera_input({1080, 1920, 24}).width == 1080);
    expect_error(XMAX_INVALID_ARGUMENT, [] { MediaService::camera_input({1920, 1024, 24}); });
    expect_error(XMAX_INVALID_ARGUMENT, [] { MediaService::camera_input({1024, 1920, 24}); });
    CHECK(RealtimeModelDefinition::preset({1920, 1024, 24}) == XMAX_CAMERA_PRESET_NONE);
    CHECK(MediaService::camera_input({1080, 1920, 24}).fps == 24);
    CHECK(MediaService::camera_input({1080, 1920, 120}).fps == 120);
    CHECK(MediaService::input({1920, 1024, 30}).height == 1024);
    const auto portrait = MediaService::generation({1024, 1920, 30});
    CHECK(portrait.width == 1080 && portrait.height == 1920);
    const auto square = MediaService::generation({800, 800, 30});
    CHECK(square.width == 1408 && square.height == 1408);
    const auto landscape = MediaService::generation({640, 480, 30});
    CHECK(landscape.width == 1536 && landscape.height == 1152);
    expect_error(XMAX_INVALID_ARGUMENT, [] { MediaService::camera_input({640, 480, 30}); });
}

/**
 * 颜色转换仅供呈现使用，转换前后的宽高和时间戳保持一致。
 */
static void render_conversion() {
    for (auto format : {XMAX_NV12, XMAX_I420}) {
        auto source = native_frame(4, 2, format, 7);
        const auto rgb = bgra_frame(source);
        CHECK(rgb.width == 4 && rgb.height == 2 && rgb.timestamp_us == 7);
        CHECK(rgb.format == XMAX_BGRA && rgb.planes[0][0] >= 254 && rgb.planes[0][3] == 255);
    }
}

/**
 * Checks every even remainder of a 16-pixel block with no padding after the last row.
 */
static void conversion_preserves_pixels_with_padded_planes() {
    for (auto format : {XMAX_NV12, XMAX_I420})
        for (uint32_t width = 2; width <= 34; width += 2) {
            auto source = native_frame(width, 6, format, 19);
            source.presentation_mirrored = true;
            source.color_primaries = 9;
            source.color_transfer = 16;
            for (unsigned plane = 0; plane < (format == XMAX_NV12 ? 2u : 3u); ++plane) {
                const auto padding = 7 + 2 * plane;
                const auto rows = plane == 0 ? source.height : source.height / 2;
                source.strides[plane] += padding;
                source.planes[plane].resize(source.strides[plane] * rows - padding);
                for (size_t index = 0; index < source.planes[plane].size(); ++index)
                    source.planes[plane][index] = uint8_t(index * 73 + plane * 59);
            }
            const auto converted = bgra_frame(source);
            CHECK(converted.timestamp_us == source.timestamp_us && converted.presentation_mirrored);
            CHECK(converted.color_primaries == 9 && converted.color_transfer == 16);
            for (uint32_t y = 0; y < source.height; ++y) for (uint32_t x = 0; x < width; ++x) {
                const int luma = int(source.planes[0][y * source.strides[0] + x]) - 16;
                const auto uv = y / 2 * source.strides[1] + (format == XMAX_NV12 ? x & ~1u : x / 2);
                const int u = int(source.planes[1][uv]) - 128;
                const int v = int(format == XMAX_NV12 ? source.planes[1][uv + 1]
                    : source.planes[2][y / 2 * source.strides[2] + x / 2]) - 128;
                const auto* pixel = converted.planes[0].data() + y * converted.strides[0] + x * 4;
                CHECK(pixel[0] == std::clamp((298 * luma + 516 * u + 128) >> 8, 0, 255));
                CHECK(pixel[1] == std::clamp((298 * luma - 100 * u - 208 * v + 128) >> 8, 0, 255));
                CHECK(pixel[2] == std::clamp((298 * luma + 409 * v + 128) >> 8, 0, 255));
                CHECK(pixel[3] == 255);
            }
        }
}

/**
 * Checks signed rounding and saturation against the scalar tail for every luma value.
 */
static void conversion_matches_scalar_tail() {
    // Exercise a full block, an eight-pixel block and a scalar pair in the same row.
    constexpr uint32_t width = 16 + 8 + 2;
    for (auto format : {XMAX_NV12, XMAX_I420}) {
        auto source = native_frame(width, 2, format, 17);
        for (unsigned chroma : {0u, 1u, 63u, 127u, 128u, 129u, 254u, 255u}) {
            for (unsigned plane : {1u, 2u})
                std::fill(source.planes[plane].begin(), source.planes[plane].end(), uint8_t(chroma));

            for (unsigned y = 0; y < 256; ++y) {
                std::fill_n(source.planes[0].data(), width, uint8_t(y));
                std::fill_n(source.planes[0].data() + source.strides[0], width, uint8_t(255 - y));
                const auto output = bgra_frame(source);
                for (size_t row = 0; row < 2; ++row) {
                    const auto* pixels = output.planes[0].data() + row * output.strides[0];
                    const auto* scalar = pixels + 4 * (width - 2);
                    for (size_t x = 0; x < width - 2; ++x)
                        CHECK(std::equal(pixels + 4 * x, pixels + 4 * x + 4, scalar));
                }
            }
        }
    }
}

/**
 * Checks packed, padded and bottom-up camera surfaces without padding past the last pixel.
 */
static void camera_rgb32_preserves_color() {
    constexpr uint32_t height = 7;
    for (uint32_t width : {2u, 4u, 6u, 16u, 18u, 66u, 1920u}) {
        const size_t bytes = width * 4;
        for (size_t padding : {0u, 7u}) {
            const auto pitch = bytes + padding;
            std::vector<uint8_t> source(pitch * height - padding);
            for (size_t i = 0; i < source.size(); ++i)
                source[i] = uint8_t(i * 71 + i / 29);

            for (bool inverted : {false, true}) {
                std::vector<uint8_t> actual(bytes * height);
                const auto* first = source.data() + (inverted ? (height - 1) * pitch : 0);
                copy_camera_rgb32(
                    first,
                    inverted ? -ptrdiff_t(pitch) : ptrdiff_t(pitch),
                    actual.data(),
                    width,
                    height
                );
                for (uint32_t y = 0; y < height; ++y) {
                    const auto* row = source.data() + (inverted ? height - 1 - y : y) * pitch;
                    for (size_t x = 0; x < bytes; ++x)
                        CHECK(actual[y * bytes + x] == (x % 4 == 3 ? 255 : row[x]));
                }
            }
        }
    }
}

static void external_center_crop() {
    auto bgra = native_frame(8, 4, XMAX_BGRA, 10);
    for (size_t y = 0; y < bgra.height; ++y)
        for (size_t x = 0; x < bgra.width; ++x)
            bgra.planes[0][y * bgra.strides[0] + 4 * x] = uint8_t(20 * x);
    const auto square = copy_scaled_video_frame(bgra.view(), {4, 4, 30}, true);
    CHECK(square.timestamp_us == 10 && square.planes[0][0] == 40 && square.planes[0][12] == 100);
    const auto scaled = copy_scaled_video_frame(bgra.view(), {2, 2, 30}, true);
    CHECK(scaled.planes[0][0] > 40 && scaled.planes[0][0] < 60);
    CHECK(scaled.planes[0][4] > 80 && scaled.planes[0][4] < 100);

    auto yuv = native_frame(8, 4, XMAX_I420, 11);
    yuv.planes[1] = {20, 40, 60, 80, 20, 40, 60, 80};
    yuv.planes[2] = {25, 45, 65, 85, 25, 45, 65, 85};
    const auto nv12 = copy_scaled_video_frame(yuv.view(), {4, 4, 30}, true);
    CHECK(nv12.format == XMAX_NV12 && nv12.planes[1] == std::vector<uint8_t>({40, 45, 60, 65, 40, 45, 60, 65}));
}

static void corrects_camera_pixel_orientation() {
    auto frame = native_frame(4, 2, XMAX_BGRA, 123);
    for (uint8_t i = 0; i < 8; ++i)
        frame.planes[0][i * 4] = i;
    const auto rotated = rotate_camera_frame(std::move(frame), 90);
    CHECK(rotated.width == 2 && rotated.height == 4 && rotated.timestamp_us == 123);
    const std::array<uint8_t, 8> expected{4, 0, 5, 1, 6, 2, 7, 3};
    for (size_t i = 0; i < expected.size(); ++i)
        CHECK(rotated.planes[0][i * 4] == expected[i]);

    auto nv12 = native_frame(4, 2, XMAX_NV12, 124);
    nv12.planes[0] = {0, 1, 2, 3, 4, 5, 6, 7};
    nv12.planes[1] = {11, 12, 21, 22};
    const auto rotated_nv12 = rotate_camera_frame(std::move(nv12), 270);
    CHECK(rotated_nv12.format == XMAX_NV12 && rotated_nv12.width == 2 && rotated_nv12.height == 4);
    CHECK(rotated_nv12.planes[0] == std::vector<uint8_t>({3, 7, 2, 6, 1, 5, 0, 4}));
    CHECK(rotated_nv12.planes[1] == std::vector<uint8_t>({21, 22, 11, 12}));
}

static void rotates_padded_camera_planes(uint32_t source_width, uint32_t source_height) {
    for (auto format : {XMAX_NV12, XMAX_BGRA}) {
        auto frame = native_frame(source_width, source_height, format, 125);
        frame.presentation_mirrored = true;
        frame.color_primaries = 9;
        frame.color_transfer = 16;
        const auto planes = format == XMAX_NV12 ? 2u : 1u;
        for (unsigned p = 0; p < planes; ++p) {
            frame.strides[p] += 7;
            auto& bytes = frame.planes[p];
            // No trailing padding is accessible on the final row.
            bytes.resize(frame.strides[p] * (p == 0 ? frame.height : frame.height / 2) - 7);
            for (size_t i = 0; i < bytes.size(); ++i)
                bytes[i] = uint8_t(i * 73 + i / 251);
        }

        for (unsigned angle : {90u, 180u, 270u}) {
            const auto output = rotate_camera_frame(frame, angle);
            CHECK(output.width == (angle == 180 ? frame.width : frame.height));
            CHECK(output.height == (angle == 180 ? frame.height : frame.width));
            CHECK(output.format == format && output.timestamp_us == 125 && output.presentation_mirrored);
            CHECK(output.color_primaries == 9 && output.color_transfer == 16);
            for (unsigned p = 0; p < planes; ++p) {
                const auto bytes = format == XMAX_BGRA ? 4u : (p == 0 ? 1u : 2u);
                const auto width = p == 0 ? output.width : output.width / 2;
                const auto height = p == 0 ? output.height : output.height / 2;
                CHECK(output.strides[p] == width * bytes);
                CHECK(output.planes[p].size() == output.strides[p] * height);
                for (size_t y = 0; y < height; ++y) {
                    for (size_t x = 0; x < width; ++x) {
                        const auto sx = angle == 90 ? y : (angle == 180 ? width - 1 - x : height - 1 - y);
                        const auto sy = angle == 90 ? width - 1 - x : (angle == 180 ? height - 1 - y : x);
                        const auto* src = frame.planes[p].data() + sy * frame.strides[p] + sx * bytes;
                        const auto* dst = output.planes[p].data() + y * output.strides[p] + x * bytes;
                        CHECK(std::equal(src, src + bytes, dst));
                    }
                }
            }
        }
    }
}

/**
 * Compares batched filtering with single-row filtering across batch and column boundaries.
 *
 * @param[in] width The active source width, excluding row padding.
 * @param[in] height The number of rows available to the horizontal filter.
 */
static void resamples_padded_rows_and_partial_blocks(
    uint32_t width,
    uint32_t height
) {
    for (size_t channels : {1u, 2u, 4u}) {
        const auto stride = width * channels + 7;
        std::vector<uint8_t> source(stride * height);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = uint8_t(i * 77 + i / 3 + i * (i / stride));

        // Misalign the first row and leave no padding after the last sample.
        const auto* input = source.data() + 7;
        for (uint32_t target : {1u, 9u, 16u, 17u, 34u}) {
            constexpr uint8_t guard = 0xa5;
            std::vector<uint8_t> expected(target * height * channels);
            std::vector<uint8_t> actual(expected.size() + 2, guard);
            resample_video_plane(
                input,
                stride,
                width,
                height,
                actual.data() + 1,
                target,
                height,
                channels
            );
            CHECK(actual.front() == guard && actual.back() == guard);

            // A single source row always uses the scalar horizontal filter.
            for (size_t y = 0; y < height; ++y)
                resample_video_plane(
                    input + y * stride,
                    stride,
                    width,
                    1,
                    expected.data() + y * target * channels,
                    target,
                    1,
                    channels
                );
            CHECK(std::equal(expected.begin(), expected.end(), actual.begin() + 1));
        }
    }
}

static void preserves_vertical_filter_rows() {
    // Compare the rolling vertical cache against the same 1D filter applied to one row.
    constexpr uint32_t height = 47, width = 19;
    std::array<uint8_t, height> column{};
    std::array<uint8_t, height * width> rows{};
    for (size_t y = 0; y < height; ++y) {
        column[y] = uint8_t(53 * y);
        std::fill_n(rows.data() + y * width, width, column[y]);
    }
    for (uint32_t target : {9u, 31u, 72u}) {
        std::vector<uint8_t> expected(target);
        std::vector<uint8_t> actual(width * target);
        resample_video_plane(column.data(), height, height, 1, expected.data(), target, 1, 1);
        resample_video_plane(rows.data(), width, width, height, actual.data(), width, target, 1);
        for (size_t i = 0; i < actual.size(); ++i)
            CHECK(actual[i] == expected[i / width]);
    }
}

/**
 * Compares each output byte with a column filtered independently across SIMD block boundaries.
 *
 * @param[in] width The active width in samples, excluding row padding.
 * @param[in] channels The number of bytes per sample.
 */
static void vertical_blocks_match_scalar_columns(
    uint32_t width,
    size_t channels
) {
    constexpr uint32_t height = 47;
    const auto row_bytes = width * channels;
    const auto stride = row_bytes + 7;
    std::vector<uint8_t> rows(stride * (height - 1) + row_bytes);
    for (size_t y = 0; y < height; ++y)
        for (size_t x = 0; x < row_bytes; ++x)
            rows[y * stride + x] = uint8_t(53 * y + 71 * x + x * y);

    for (uint32_t target : {9u, 31u, 72u}) {
        constexpr uint8_t guard = 0xa5;
        std::vector<uint8_t> actual(row_bytes * target + 2, guard);
        resample_video_plane(
            rows.data(),
            stride,
            width,
            height,
            actual.data() + 1,
            width,
            target,
            channels
        );
        CHECK(actual.front() == guard && actual.back() == guard);

        // A single column takes the scalar vertical path, including the final rounding step.
        std::vector<uint8_t> expected(target);
        for (size_t x = 0; x < row_bytes; ++x) {
            resample_video_plane(
                rows.data() + x,
                stride,
                1,
                height,
                expected.data(),
                1,
                target,
                1
            );
            for (size_t y = 0; y < target; ++y)
                CHECK(actual[1 + y * row_bytes + x] == expected[y]);
        }
    }
}

static void reuses_only_released_camera_planes() {
    auto pool = std::make_shared<FrameBufferPool>();
    std::weak_ptr<FrameBufferPool> lifetime = pool;
    auto source = native_frame(70, 66, XMAX_NV12, 777);
    source.buffers = pool;
    auto held = std::make_shared<Frame>(bgra_frame(source));
    auto view = held->view();
    const auto saved = held->planes[0];
    auto copy = *held;
    CHECK(copy.planes[0].data() != view.planes[0]);

    const uint8_t* reusable = nullptr;
    for (int i = 0; i < 16; ++i) {
        source.timestamp_us++;
        std::fill(source.planes[0].begin(), source.planes[0].end(), uint8_t(16 + i));
        auto preview = bgra_frame(source);
        CHECK(preview.timestamp_us == source.timestamp_us);
        CHECK(preview.planes[0] == bgra_frame(source.view()).planes[0]);
        CHECK(preview.planes[0].data() != view.planes[0]);
        if (reusable)
            CHECK(preview.planes[0].data() == reusable);
        reusable = preview.planes[0].data();
    }
    CHECK(held->planes[0] == saved && copy.planes[0] == saved);

    auto retained = bgra_frame(source);
    std::thread release([owner = std::move(held)]() mutable { owner.reset(); });
    release.join();
    auto reused = bgra_frame(source);
    CHECK(reused.planes[0].data() == view.planes[0]);
    CHECK(reused.planes[0] == retained.planes[0]);
    pool.reset();
    CHECK(lifetime.expired());
    CHECK(copy.planes[0] == saved && reused.planes[0] == retained.planes[0]);
}

static void reuses_camera_processing_planes() {
    auto pool = std::make_shared<FrameBufferPool>();
    for (auto format : {XMAX_NV12, XMAX_BGRA}) {
        auto input = native_frame(70, 66, format, 1);
        for (unsigned pass = 0; pass < 12; ++pass) {
            for (auto& plane : input.planes)
                for (size_t i = 0; i < plane.size(); ++i)
                    plane[i] = uint8_t(37 * i + pass * 11);
            Frame frame;
            frame.format = format;
            frame.width = input.width;
            frame.height = input.height;
            frame.buffers = pool;
            for (unsigned p = 0; p < (format == XMAX_NV12 ? 2u : 1u); ++p) {
                frame.strides[p] = input.strides[p];
                frame.prepare_plane(p, input.planes[p].size());
                std::copy(input.planes[p].begin(), input.planes[p].end(), frame.planes[p].begin());
            }

            const xmax_video_format target{pass % 2 ? 50u : 34u, 42, 30};
            auto scaled = copy_scaled_video_frame(frame.view(), target, false, true, frame.buffers);
            CHECK(scaled.buffers.lock() == pool);
            const auto angle = (pass % 3 + 1) * 90;
            auto rotated = rotate_camera_frame(std::move(scaled), angle);
            CHECK(rotated.buffers.lock() == pool);
            const auto reference =
                rotate_camera_frame(copy_scaled_video_frame(input.view(), target, false), angle);
            for (unsigned p = 0; p < 3; ++p) {
                CHECK(rotated.strides[p] == reference.strides[p]);
                CHECK(rotated.planes[p] == reference.planes[p]);
            }
        }
    }
}

static void reuses_local_callback_planes(xmax_pixel_format format, bool use_camera_pool) {
    using Packet = std::shared_ptr<const RemoteMediaFrame>;
    std::mutex gate;
    std::condition_variable ready;
    Packet received;
    RemoteMediaFrameDispatcher dispatcher;
    auto camera = use_camera_pool ? std::make_shared<FrameBufferPool>() : nullptr;
    dispatcher.bind(1);
    dispatcher.local_listener([&](Packet packet) {
        std::lock_guard lock(gate);
        received = std::move(packet);
        ready.notify_one();
    });
    const auto revision = dispatcher.local_revision();
    CHECK(revision != 0);

    auto source = native_frame(34, 18, format, 0);
    source.buffers = camera;
    for (unsigned p = 0; p < 3; ++p) {
        if (source.planes[p].empty())
            continue;
        source.strides[p] += 5;
        source.planes[p].resize(source.strides[p] * (p == 0 ? source.height : source.height / 2) - 5);
    }

    Packet held;
    std::vector<uint8_t> original;
    std::weak_ptr<FrameBufferPool> observed;
    const uint8_t* reusable = nullptr;
    for (int64_t i = 0; i < 8; ++i) {
        source.timestamp_us = 100 + i;
        for (auto& plane : source.planes)
            for (size_t n = 0; n < plane.size(); ++n)
                plane[n] = uint8_t(n * 31 + 43 * i);
        const auto expected = bgra_frame(source.view());
        const auto task = "task-" + std::to_string(i);
        dispatcher.local_video(source, revision, task, i);
        for (auto& plane : source.planes)
            std::fill(plane.begin(), plane.end(), 0);

        std::unique_lock lock(gate);
        CHECK(ready.wait_for(lock, std::chrono::seconds(2), [&] { return received != nullptr; }));
        auto packet = std::move(received);
        lock.unlock();
        const auto& pixels = *packet->video;
        CHECK(packet->stream_id == revision && packet->presentation_time.value == source.timestamp_us);
        CHECK(pixels.format == XMAX_BGRA && pixels.strides[0] == expected.strides[0]);
        CHECK(pixels.timestamp_us == source.timestamp_us && pixels.planes[0] == expected.planes[0]);
        CHECK(pixels.metadata.task_id == task && pixels.metadata.frame_id == i);
        CHECK(!pixels.buffers.expired());
        if (i == 0) {
            observed = pixels.buffers;
            if (camera)
                CHECK(observed.lock() == camera);
            held = packet;
            original = pixels.planes[0];
            // Seed one idle BGRA plane while the first callback frame is still retained.
            auto pool = observed.lock();
            auto idle = pool->acquire(original.size());
            reusable = idle.data();
            pool->release(std::move(idle));
        } else {
            if (i == 1)
                CHECK(reusable == pixels.planes[0].data());
            CHECK(observed.lock() == pixels.buffers.lock());
            CHECK(held->video->planes[0].data() != pixels.planes[0].data());
        }
    }

    dispatcher.local_listener({});
    CHECK(dispatcher.local_revision() == 0);
    dispatcher.shutdown();
    camera.reset();
    CHECK(observed.expired());
    CHECK(held->video->planes[0] == original);
    CHECK(held->video->metadata.task_id == "task-0" && held->video->metadata.frame_id == 0);
}

int main() {
    try {
        for (auto format : {XMAX_NV12, XMAX_I420, XMAX_BGRA}) {
            reuses_local_callback_planes(format, true);
            reuses_local_callback_planes(format, false);
        }
        reuses_only_released_camera_planes();
        reuses_camera_processing_planes();
        corrects_camera_pixel_orientation();
        for (auto width : {2u, 4u, 6u, 8u, 10u, 14u, 16u, 18u, 30u, 32u, 34u, 62u, 64u, 66u, 70u, 128u, 130u})
            for (auto height : {2u, 4u, 6u, 8u, 14u, 16u, 18u, 32u, 34u, 66u})
                rotates_padded_camera_planes(
                    width,
                    height
                );
        for (auto width : {3u, 4u, 5u, 6u, 19u, 20u})
            for (auto height : {3u, 4u, 7u, 8u, 9u, 12u, 15u, 16u, 17u, 23u, 31u, 32u, 39u})
                resamples_padded_rows_and_partial_blocks(
                    width,
                    height
                );
        preserves_vertical_filter_rows();
        for (size_t channels : {1u, 2u, 4u})
            for (auto width : {7u, 8u, 9u, 15u, 16u, 17u, 31u, 32u, 33u, 47u, 48u, 49u, 63u, 64u, 65u})
                vertical_blocks_match_scalar_columns(
                    width,
                    channels
                );
        model_formats();
        camera_output_format(XMAX_BGRA);
        camera_output_format(XMAX_NV12);
        camera_output_format(XMAX_I420);
        render_conversion();
        conversion_preserves_pixels_with_padded_planes();
        conversion_matches_scalar_tail();
        camera_rgb32_preserves_color();
        external_center_crop();
        std::cout << "Native frame ownership, dimensions, pixel formats and model presets passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
