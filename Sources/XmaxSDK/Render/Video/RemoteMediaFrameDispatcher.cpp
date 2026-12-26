//
//  RemoteMediaFrameDispatcher.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Render/Video/RemoteMediaFrameDispatcher.hpp"
#include "Foundation/Media/Audio/AudioRenderer.hpp"
#include "Foundation/Media/FrameConverter.hpp"
#include <array>
#include <thread>

namespace xmax::detail {
namespace {
std::atomic<uint64_t> next_stream_id{0};

// Each listener has an independent serial queue. Only owned packets cross threads.
// The worker keeps the queue alive if the callback itself destroys the controller.
struct DeliveryQueue {
    std::mutex gate;
    std::condition_variable ready;
    RemoteMediaListener callback;
    std::deque<std::shared_ptr<RemoteMediaFrame>> packets;
    size_t bytes = 0;
    size_t in_flight = 0;
    bool stopping = false, busy = false;
    bool gap[2] = {true, true};
    std::array<uint32_t, 3> format{};
    std::optional<int64_t> last_video;

    void clear() {
        packets.clear();
        bytes = in_flight;
        gap[0] = gap[1] = true;
        last_video.reset();
    }

    void run(bool scheduled) {
        bool expired[2]{};
        for (;;) {
            std::shared_ptr<RemoteMediaFrame> frame;
            RemoteMediaListener handler;
            {
                std::unique_lock lock(gate);
                ready.wait(lock, [&] { return stopping || !packets.empty(); });
                if (stopping) return;
                frame = std::move(packets.front());
                packets.pop_front();
                // Check age at dispatch even if the producer has already gone quiet.
                // Immediate packets carry source PTS and are never aged against the host clock.
                if (scheduled) {
                    const bool video = !!frame->video;
                    if (playback_now_us() - frame->presentation_time.value >= 30000) {
                        bytes -= frame->byte_size();
                        expired[video] = true;
                        continue;
                    }
                    if (std::exchange(expired[video], false)) frame->discontinuous = true;
                }
                busy = true;
                in_flight = frame->byte_size();
                handler = callback;
            }
            try { handler(frame); } catch (...) { /* isolate application callbacks */ }
            {
                std::lock_guard lock(gate);
                bytes -= in_flight;
                busy = false;
                in_flight = 0;
            }
        }
    }
};
} // namespace

struct RemoteMediaFrameDispatcher::Delivery {
    const size_t max_packets, max_bytes;
    const bool scheduled;
    std::shared_ptr<DeliveryQueue> queue = std::make_shared<DeliveryQueue>();
    std::thread worker;

    Delivery(size_t packets, size_t bytes, bool playback)
        : max_packets(packets), max_bytes(bytes), scheduled(playback) {}
    ~Delivery() { shutdown(); }

    void shutdown() {
        RemoteMediaListener previous;
        {
            std::lock_guard lock(queue->gate);
            queue->stopping = true;
            queue->clear();
            previous = std::move(queue->callback);
        }
        queue->ready.notify_all();
        if (!worker.joinable()) return;
        if (worker.get_id() == std::this_thread::get_id()) worker.detach();
        else worker.join();
    }

    RemoteMediaListener replace(RemoteMediaListener value) {
        std::lock_guard lock(queue->gate);
        require(!queue->stopping, XMAX_INVALID_STATE, "Remote delivery is shutting down");
        if (value && !worker.joinable()) worker = std::thread([q = queue, playback = scheduled] { q->run(playback); });
        queue->clear();
        return std::exchange(queue->callback, std::move(value));
    }

    bool listening() const {
        std::lock_guard lock(queue->gate);
        return bool(queue->callback);
    }

    void clear() {
        std::lock_guard lock(queue->gate);
        queue->clear();
    }

    void push(std::shared_ptr<RemoteMediaFrame> frame) {
        auto& q = *queue;
        std::lock_guard lock(q.gate);
        if (!q.callback || q.stopping) return;
        const auto bytes = frame->byte_size();
        const bool video = !!frame->video;
        if (q.packets.size() + q.busy >= max_packets || bytes > max_bytes - q.bytes) {
            q.gap[video] = true;
            return;
        }
        if (video) {
            const auto& pixels = *frame->video;
            const std::array<uint32_t, 3> format{pixels.width, pixels.height, uint32_t(pixels.format)};
            if (q.last_video && (pixels.timestamp_us <= *q.last_video || format != q.format)) q.gap[1] = true;
            q.last_video = pixels.timestamp_us;
            q.format = format;
        }
        const bool gap = std::exchange(q.gap[video], false);
        frame->discontinuous = frame->discontinuous || gap;
        q.bytes += bytes;
        q.packets.push_back(std::move(frame));
        q.ready.notify_one();
    }
};

RemoteMediaFrameDispatcher::RemoteMediaFrameDispatcher(size_t maximum_packets, size_t maximum_bytes)
    : immediate_(std::make_unique<Delivery>(maximum_packets, maximum_bytes, false)),
      playback_(std::make_unique<Delivery>(maximum_packets, maximum_bytes, true)),
      local_(std::make_unique<Delivery>(maximum_packets, maximum_bytes, false)),
      player_([this](auto frame) { playback_->push(std::move(frame)); }) {
    require(maximum_packets && maximum_bytes, XMAX_INVALID_ARGUMENT, "Media queue limits must be positive");
}

RemoteMediaFrameDispatcher::~RemoteMediaFrameDispatcher() { shutdown(); }

void RemoteMediaFrameDispatcher::shutdown() {
    {
        std::lock_guard lock(ingress_);
        if (stopped_) return;
        stopped_ = true;
        stream_ = 0;
        local_revision_ = 0;
        local_buffers_.reset();
        ready_.notify_all();
    }
    player_.shutdown();
    immediate_->shutdown();
    playback_->shutdown();
    local_->shutdown();
}

RemoteMediaListener RemoteMediaFrameDispatcher::listener(RemoteMediaListener value, xmax_media_frame_delivery mode) {
    if (mode == XMAX_MEDIA_DELIVERY_PLAYBACK) return playback_->replace(std::move(value));
    std::lock_guard lock(ingress_);
    audio_timeline_.reset();
    return immediate_->replace(std::move(value));
}

bool RemoteMediaFrameDispatcher::has_listener() const {
    return immediate_->listening() || playback_->listening();
}

RemoteMediaListener RemoteMediaFrameDispatcher::local_listener(
    RemoteMediaListener value
) {
    RemoteMediaListener receiver;
    if (value) {
        receiver = [callback = std::move(value)](std::shared_ptr<const RemoteMediaFrame> packet) {
            // Only the local delivery worker owns these input pixels before the app receives them.
            if (packet->video->format != XMAX_BGRA) {
                auto pixels = bgra_frame(*packet->video);
                pixels.metadata = std::move(packet->video->metadata);
                // The temporary returns the planar input to its pool before the callback runs.
                std::swap(
                    *packet->video,
                    pixels
                );
            }
            callback(std::move(packet));
        };
    }
    std::lock_guard lock(ingress_);
    const bool enabled = stream_ && receiver;
    auto previous = local_->replace(std::move(receiver));
    local_buffers_.reset();
    local_revision_ = enabled ? ++next_stream_id : 0;
    return previous;
}

void RemoteMediaFrameDispatcher::local_video(
    const Frame& source,
    uint64_t revision,
    std::string_view task,
    int64_t id
) {
    if (!revision || revision != local_revision_ || task.empty() ||
        size_t(source.width) * source.height * 4 > local_->max_bytes)
        return;

    auto pool = source.buffers.lock();
    if (!pool) {
        std::lock_guard lock(ingress_);
        if (revision != local_revision_)
            return;
        if (!local_buffers_)
            local_buffers_ = std::make_shared<FrameBufferPool>();
        pool = local_buffers_;
    }

    auto packet = std::make_shared<RemoteMediaFrame>();
    packet->type = XMAX_MEDIA_VIDEO;
    packet->stream_id = revision;
    packet->presentation_time = {source.timestamp_us, 1000000};
    packet->discontinuous = false;
    packet->video = std::make_shared<Frame>(
        Frame::copy(
            source.view(),
            pool
        )
    );
    packet->video->metadata.task_id = task;
    packet->video->metadata.frame_id = id;

    std::lock_guard lock(ingress_);
    if (revision == local_revision_)
        local_->push(std::move(packet));
}

void RemoteMediaFrameDispatcher::rebind(uint64_t token, uint64_t stream) {
    std::lock_guard lock(ingress_);
    if (stopped_ || token < token_) return;
    token_ = token;
    stream_ = stream;
    received_ = false;
    audio_timeline_.reset();
    player_.bind(stream);
    immediate_->clear();
    playback_->clear();
    local_->clear();
    local_buffers_.reset();
    local_revision_ = stream && local_->listening() ? ++next_stream_id : 0;
    ready_.notify_all();
}

void RemoteMediaFrameDispatcher::bind(uint64_t token) { rebind(token, ++next_stream_id); }
void RemoteMediaFrameDispatcher::unbind(uint64_t token) { rebind(token, 0); }

void RemoteMediaFrameDispatcher::reset_first_frame() {
    std::lock_guard lock(ingress_);
    received_ = false;
}

void RemoteMediaFrameDispatcher::wait_ready(uint64_t token, Clock::time_point deadline, const Cancel& cancel) {
    std::unique_lock lock(ingress_);
    for (;;) {
        require(stream_ && token_ == token && !cancel(), XMAX_CANCELLED, "Result video binding was cleared");
        if (received_) return;
        require(Clock::now() < deadline, XMAX_TIMEOUT, "Remote video first frame timed out");
        ready_.wait_until(lock, std::min(deadline, Clock::now() + std::chrono::milliseconds(20)));
    }
}

void RemoteMediaFrameDispatcher::audio(AudioFrame frame, uint64_t token) {
    std::lock_guard lock(ingress_);
    if (!stream_ || token != token_) return;
    auto packet = std::make_shared<RemoteMediaFrame>();
    bool discontinuous = false;
    const bool timed = audio_timeline_.resolve(frame, packet->presentation_time, discontinuous);
    if (!timed) {
        if (frame.render_time_ms > 0 || !RemoteAudioTimeline::valid_pcm(frame)) return;
        // Only the player can anchor a missing native timestamp to arrival.
        frame.render_time_ms = 0;
    }
    packet->stream_id = stream_;
    packet->discontinuous = !timed || discontinuous;
    packet->duration = {frame.samples_per_channel, int32_t(frame.sample_rate)};
    packet->audio = std::move(frame);
    if (timed) immediate_->push(packet);
    player_.submit(packet);
}

void RemoteMediaFrameDispatcher::video(
    std::shared_ptr<Frame> frame,
    uint64_t token
) {
    if (frame && !frame->generation_confirmed)
        return;

    std::lock_guard lock(ingress_);
    if (!stream_ || token != token_)
        return;
    if (!frame || frame->timestamp_us < 0) {
        std::lock_guard queue_lock(immediate_->queue->gate);
        immediate_->queue->gap[1] = true;
        return;
    }

    auto packet = std::make_shared<RemoteMediaFrame>();
    packet->type = XMAX_MEDIA_VIDEO;
    packet->stream_id = stream_;
    packet->discontinuous = false;
    packet->presentation_time = {frame->timestamp_us, 1000000};
    packet->video = std::move(frame);
    immediate_->push(packet);
    player_.submit(packet);
    if (!std::exchange(received_, true))
        ready_.notify_all();
}
} // namespace xmax::detail
