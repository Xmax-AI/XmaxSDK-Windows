using Xmax.SDK.Interop;

namespace Xmax.SDK;

/// <summary>One synchronized output. Disposing it drains both workers and releases its audio endpoint.</summary>
/// <remarks>Callbacks run off the UI thread. Do not synchronously wait for disposal inside a callback.</remarks>
public sealed class RealtimeMediaOutput : IAsyncDisposable
{
    private readonly object gate = new();
    private readonly NativeHandle handle;
    private readonly Action<Exception> fault;
    private readonly CancellationTokenSource stop = new();
    private readonly Task videoWorker, audioWorker;
    private MediaOutputOptions options;
    private volatile bool customFailed;
    private Task? disposal;
    private int status;

    private RealtimeMediaOutput(NativeHandle handle, MediaOutputOptions options, Action<Exception> fault)
    {
        this.handle = handle;
        this.options = options;
        this.fault = fault;
        videoWorker = Task.Run(DeliverVideoAsync);
        audioWorker = Task.Run(RenderCustomAsync);
    }

    /// <summary>Last observed playback state.</summary>
    public MediaOutputStatus Status => (MediaOutputStatus)Volatile.Read(ref status);

    /// <summary>Invoked on a background worker when delivery starts, stops or loses its device.</summary>
    public event Action<MediaOutputStatus>? StatusChanged;

    private void Publish(MediaOutputStatus value)
    {
        if (Interlocked.Exchange(ref status, (int)value) == (int)value) return;
        try { StatusChanged?.Invoke(value); }
        catch (Exception error) { fault(error); }
    }

    internal static unsafe RealtimeMediaOutput Create(nint controller, MediaOutputOptions options, Action<Exception> fault)
    {
        ArgumentNullException.ThrowIfNull(options.Audio);
        using var id = new Utf8(options.Audio.Id);
        var config = Config(options, id);
        nint output = 0;
        NativeError.Check(NativeMethods.xmax_realtime_create_media_output(controller, &config, &output));
        return new(new NativeHandle(output, HandleKind.MediaOutput), options, fault);
    }

    private static unsafe xmax_media_output_options Config(MediaOutputOptions options, Utf8 id) => new()
    {
        struct_size = (uint)sizeof(xmax_media_output_options),
        audio_target = options.Audio.Kind, device_id = id.Pointer, volume = options.Volume,
        sync_offset_ms = options.SyncOffsetMilliseconds,
        video_enabled = options.OnVideoFrame is null ? 0 : 1
    };

    /// <summary>Replace the configuration. Invalid devices leave the previous destination intact.</summary>
    public Task UpdateAsync(MediaOutputOptions next, CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(next);
        ArgumentNullException.ThrowIfNull(next.Audio);
        return Task.Run(() => Update(next), cancellationToken);
    }

    private unsafe void Update(MediaOutputOptions next)
    {
        lock (gate)
        {
            ObjectDisposedException.ThrowIf(disposal is not null, this);
            using var lease = handle.Borrow();
            using var id = new Utf8(next.Audio.Id);
            var config = Config(next, id);
            NativeError.Check(NativeMethods.xmax_media_output_update(lease.Value, &config));
            options = next;
        }
    }

    private unsafe xmax_media_output_stats Snapshot()
    {
        using var lease = handle.Borrow();
        var stats = new xmax_media_output_stats { struct_size = (uint)sizeof(xmax_media_output_stats) };
        NativeError.Check(NativeMethods.xmax_media_output_get_stats(lease.Value, &stats));
        return stats;
    }

    private MediaOutputStatus State(in xmax_media_output_stats stats) =>
        stats.closed != 0 ? MediaOutputStatus.Closed :
        stats.device_error != 0 || customFailed ? MediaOutputStatus.AudioUnavailable :
        stats.active != 0 ? MediaOutputStatus.Active : MediaOutputStatus.Waiting;

    /// <summary>Inspect this route without taking a frame from it.</summary>
    public unsafe MediaOutputStatistics GetStatistics()
    {
        var s = Snapshot();
        string id = NativeError.Text(s.device_id);
        return new(State(s), s.stream_id, s.revision, id.Length == 0 ? null : id, s.measured_clock != 0,
            s.audio_us >= 0 ? s.audio_us : null, s.video_us >= 0 ? s.video_us : null, s.buffered_us,
            s.has_residual != 0 ? s.residual_us : null, s.skipped_video, s.concealed_frames, s.resets);
    }

    private unsafe RealtimeVideoFrame? Acquire()
    {
        using var lease = handle.Borrow();
        nint owned = 0;
        NativeError.Check(NativeMethods.xmax_media_output_acquire_video(lease.Value, &owned));
        return owned == 0 ? null : (RealtimeVideoFrame)RealtimeMediaFrame.TakeOwnership(owned);
    }

    private async Task DeliverVideoAsync()
    {
        var token = stop.Token;
        try
        {
            while (!token.IsCancellationRequested)
            {
                var stats = Snapshot();
                Publish(State(stats));
                if (stats.closed != 0) break;
                RealtimeVideoFrame? frame;
                Action<RealtimeVideoFrame>? callback;
                lock (gate)
                {
                    callback = options.OnVideoFrame;
                    frame = callback is null || stats.active == 0 ? null : Acquire();
                }
                if (frame is not null)
                {
                    try
                    {
                        if (!token.IsCancellationRequested && frame.StreamId == Snapshot().stream_id)
                        {
                            callback!(frame);
                            frame = null;
                        }
                    }
                    catch (Exception error) { fault(error); }
                    finally { frame?.Dispose(); }
                }
                await Task.Delay(callback is null || stats.active == 0 ? 20 : 5, token).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception error) { fault(error); }
        finally { Publish(MediaOutputStatus.Closed); }
    }

    private unsafe long Render(short[] pcm, ulong revision, long queued)
    {
        using var lease = handle.Borrow();
        fixed (short* data = pcm)
        {
            var request = new xmax_media_audio_request
            {
                struct_size = (uint)sizeof(xmax_media_audio_request),
                frames = 480, sample_rate = 48000, channels = 2,
                first_sample_delay_us = queued * 1000000 / 48000,
                revision = revision, measured = 1,
                data = (byte*)data, capacity = (nuint)(pcm.Length * sizeof(short))
            };
            NativeError.Check(NativeMethods.xmax_media_output_render_audio(lease.Value, &request));
            return request.presentation_us;
        }
    }

    private async Task RenderCustomAsync()
    {
        var token = stop.Token;
        IAudioPlaybackSink? sink = null;
        ulong revision = 0;
        long submitted = 0;
        int burst = 0;
        long? pending = null;
        short[] pcm = new short[960];
        try
        {
            while (!token.IsCancellationRequested)
            {
                int delay = 4;
                try
                {
                    IAudioPlaybackSink? selected;
                    lock (gate) selected = options.Audio.Sink;
                    var stats = Snapshot();
                    if (stats.closed != 0) break;
                    if (stats.revision != revision || !ReferenceEquals(selected, sink))
                    {
                        var old = sink;
                        sink = selected;
                        revision = stats.revision;
                        submitted = 0;
                        pending = null;
                        old?.Reset();
                        if (!ReferenceEquals(old, sink)) sink?.Reset();
                        customFailed = false;
                    }
                    if (sink is null || stats.active == 0) delay = 20;
                    else
                    {
                        long played = sink.GetPosition();
                        if (played < 0 || played > submitted) throw new InvalidOperationException("Invalid playback position.");
                        long queued = submitted - played;
                        if (queued < 1920)
                        {
                            pending ??= Render(pcm, revision, queued);
                            if (pending < 0) pending = null;
                            else if (!token.IsCancellationRequested && revision == Snapshot().revision &&
                                     sink.TryWrite(pcm, pending.Value))
                            {
                                submitted += 480;
                                pending = null;
                                customFailed = false;
                                // A sink reporting immediate consumption must not spin forever.
                                if (++burst < 4) continue;
                                delay = 10;
                            }
                        }
                    }
                }
                catch (Exception error)
                {
                    if (!customFailed) fault(error);
                    customFailed = true;
                    delay = 100;
                }
                burst = 0;
                await Task.Delay(delay, token).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        finally
        {
            try { sink?.Reset(); } catch (Exception error) { fault(error); }
        }
    }

    /// <summary>Stop accepting callbacks and wait for in-flight deliveries to finish.</summary>
    public ValueTask DisposeAsync()
    {
        lock (gate)
        {
            return new(disposal ??= Task.Run(async () =>
            {
                stop.Cancel();
                try { await Task.WhenAll(videoWorker, audioWorker).ConfigureAwait(false); }
                finally { handle.Dispose(); stop.Dispose(); }
            }));
        }
    }
}
