//
//  IUiDispatcher.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace XLab.Shared.Platform;

/// <summary>
/// Schedules shared view-model work on the host's UI thread.
/// </summary>
internal interface IUiDispatcher
{
    /// <summary>
    /// Dispatches a callback to the UI thread.
    /// </summary>
    /// <param name="action">The work to run on the UI thread.</param>
    void InvokeAsync(
        Action action
    );

    /// <summary>
    /// Creates a repeating UI timer.
    /// </summary>
    /// <param name="interval">The interval between ticks.</param>
    /// <returns>A timer that the caller starts and stops.</returns>
    IUiTimer CreateTimer(
        TimeSpan interval
    );
}

/// <summary>
/// Raises periodic notifications on the host UI thread.
/// </summary>
internal interface IUiTimer
{
    /// <summary>
    /// Gets whether the timer is running.
    /// </summary>
    bool IsEnabled { get; }

    /// <summary>
    /// Occurs on the UI thread at each timer interval.
    /// </summary>
    event EventHandler? Tick;

    /// <summary>
    /// Starts delivering ticks.
    /// </summary>
    void Start();

    /// <summary>
    /// Stops delivering ticks.
    /// </summary>
    void Stop();
}
