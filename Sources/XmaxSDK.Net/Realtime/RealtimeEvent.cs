//
//  RealtimeEvent.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Runtime.InteropServices;
using Xmax.SDK.Interop;

namespace Xmax.SDK;

/// <summary>
/// A copied realtime event or state snapshot; Type determines which fields are meaningful.
/// </summary>
/// <param name="Type">The event category.</param>
/// <param name="State">The realtime state when the event or snapshot was produced.</param>
/// <param name="Code">The SDK result code; performance events use 1 for device limitation and 0 for recovery.</param>
/// <param name="Message">The diagnostic or status text.</param>
/// <param name="SessionId">The server session identifier, empty before session creation.</param>
/// <param name="TaskId">The generation task identifier, empty before generation starts.</param>
/// <param name="Reason">The state reason: 0 normal, 1 orientation change, 2 failure, or 3 absent.</param>
/// <param name="ApiCode">The service business error code, or 0 when absent.</param>
/// <param name="HttpStatus">The HTTP status code, or 0 when absent.</param>
/// <param name="Direction">The event transport direction: 0 uplink or 1 downlink.</param>
/// <param name="Width">The statistics video width, in pixels.</param>
/// <param name="Height">The statistics video height, in pixels.</param>
/// <param name="FramesPerSecond">The statistics video frame rate, in frames per second.</param>
/// <param name="BitrateKbps">The statistics video bitrate, in kbps.</param>
/// <param name="PacketLossPercent">The statistics video packet-loss percentage.</param>
/// <param name="Quality">The network-quality rating for statistics, or the selected quality level for quality-change events.</param>
/// <param name="EndToEndMilliseconds">The RTC end-to-end latency estimate, in milliseconds.</param>
/// <param name="Timing">The cumulative stage snapshot for a generation timing event.</param>
/// <remarks>
/// Unavailable metrics and unfinished timing stages are -1. A negative Code on timing events reports failed startup with elapsed time.
/// Used by the controller to route native snapshots to typed observations.
/// </remarks>
internal sealed record RealtimeEvent(
    RealtimeEventType Type,
    RealtimeConnectionState State,
    int Code,
    string Message,
    string SessionId,
    string TaskId,
    int Reason,
    int ApiCode,
    int HttpStatus,
    int Direction,
    int Width,
    int Height,
    int FramesPerSecond,
    int BitrateKbps,
    int PacketLossPercent,
    int Quality,
    int EndToEndMilliseconds,
    RealtimeLaunchTiming? Timing
)
{
    // Older runtimes return the original eight stages without the remote video details.
    private static readonly uint StageTimingSize = (uint)(
        Marshal.OffsetOf<xmax_event_info>(nameof(xmax_event_info.timing)).ToInt32() +
        Marshal.OffsetOf<xmax_realtime_timing>(nameof(xmax_realtime_timing.remote_publication_wait_ms)).ToInt32()
    );

    internal static unsafe RealtimeEvent From(xmax_event_info info)
    {
        var e = info.@event;
        return new((RealtimeEventType)e.type, (RealtimeConnectionState)e.state, e.code,
            e.type == (int)RealtimeEventType.State && info.error.code != 0
                ? NativeError.Text(info.error.message) : NativeError.Text(e.message),
            NativeError.Text(e.session_id), NativeError.Text(e.task_id),
            info.reason, info.error.api_code, info.error.http_status, e.direction, e.width, e.height, e.fps,
            e.bitrate_kbps, e.packet_loss_percent, e.quality, e.e2e_ms,
            e.type == (int)RealtimeEventType.Timing ? ReadTiming(in info) : null);
    }

    /// <summary>Reads only fields written by the loaded version of the native runtime.</summary>
    private static unsafe RealtimeLaunchTiming ReadTiming(in xmax_event_info info)
    {
        static double? Available(double milliseconds) => milliseconds >= 0 ? milliseconds : null;

        var value = info.@event;
        bool extended = info.struct_size >= StageTimingSize;
        bool details = info.struct_size >= sizeof(xmax_event_info);
        return new(
            Available(value.session_ms),
            Available(value.rtc_join_ms),
            Available(value.publish_ms),
            Available(value.first_frame_ms),
            Available(value.total_ms)
        )
        {
            RtcInitializationMilliseconds = extended ? Available(info.timing.rtc_initialization_ms) : null,
            LocalStreamPreparationMilliseconds = extended ? Available(info.timing.local_stream_preparation_ms) : null,
            StartSignalSubmissionMilliseconds = extended ? Available(info.timing.start_signal_submission_ms) : null,
            RemoteStreamWaitMilliseconds = extended ? Available(info.timing.remote_stream_wait_ms) : null,
            RemotePublicationWaitMilliseconds = details ? Available(info.timing.remote_publication_wait_ms) : null,
            RemoteSubscriptionRequestMilliseconds = details ? Available(info.timing.remote_subscription_request_ms) : null,
            IsRemoteSubscriptionReused = details && info.timing.remote_subscription_reused >= 0
                ? info.timing.remote_subscription_reused != 0 : null,
            FirstDecodedFrameMilliseconds = details ? Available(info.timing.first_decoded_frame_ms) : null,
            TaskFirstFrameConfirmationMilliseconds = details
                ? Available(info.timing.task_first_frame_confirmation_ms) : null
        };
    }
}
