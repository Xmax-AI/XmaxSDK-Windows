//
//  RealtimeObservations.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK;

/// <summary>
/// A snapshot of generation startup stages in milliseconds.
/// </summary>
/// <param name="SessionMilliseconds">Time creating the server session.</param>
/// <param name="RtcJoinMilliseconds">Time waiting for RTC room entry.</param>
/// <param name="PublishMilliseconds">Time publishing local media and enabling input delivery.</param>
/// <param name="FirstFrameMilliseconds">Time from remote video subscription to a displayable result.</param>
/// <param name="TotalMilliseconds">Elapsed time through result readiness or failure, null during startup.</param>
/// <remarks>
/// Each stage is measured once. Unmeasured stages are null. Preview creation and the wait after a separate
/// connection are excluded. A new task on an existing connection skips connection stages.
/// Session creation and RTC initialization can overlap. Total time counts the overlap once.
/// The final snapshot includes available remote video details, even when logging is disabled.
/// These intervals overlap the subscription and first-frame stages and do not increase the total.
/// </remarks>
public sealed record RealtimeLaunchTiming(
    double? SessionMilliseconds,
    double? RtcJoinMilliseconds,
    double? PublishMilliseconds,
    double? FirstFrameMilliseconds,
    double? TotalMilliseconds
)
{
    /// <summary>Gets the time spent initializing the RTC adapter and native engine.</summary>
    public double? RtcInitializationMilliseconds { get; init; }

    /// <summary>Gets the time spent preparing media, encoding and generation settings.</summary>
    public double? LocalStreamPreparationMilliseconds { get; init; }

    /// <summary>Gets the time through the first successful submission of the start command.</summary>
    public double? StartSignalSubmissionMilliseconds { get; init; }

    /// <summary>Gets the time from submission to binding the remote video subscription.</summary>
    public double? RemoteStreamWaitMilliseconds { get; init; }

    /// <summary>Gets the time from start submission until the remote video is published.</summary>
    public double? RemotePublicationWaitMilliseconds { get; init; }

    /// <summary>Gets the time spent requesting a new remote video subscription.</summary>
    public double? RemoteSubscriptionRequestMilliseconds { get; init; }

    /// <summary>Gets whether an existing subscription was reused, or null if unknown.</summary>
    public bool? IsRemoteSubscriptionReused { get; init; }

    /// <summary>Gets the time from subscription readiness to the first decoded frame.</summary>
    public double? FirstDecodedFrameMilliseconds { get; init; }

    /// <summary>
    /// Gets the time from the first decoded frame to a frame matching the current task.
    /// Returns null when task confirmation is unavailable, including on TRTC.
    /// </summary>
    public double? TaskFirstFrameConfirmationMilliseconds { get; init; }
}

/// <summary>Observed quality of one realtime network direction.</summary>
public enum RealtimeNetworkQualityLevel
{
    /// <summary>No network sample is available.</summary>
    Unknown,
    /// <summary>The network is excellent.</summary>
    Excellent,
    /// <summary>The network is good.</summary>
    Good,
    /// <summary>The network may affect media delivery.</summary>
    Poor,
    /// <summary>The network is noticeably degraded.</summary>
    Bad,
    /// <summary>The network may interrupt media delivery.</summary>
    VeryBad,
    /// <summary>The connection is down.</summary>
    Down
}

/// <summary>Observed upstream and downstream network quality.</summary>
public sealed record RealtimeNetworkQuality(RealtimeNetworkQualityLevel Uplink, RealtimeNetworkQualityLevel Downlink);

/// <summary>A device performance limit or recovery and its optional suggested format.</summary>
public sealed record RealtimePerformanceAlarm(RealtimePerformanceStatus Status, RealtimeVideoFormat? SuggestedVideoFormat);

/// <summary>The current uplink encoding performance state.</summary>
public enum RealtimePerformanceStatus
{
    /// <summary>The encoder is constrained by available processing capacity.</summary>
    Limited,
    /// <summary>The encoder has recovered from a processing constraint.</summary>
    Recovered
}
