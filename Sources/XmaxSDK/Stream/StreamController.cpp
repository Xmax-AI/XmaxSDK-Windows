//
//  StreamController.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "Stream/StreamController.hpp"
#include "Foundation/Logging/XmaxLogger.hpp"
#include "Foundation/Runtime/RuntimeInfo.hpp"
#include "Stream/Encoding/EncodingBitratePolicy.hpp"
#include <atomic>
#include <chrono>
#include <mutex>

namespace xmax::detail {

/**
 * Isolates synchronous frame rejections from capture callbacks for one joined room.
 * A sustained rejection ends the connection through its original lifecycle callback.
 */
struct StreamController::Publication {

    /**
     * Tracks an uninterrupted run of rejections and limits diagnostics across runs.
     */
    struct Track {

        /**
         * The number of rejections since the last successful submission.
         */
        unsigned count = 0;

        /**
         * The start of the current run, valid while count is nonzero.
         */
        Clock::time_point first;

        /**
         * The earliest time to log another dropped frame for this track.
         */
        Clock::time_point next_warning;
    };

    /**
     * The transport retained by in-flight submissions.
     */
    std::shared_ptr<RtcManaging> rtc;

    /**
     * Reports a terminal error against the original connection revision.
     */
    std::function<void(Error)> failure;

    /**
     * Protects both tracks. RTC operations and lifecycle callbacks run outside this lock.
     */
    std::mutex mutex;

    /**
     * The rejection history for video frames.
     */
    Track video;

    /**
     * The rejection history for PCM packets.
     */
    Track audio;

    /**
     * Whether a sustained rejection has already been reported for this connection.
     */
    std::atomic<bool> failed{false};

    /**
     * Ends a rejection streak after a successful submission or an intentional publication pause.
     *
     * @param[in,out] track The history for the affected media type.
     */
    void reset(
        Track& track
    ) {
        std::lock_guard lock(mutex);
        track.count = 0;
    }

    /**
     * Drops isolated RTC rejections. Validation and capture errors retain their original handling.
     *
     * @tparam Send The synchronous adapter operation.
     * @param[in,out] track The history for the submitted media type.
     * @param[in] send Submits the borrowed frame once.
     */
    template <class Send>
    void submit(
        Track& track,
        Send send
    ) {
        if (failed)
            return;

        try {
            send(*rtc);
            reset(track);
        } catch (const Error& error) {
            if (error.code != XMAX_RTC_ERROR)
                throw;

            unsigned count;
            bool warn;
            bool terminal;
            {
                std::lock_guard lock(mutex);
                if (failed)
                    return;

                const auto now = Clock::now();
                count = ++track.count;
                if (count == 1)
                    track.first = now;
                // Require both a sustained outage and multiple attempts, regardless of frame rate.
                terminal = count >= 3 && now - track.first >= std::chrono::seconds(1);
                warn = terminal || now >= track.next_warning;
                if (warn)
                    track.next_warning = now + std::chrono::seconds(5);
                if (terminal)
                    failed = true;
            }

            if (warn) {
                XmaxLogger::write(
                    LogCategory::RTC,
                    terminal ? XMAX_LOG_ERROR : XMAX_LOG_WARNING,
                    [&](auto language) {
                        return XmaxLogger::localized(
                                   language,
                                   "RTC 送帧失败",
                                   "RTC frame submission failed"
                               ) +
                               " (" + provider_identifier(rtc->provider()) +
                               (&track == &audio ? ", audio, " : ", video, ") +
                               "consecutive=" + std::to_string(count) + ") " + error.what();
                    }
                );
            }
            if (terminal) {
                if (!failure)
                    throw;
                failure(error);
            }
        }
    }
};

/**
 * Leaves RTC, drains callbacks, and releases publication and signaling resources.
 */
StreamController::~StreamController() {
    stop();
}

VideoEncodingConfiguration StreamController::prepare(
    RtcProvider provider,
    xmax_video_format format,
    xmax_video_format generation_format
) {
    encoding_.provider(provider);
    format_ = format;
    generation_format_ = generation_format.width ? generation_format : format;

    if (!quality_.enabled) {
        quality_.up.level = quality_.down.level = 1;
    } else if (history_) {
        quality_.up.level = history_->read(false);
        quality_.down.level = history_->read(true);
    } else {
        quality_.up.level =
            Clock::now() - quality_saved_[0] >= std::chrono::hours(1) ? 2 : cached_quality_[0];
        quality_.down.level =
            Clock::now() - quality_saved_[1] >= std::chrono::hours(1) ? 2 : cached_quality_[1];
    }

    quality_.reset_samples();
    while (quality_.up.level > 1) {
        try {
            return uplink_encoding(quality_.up.level);
        } catch (const Error&) {
            --quality_.up.level;
        }
    }
    return uplink_encoding(quality_.up.level);
}

void StreamController::allocate() {
    require(!rtc_, XMAX_INVALID_STATE, "RTC transport already allocated");
    auto rtc = factory_();
    room_.bind(rtc);
    rtc_ = rtc;
    // Always receive pre-mix PCM. Only the shared player may drive a speaker.
    rtc->set_remote_audio_volume(0.f);
}

/**
 * Initializes the RTC engine while the server allocates the session.
 */
void StreamController::initialize_engine() {
    const std::string app_id(default_rtc_app_id(rtc_->provider()));
    rtc_->initialize_engine(app_id);
}

/**
 * Joins the room without enabling local audio or video.
 *
 * @param[in] connection The validated RTC credentials.
 * @param[in] callbacks Room callbacks retained until disconnection.
 * @param[in] cancel The cooperative cancellation predicate.
 */
void StreamController::join(
    const RtcSessionConnection& connection,
    RtcEventListener callbacks,
    const Cancel& cancel
) {
    require(
        rtc_.get() != nullptr,
        XMAX_INVALID_STATE,
        "Allocate an RTC backend before joining"
    );
    require(connection.provider() == rtc_->provider(), XMAX_SESSION_ERROR, "RTC adapter mismatch");
    rtc_->select_remote_user(connection.bot);
    publication_failure_ = callbacks.failure;
    room_.join(
        connection,
        std::move(callbacks),
        cancel
    );
}

/**
 * Enables media submission only after the provider accepts the selected tracks.
 *
 * @param[in] encoding The resolved uplink video settings.
 * @param[in] audio Whether this stream supplies PCM.
 */
void StreamController::publish(
    VideoEncodingConfiguration encoding,
    bool audio
) {
    require(
        room_.joined() && !publishing(),
        XMAX_INVALID_STATE,
        "Local publication requires an unused RTC connection"
    );
    auto publication = std::make_shared<Publication>();
    publication->rtc = rtc_;
    publication->failure = publication_failure_;
    rtc_->configure_video_encoding(encoding);
    rtc_->publish(audio);
    rtc_->observe_remote_media(true);
    std::atomic_store(
        &publication_,
        std::move(publication)
    );
    XmaxLogger::write(
        LogCategory::Stream,
        XMAX_LOG_INFO,
        [&](auto language) {
            return XmaxLogger::localized(
                       language,
                       "本地流已发布 (Local Stream Published)",
                       "Local Stream Published"
                   ) +
                   "\n└─ " +
                   std::to_string(format_.width) + " × " + std::to_string(format_.height) + " @ " +
                   std::to_string(format_.fps) + " fps, audio=" + (audio ? "on" : "off");
        }
    );
}

/**
 * Creates a task and sends start signaling before the startup deadline.
 *
 * @param[in] prompt The generation prompt, encoded as UTF-8.
 * @param[in] reference A reference image path or service-supported URL; empty omits the reference.
 * @param[in] face Whether to enable face restoration for generation.
 * @param[in] safety_check Whether to enable safety checks for the new task.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] deadline The startup deadline shared with result publication confirmation.
 */
void StreamController::start(
    const std::string& prompt,
    const std::string& reference,
    bool face,
    bool safety_check,
    const Cancel& cancel,
    Clock::time_point deadline
) {
    require(
        publishing(),
        XMAX_INVALID_STATE,
        "Publish a local stream before generation"
    );
    rtc_->unsubscribe_remote_video();
    room_.task = task_id();
    rtc_->set_video_task(room_.task);
    try {
        room_.send(
            generation_message(
                "start",
                prompt,
                reference,
                face,
                safety_check
            ),
            cancel,
            {},
            deadline
        );
    } catch (...) {
        rtc_->set_video_task({});
        throw;
    }
}

/**
 * Waits for the selected result user's published video after start signaling.
 *
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] deadline The startup deadline shared with the start send.
 */
void StreamController::wait_remote(const Cancel& cancel, Clock::time_point deadline) {
    rtc_->subscribe_remote_video(cancel, deadline);
}

void StreamController::activate_result_audio() {
    rtc_->subscribe_remote_audio(true);
}

/**
 * Sends updated generation conditions using the current task identifier.
 *
 * @param[in] prompt The generation prompt, encoded as UTF-8.
 * @param[in] reference A reference image path or service-supported URL; empty omits the reference.
 * @param[in] face Whether to enable face restoration for generation.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 * @param[in] maintain The maintenance callback invoked while waiting or throttled; empty omits
 * maintenance.
 */
void StreamController::update(
    const std::string& prompt,
    const std::string& reference,
    bool face,
    const Cancel& cancel,
    const std::function<void()>& maintain
) {
    require(
        room_.joined() && !room_.task.empty(),
        XMAX_INVALID_STATE,
        "No generation is active"
    );
    room_.send(
        generation_message(
            "change_condition",
            prompt,
            reference,
            face
        ),
        cancel,
        maintain
    );
}

/**
 * Sends RTC room keepalive signaling for the current task.
 *
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 */
void StreamController::heartbeat(
    const Cancel& cancel
) {
    require(
        room_.joined(),
        XMAX_INVALID_STATE,
        "No RTC room is connected"
    );
    room_.send(
        room_event(
            "heartbeat",
            room_.connection
        ),
        cancel
    );
}

/**
 * Stops generation while retaining the RTC connection.
 *
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 */
void StreamController::stop_generation(
    const Cancel& cancel
) {
    require(
        room_.joined(),
        XMAX_INVALID_STATE,
        "No RTC room is connected"
    );
    room_.cancel_commands();
    rtc_->set_video_task({});
    const auto task = std::exchange(room_.task, {});
    rtc_->unsubscribe_remote_video();
    std::exception_ptr audio_failure;
    try {
        rtc_->subscribe_remote_audio(false);
    } catch (...) {
        audio_failure = std::current_exception();
    }
    if (!task.empty())
        room_.send(
            room_event(
                "stop",
                room_.connection,
                task
            ),
            cancel
        );
    if (audio_failure)
        std::rethrow_exception(audio_failure);
}

/**
 * Disconnects media-thread RTC access, leaves the room, and clears signaling state.
 */
void StreamController::stop() noexcept {
    room_.cancel_commands();
    if (rtc_)
        rtc_->set_video_task({});
    if (room_.joined() && !room_.task.empty()) {
        try {
            room_.send(
                room_event(
                    "stop",
                    room_.connection,
                    room_.task
                ),
                [] { return false; }
            );
        } catch (...) {
        }
    }
    std::atomic_store(
        &publication_,
        std::shared_ptr<Publication>{}
    );
    room_.leave();
    publication_failure_ = {};
    rtc_.reset();
    quality_.reset_samples();
}

/**
 * Publishes a frame using the active connection's video rejection history.
 *
 * @param[in] frame The frame or borrowed view to deliver; its pixels must remain valid until this
 * synchronous call returns.
 */
void StreamController::push(
    const Frame& frame
) {
    if (auto publication = std::atomic_load(&publication_))
        publication->submit(
            publication->video,
            [&](RtcManaging& rtc) { rtc.push_external_video_frame(frame); }
        );
}

void StreamController::audio_publication(
    bool enabled
) {
    if (!publishing())
        return;

    rtc_->publish_local_audio(enabled);
    if (!enabled) {
        if (auto publication = std::atomic_load(&publication_))
            publication->reset(publication->audio);
    }
}

void StreamController::push_audio(
    const ExternalAudioPacket& frame
) {
    if (auto publication = std::atomic_load(&publication_))
        publication->submit(
            publication->audio,
            [&](RtcManaging& rtc) { rtc.push_external_audio_frame(frame); }
        );
}

/**
 * Resolves native encoding parameters from the quality level and bitrate overrides.
 *
 * @param[in] level The quality level, in [1, 5].
 */
VideoEncodingConfiguration StreamController::uplink_encoding(
    int level
) const {
    return encoding_.resolve(
        format_,
        level
    );
}

/**
 * Validates and applies uplink bitrate limits and degradation preference.
 *
 * @param[in] value The uplink bitrate limits and degradation preference; see xmax_encoding_config for
 * units and special values.
 */
void StreamController::encoding(
    xmax_encoding_config value
) {
    encoding_.configure(
        value,
        format_,
        quality_.up.level,
        publishing() ? rtc_.get() : nullptr
    );
}

/**
 * Returns the current uplink and downlink quality levels and effective video formats.
 *
 * @return The adaptation setting, directional quality levels, and effective dimensions and frame rates.
 */
xmax_quality_status StreamController::quality() const {
    xmax_quality_status value{};
    value.struct_size = sizeof(value);
    value.adaptive_enabled = quality_.enabled;
    value.uplink_level = publishing() ? quality_.up.level : 0;
    value.downlink_level = publishing() ? quality_.down.level : 0;

    if (value.uplink_level) {
        value.uplink = quality_at(quality_.up.level, false);
        value.downlink = quality_at(quality_.down.level, true);
    }

    return value;
}

/**
 * Builds signaling from the active room, task identifier, and generation conditions.
 *
 * @param[in] event The room signaling event name.
 * @param[in] prompt The generation prompt, encoded as UTF-8.
 * @param[in] reference An optional generation reference image path or URL.
 * @param[in] face Whether to enable face restoration for generation.
 * @param[in] safety_check The safety setting for start signaling. Ignored for condition updates.
 *
 * @return The generation event JSON ready for room signaling.
 */
json StreamController::generation_message(
    const std::string& event,
    const std::string& prompt,
    const std::string& reference,
    bool face,
    bool safety_check
) const {
    const auto target = event == "start" ? quality_at(quality_.down.level, true) : xmax_video_format{};
    auto value = generation_event(
        event,
        room_.connection,
        room_.task,
        generation_format_,
        prompt,
        reference,
        face,
        safety_check,
        target
    );
    if (uint64_t(format_.width) * generation_format_.height == uint64_t(format_.height) * generation_format_.width)
        value["params"].erase("padding");

    return value;
}

/**
 * Updates directional network-quality policy and returns resulting quality or performance events.
 *
 * @param[in] direction The transport direction: 0 for uplink or 1 for downlink.
 * @param[in] network_quality The native network-quality value for this direction.
 * @param[in] sampled_at The sample's monotonic time in seconds; expired or duplicate samples are
 * ignored.
 * @param[in] cancel A cooperative cancellation predicate; true requests termination of the operation.
 *
 * @return The events triggered by this observation, or an empty collection if unchanged.
 */
std::vector<xmax_event> StreamController::observe_quality(
    int direction,
    int network_quality,
    double sampled_at,
    const Cancel& cancel
) {
    if (!quality_.enabled || !room_.joined() || room_.task.empty() || direction < 0 || direction > 1)
        return {};

    auto& policy = direction ? quality_.down : quality_.up;
    const double now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    auto proposal = policy.observe(
        network_quality,
        sampled_at,
        now,
        [this, direction, &policy](int candidate) {
            const auto current = quality_at(policy.level, direction != 0);
            const auto next = quality_at(candidate, direction != 0);
            if (current.width == next.width && current.height == next.height && current.fps == next.fps)
                return false;
            try {
                if (!direction)
                    uplink_encoding(candidate);
                return true;
            } catch (const Error&) {
                return false;
            }
        }
    );

    if (!proposal)
        return {};

    try {
        return {set_quality(
            direction,
            *proposal,
            cancel
        )};
    } catch (const Error& error) {
        policy.complete(
            *proposal,
            false,
            now
        );
        const auto previous = quality_at(policy.level, direction != 0);
        xmax_event event{};
        event.type = XMAX_EVENT_QUALITY_CHANGE;
        event.code = error.code;
        event.direction = direction;
        event.quality = policy.level;
        event.width = int(previous.width);
        event.height = int(previous.height);
        event.fps = int(previous.fps);
        return {event};
    }
}

/**
 * Applies your app's directional level, preserving the previous level on failure.
 *
 * @param[in] direction 0 for uplink; 1 for downlink.
 * @param[in] level The target quality level, in [1, 5].
 * @param[in] cancel The cooperative cancellation predicate.
 * @param[in] maintain The keepalive callback invoked while waiting to send signaling.
 *
 * @return The committed quality-change event.
 */
xmax_event StreamController::set_quality(
    int direction,
    int level,
    const Cancel& cancel,
    const std::function<void()>& maintain
) {
    require(
        (direction == 0 || direction == 1) && level >= 1 && level <= 5,
        XMAX_INVALID_ARGUMENT,
        "Invalid quality direction or level"
    );
    require(
        room_.joined() && !room_.task.empty(),
        XMAX_INVALID_STATE,
        "No generation is active"
    );
    require(
        !cancel(),
        XMAX_CANCELLED,
        "Quality adjustment cancelled"
    );

    auto& policy = direction ? quality_.down : quality_.up;
    const auto next = quality_at(level, direction != 0);

    if (level != policy.level) {
        if (direction) {
            const auto previous = quality_at(policy.level, true);
            if (next.width != previous.width || next.height != previous.height) {
                auto message = room_event("change_target_size", room_.connection, room_.task);
                const auto [minimum, maximum] = downlink_bitrate(next);
                message["params"] = {
                    {"target_size", json::array({next.width, next.height})},
                    {"min_bitrate", minimum},
                    {"max_bitrate", maximum}
                };
                room_.send(message, cancel, maintain);
            }
        } else {
            rtc_->configure_video_encoding(uplink_encoding(level));
        }

        policy.complete(
            level,
            true,
            std::chrono::duration<double>(Clock::now().time_since_epoch()).count()
        );
        if (quality_.enabled) {
            quality_saved_[direction] = Clock::now();
            cached_quality_[direction] = level;
            if (history_)
                history_->write(
                    level,
                    direction != 0
                );
        }
    }

    xmax_event event{};
    event.type = XMAX_EVENT_QUALITY_CHANGE;
    event.direction = direction;
    event.quality = level;
    event.width = int(next.width);
    event.height = int(next.height);
    event.fps = int(next.fps);
    event.bitrate_kbps = event.packet_loss_percent = event.e2e_ms = -1;
    return event;
}

} // namespace xmax::detail
