//
//  MainViewModel.Statistics.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK;

namespace XLab.Shared.ViewModels;

internal sealed partial class MainViewModel
{
    /// <summary>
    /// Updates outgoing video and packet loss measurements.
    /// </summary>
    /// <param name="stats">The latest uplink statistics, if available.</param>
    private void ReceiveUplinkStatistics(
        UplinkVideoStatistics? stats
    )
    {
        int? fps = stats?.SendFrameRate;
        UpdateVideoRows(
            UplinkRows,
            stats?.Width,
            stats?.Height,
            fps,
            stats?.BitrateKbps
        );
        UplinkNetworkRows[0].Value = FormatMetric(
            stats?.PacketLossPercent,
            "%"
        );
        UpdateVideoSummary(
            false,
            stats?.Width,
            stats?.Height,
            fps,
            stats?.BitrateKbps,
            null
        );
    }

    /// <summary>
    /// Updates incoming video, packet loss, and latency measurements.
    /// </summary>
    /// <param name="stats">The latest downlink statistics, if available.</param>
    private void ReceiveDownlinkStatistics(
        DownlinkVideoStatistics? stats
    )
    {
        int? fps = stats?.RenderFrameRate ?? stats?.DecodeFrameRate;
        UpdateVideoRows(
            DownlinkRows,
            stats?.Width,
            stats?.Height,
            fps,
            stats?.BitrateKbps
        );
        DownlinkNetworkRows[1].Value = FormatMetric(
            stats?.PacketLossPercent,
            "%"
        );
        DownlinkNetworkRows[4].Value = FormatMetric(
            stats?.EndToEndDelayMs,
            " ms"
        );
        UpdateVideoSummary(
            true,
            stats?.Width,
            stats?.Height,
            fps,
            stats?.BitrateKbps,
            stats?.EndToEndDelayMs
        );
    }

    /// <summary>
    /// Formats the three video measurements for one stream.
    /// </summary>
    /// <param name="rows">The resolution, frame rate, and bitrate rows.</param>
    /// <param name="width">The frame width in pixels.</param>
    /// <param name="height">The frame height in pixels.</param>
    /// <param name="fps">The frame rate in frames per second.</param>
    /// <param name="bitrate">The bitrate in kilobits per second.</param>
    private static void UpdateVideoRows(
        MetricRow[] rows,
        int? width,
        int? height,
        int? fps,
        int? bitrate
    )
    {
        rows[0].Value = width is > 0 && height is > 0 ? $"{width}×{height}" : "—";
        rows[1].Value = FormatMetric(
            fps,
            " fps"
        );
        rows[2].Value = FormatMetric(
            bitrate,
            " kbps"
        );
    }

    /// <summary>
    /// Formats an optional measurement with its unit.
    /// </summary>
    /// <param name="value">The reported value.</param>
    /// <param name="unit">The suffix including any spacing.</param>
    /// <returns>The formatted measurement or a dash if unavailable.</returns>
    private static string FormatMetric(
        int? value,
        string unit = ""
    ) => value is { } measured ? $"{measured}{unit}" : "—";

    /// <summary>
    /// Refreshes the summary when both frame dimensions are available.
    /// </summary>
    /// <param name="downlink">Whether the measurements describe incoming video.</param>
    /// <param name="width">The frame width in pixels.</param>
    /// <param name="height">The frame height in pixels.</param>
    /// <param name="fps">The frame rate in frames per second.</param>
    /// <param name="bitrate">The bitrate in kilobits per second.</param>
    /// <param name="delay">The end-to-end delay in milliseconds.</param>
    private void UpdateVideoSummary(
        bool downlink,
        int? width,
        int? height,
        int? fps,
        int? bitrate,
        int? delay
    )
    {
        if (width is not > 0 || height is not > 0)
            return;
        Metrics =
            $"{(downlink ? "下行" : "上行")}  {width} × {height}  ·  {FormatMetric(fps)} fps  ·  {FormatMetric(bitrate)} kbps  ·  延迟 {FormatMetric(delay)} ms";
    }

    /// <summary>
    /// Pairs each startup label with the measurement displayed in its row.
    /// </summary>
    /// <remarks>
    /// The four remote intervals replace the subscription and first-frame aggregates.
    /// Session creation and RTC initialization overlap, so only the SDK can supply the elapsed total.
    /// </remarks>
    private static readonly (string Label, Func<RealtimeLaunchTiming, string> Read)[] LaunchMetrics =
    [
        ("Session Creation", timing => Duration(timing.SessionMilliseconds)),
        ("RTC Initialization", timing => Duration(timing.RtcInitializationMilliseconds)),
        ("Local Stream Preparation", timing => Duration(timing.LocalStreamPreparationMilliseconds)),
        ("RTC Room Join", timing => Duration(timing.RtcJoinMilliseconds)),
        ("Local Stream Publication", timing => Duration(timing.PublishMilliseconds)),
        ("Start Signal Submission", timing => Duration(timing.StartSignalSubmissionMilliseconds)),
        ("Remote Publication Wait", timing => Duration(timing.RemotePublicationWaitMilliseconds)),
        ("Remote Subscription Request", timing => timing.IsRemoteSubscriptionReused == true
            ? "Already Subscribed" : Duration(timing.RemoteSubscriptionRequestMilliseconds)),
        ("First Decoded Frame Arrival", timing => Duration(timing.FirstDecodedFrameMilliseconds)),
        ("Task First Frame Confirmation", timing => Duration(timing.TaskFirstFrameConfirmationMilliseconds)),
        ("Total startup", timing => Duration(timing.TotalMilliseconds))
    ];

    /// <summary>
    /// Formats an elapsed time for the startup overlay.
    /// </summary>
    /// <param name="value">The measured time in milliseconds, if available.</param>
    /// <returns>The duration to one decimal place or a dash for an unmeasured stage.</returns>
    private static string Duration(
        double? value
    ) => value is { } ms ? FormattableString.Invariant($"{ms:F1} ms") : "—";

    /// <summary>
    /// Updates the startup rows and first-frame summary.
    /// </summary>
    /// <param name="timing">The SDK startup timings.</param>
    private void ReceiveLaunchTiming(
        RealtimeLaunchTiming timing
    )
    {
        for (int i = 0; i < LaunchMetrics.Length; ++i)
            TimingRows[i].Value = LaunchMetrics[i].Read(timing);

        if (timing.FirstFrameMilliseconds is { } firstFrame && timing.TotalMilliseconds is { } total)
            Metrics = $"首帧 {firstFrame:F0} ms  ·  总启动 {total:F0} ms";
    }

    /// <summary>
    /// Updates both network quality indicators.
    /// </summary>
    /// <param name="quality">The reported uplink and downlink quality.</param>
    private void ReceiveNetworkQuality(
        RealtimeNetworkQuality quality
    )
    {
        UplinkNetworkRows[1].Value = FormatNetworkQuality(quality.Uplink);
        DownlinkNetworkRows[2].Value = FormatNetworkQuality(quality.Downlink);
    }

    /// <summary>
    /// Formats a network quality level for display.
    /// </summary>
    /// <param name="quality">The SDK quality rating.</param>
    /// <returns>The numeric rating or a dash for unknown quality.</returns>
    private static string FormatNetworkQuality(
        RealtimeNetworkQualityLevel quality
    ) =>
        quality == RealtimeNetworkQualityLevel.Unknown ? "—" : ((int)quality).ToString();
}
