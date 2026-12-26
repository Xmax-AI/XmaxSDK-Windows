//
//  WpfUiPlatform.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows.Threading;
using XLab.Shared.Platform;

namespace XLabWpf.Services;

/// <summary>
/// Dispatches shared UI work through the WPF window's dispatcher.
/// </summary>
/// <param name="dispatcher">The dispatcher for the host window.</param>
internal sealed class WpfUiDispatcher(
    Dispatcher dispatcher
) : IUiDispatcher
{
    /// <inheritdoc/>
    public void InvokeAsync(
        Action action
    ) => dispatcher.InvokeAsync(action);

    /// <inheritdoc/>
    public IUiTimer CreateTimer(
        TimeSpan interval
    ) => new WpfUiTimer(interval);
}

/// <summary>
/// A repeating timer that delivers ticks on the WPF dispatcher.
/// </summary>
/// <param name="interval">The interval between ticks.</param>
internal sealed class WpfUiTimer(
    TimeSpan interval
) : IUiTimer
{
    private readonly DispatcherTimer timer = new() { Interval = interval };

    /// <inheritdoc/>
    public bool IsEnabled => timer.IsEnabled;

    /// <inheritdoc/>
    public event EventHandler? Tick
    {
        add => timer.Tick += value;
        remove => timer.Tick -= value;
    }

    /// <inheritdoc/>
    public void Start() => timer.Start();

    /// <inheritdoc/>
    public void Stop() => timer.Stop();
}

/// <summary>
/// Adapts the WPF thumbnail cache to the shared image loader.
/// </summary>
internal sealed class WpfThumbnailLoader : IThumbnailLoader
{
    /// <inheritdoc/>
    public async Task<object> LoadAsync(
        string source
    ) => await ThumbnailCache.LoadAsync(source);
}
