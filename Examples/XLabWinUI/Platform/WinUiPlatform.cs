//
//  WinUiPlatform.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Microsoft.UI.Dispatching;
using XLab.Shared.Platform;

namespace XLabWinUI.Platform;

/// <summary>
/// Dispatches shared UI work through the WinUI window's queue.
/// </summary>
/// <param name="dispatcher">The dispatcher queue for the host window.</param>
internal sealed class WinUiDispatcher(
    DispatcherQueue dispatcher
) : IUiDispatcher
{
    /// <inheritdoc/>
    public void InvokeAsync(
        Action action
    ) => dispatcher.TryEnqueue(() => action());

    /// <inheritdoc/>
    public IUiTimer CreateTimer(
        TimeSpan interval
    ) => new WinUiTimer(
        dispatcher,
        interval
    );
}

/// <summary>
/// A repeating timer backed by the WinUI dispatcher queue.
/// </summary>
internal sealed class WinUiTimer : IUiTimer
{
    private readonly DispatcherQueueTimer timer;

    /// <summary>
    /// Creates a timer for the host queue.
    /// </summary>
    /// <param name="dispatcher">The queue that delivers ticks.</param>
    /// <param name="interval">The interval between ticks.</param>
    public WinUiTimer(
        DispatcherQueue dispatcher,
        TimeSpan interval
    )
    {
        timer = dispatcher.CreateTimer();
        timer.Interval = interval;
        timer.Tick += (_, _) => Tick?.Invoke(
            this,
            EventArgs.Empty
        );
    }

    /// <inheritdoc/>
    public bool IsEnabled => timer.IsRunning;

    /// <inheritdoc/>
    public event EventHandler? Tick;

    /// <inheritdoc/>
    public void Start() => timer.Start();

    /// <inheritdoc/>
    public void Stop() => timer.Stop();
}
