//
//  VideoFramePump.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK.Rendering;

/// <summary>
/// Acquires frames off the UI thread and keeps only the most recent frame for presentation.
/// </summary>
internal sealed class VideoFramePump : IAsyncDisposable
{
    /// <summary>Ends acquisition when the view detaches, even if no frame arrives.</summary>
    private readonly CancellationTokenSource stop = new();

    /// <summary>The acquisition loop that owns the preview registration.</summary>
    private readonly Task worker;

    /// <summary>The pending frame consumed on the UI rendering tick.</summary>
    internal LatestFrameSlot Frames { get; } = new();

    /// <summary>Starts acquiring frames for one view and reports failures on the worker thread.</summary>
    internal VideoFramePump(
        RealtimeVideoTrack track,
        Action<Exception> failure
    )
    {
        worker = Task.Run(async () =>
        {
            try
            {
                using var signal = track.IsRemote ? null : track.SubscribeToPreview(stop.Token);
                while (!stop.IsCancellationRequested)
                {
                    if (signal is not null)
                        await signal.WaitAsync().ConfigureAwait(false);

                    var frame = track.TryAcquireFrame(out ulong revision);
                    Frames.Publish(
                        frame,
                        revision
                    );

                    // WPF result playback and older native runtimes still require polling.
                    if (signal is null)
                        await Task.Delay(
                            8,
                            stop.Token
                        ).ConfigureAwait(false);
                }
            }
            catch (OperationCanceledException) { /* The view or its controller stopped. */ }
            catch (ObjectDisposedException) { }
            catch (Exception error) { failure(error); }
        });
    }

    /// <summary>
    /// Stops accepting frames and waits for the worker to detach.
    /// </summary>
    /// <returns>A task that completes when the frame resources have been released.</returns>
    public async ValueTask DisposeAsync()
    {
        stop.Cancel();
        Frames.Dispose();
        await worker.ConfigureAwait(false);
        stop.Dispose();
    }
}
