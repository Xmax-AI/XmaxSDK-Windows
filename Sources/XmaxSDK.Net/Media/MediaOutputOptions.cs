namespace Xmax.SDK;

/// <summary>A Windows render endpoint, distinct from a recording device.</summary>
public sealed record AudioOutputDevice(string Id, string Name, bool IsDefault);

/// <summary>A playback destination. Device identifiers refer to render endpoints.</summary>
public sealed record AudioTarget
{
    private AudioTarget(int kind, string? id = null, IAudioPlaybackSink? sink = null)
        => (Kind, Id, Sink) = (kind, id, sink);
    internal int Kind { get; }
    internal string? Id { get; }
    internal IAudioPlaybackSink? Sink { get; }

    /// <summary>Do not play audio on this output.</summary>
    public static AudioTarget None { get; } = new(0);
    /// <summary>Follow the system playback endpoint.</summary>
    public static AudioTarget SystemDefault { get; } = new(1);
    /// <summary>Use only this endpoint. Its loss never redirects audio to the speakers.</summary>
    public static AudioTarget Device(string id)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        if (id.Contains('\0')) throw new ArgumentException("Invalid audio output ID.", nameof(id));
        return new(2, id);
    }
    /// <summary>Supply an application-owned PCM renderer with a sample clock.</summary>
    public static AudioTarget Custom(IAudioPlaybackSink sink) =>
        new(3, sink: sink ?? throw new ArgumentNullException(nameof(sink)));
}

/// <summary>Optional application renderer. Methods run serially on the output's audio worker.</summary>
public interface IAudioPlaybackSink
{
    /// <summary>Discard pending audio and reset the consumed sample count to zero.</summary>
    void Reset();
    /// <summary>Return frames actually played since Reset, including silence, one frame per channel pair.</summary>
    long GetPosition();
    /// <summary>Accept all or none of a 10 ms block of 48 kHz stereo PCM16. The span is borrowed.</summary>
    bool TryWrite(ReadOnlySpan<short> pcm, long presentationMicroseconds);
}

/// <summary>Immutable settings for a single independent destination.</summary>
public sealed record MediaOutputOptions
{
    /// <summary>Defaults to video only. At least one of audio or video must be enabled.</summary>
    public AudioTarget Audio { get; init; } = AudioTarget.None;
    /// <summary>Independent linear gain from zero to one.</summary>
    public float Volume { get; init; } = 1;
    /// <summary>Positive delays audio, negative delays video, within ±5000 ms.</summary>
    public int SyncOffsetMilliseconds { get; init; }
    /// <summary>Receives due video frames on a worker. Dispose each owned frame or transfer ownership.</summary>
    public Action<RealtimeVideoFrame>? OnVideoFrame { get; init; }
}

/// <summary>Playback state independent of connection and generation state.</summary>
public enum MediaOutputStatus
{
    /// <summary>Awaiting result media.</summary>
    Waiting,
    /// <summary>Receiving or presenting media.</summary>
    Active,
    /// <summary>Playback failed. Other tracks and outputs continue.</summary>
    AudioUnavailable,
    /// <summary>The output or its controller has been closed.</summary>
    Closed
}

/// <summary>Media positions and buffer lengths are in microseconds. Unknown positions are null.</summary>
public sealed record MediaOutputStatistics(
    MediaOutputStatus Status, ulong StreamId, ulong Revision, string? DeviceId, bool MeasuredClock,
    long? AudioPositionUs, long? VideoPositionUs, long BufferedUs, long? SyncErrorUs,
    ulong SkippedVideoFrames, ulong ConcealedAudioFrames, ulong ClockResets);

/// <summary>Optional playback support without changing existing controller implementations.</summary>
public static class MediaOutputExtensions
{
    /// <summary>Add an independent destination. Dispose it to stop delivery without affecting generation.</summary>
    public static Task<RealtimeMediaOutput> CreateMediaOutputAsync(this IXmaxRealtimeManaging realtime,
        MediaOutputOptions options, CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(realtime);
        ArgumentNullException.ThrowIfNull(options);
        if (realtime is not XmaxRealtime native) throw new NotSupportedException("This controller does not support media outputs.");
        return native.CreateOutputAsync(options, cancellationToken);
    }
}
