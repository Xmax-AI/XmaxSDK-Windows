//
//  RecordingContracts.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK;

namespace XLab.Shared.Recording;

/// <summary>
/// An owned recording packet kept alive until the encoder finishes reading it.
/// </summary>
/// <remarks>
/// The recording worker releases the packet after reading it. Pointers supplied to a reader are valid
/// only during that callback.
/// </remarks>
internal interface IRecordingPacket : IDisposable
{
    /// <summary>
    /// Gets the kind of media carried by this packet.
    /// </summary>
    MediaType Type { get; }

    /// <summary>
    /// Gets the identifier of the source stream.
    /// </summary>
    ulong StreamId { get; }

    /// <summary>
    /// Gets the presentation time on the source timeline.
    /// </summary>
    MediaTime Time { get; }

    /// <summary>
    /// Gets the duration reported by the source.
    /// </summary>
    MediaTime Duration { get; }

    /// <summary>
    /// Gets the video width in pixels.
    /// </summary>
    int Width { get; }

    /// <summary>
    /// Gets the video height in pixels.
    /// </summary>
    int Height { get; }

    /// <summary>
    /// Gets the audio sample rate in hertz.
    /// </summary>
    int SampleRate { get; }

    /// <summary>
    /// Gets the audio channel count.
    /// </summary>
    int Channels { get; }

    /// <summary>
    /// Gets the number of audio samples per channel.
    /// </summary>
    int Samples { get; }

    /// <summary>
    /// Gets the size in bytes charged to the recorder's queue.
    /// </summary>
    int ByteCount { get; }

    /// <summary>
    /// Exposes video data for the duration of the callback.
    /// </summary>
    /// <param name="read">Receives the borrowed BGRA pointer, stride and byte count.</param>
    void ReadVideo(
        Action<nint, int, int> read
    );

    /// <summary>
    /// Exposes audio data for the duration of the callback.
    /// </summary>
    /// <param name="read">Receives the borrowed PCM16 pointer and byte count.</param>
    void ReadAudio(
        Action<nint, int> read
    );
}

/// <summary>
/// Retains an SDK media frame for encoding without copying pixels on the delivery thread.
/// </summary>
internal sealed class RemoteRecordingPacket : IRecordingPacket
{
    private readonly RealtimeMediaFrame frame;

    /// <inheritdoc/>
    public MediaType Type => frame is RealtimeVideoFrame ? MediaType.Video : MediaType.Audio;

    /// <inheritdoc/>
    public ulong StreamId => frame.StreamId;

    /// <inheritdoc/>
    public MediaTime Time => frame.PresentationTime;

    /// <inheritdoc/>
    public MediaTime Duration => frame.Duration;

    /// <inheritdoc/>
    public int Width => frame is RealtimeVideoFrame video ? checked((int)video.Width) : 0;

    /// <inheritdoc/>
    public int Height => frame is RealtimeVideoFrame video ? checked((int)video.Height) : 0;

    /// <inheritdoc/>
    public int SampleRate => frame is RealtimeAudioFrame audio ? checked((int)audio.SampleRate) : 0;

    /// <inheritdoc/>
    public int Channels => frame is RealtimeAudioFrame audio ? checked((int)audio.Channels) : 0;

    /// <inheritdoc/>
    public int Samples => frame is RealtimeAudioFrame audio ? checked((int)audio.SamplesPerChannel) : 0;

    /// <inheritdoc/>
    public int ByteCount { get; }

    /// <summary>
    /// Wraps a retained frame and measures its payload for queue accounting.
    /// </summary>
    /// <param name="frame">The SDK frame owned by the packet after construction.</param>
    internal RemoteRecordingPacket(
        RealtimeMediaFrame frame
    )
    {
        this.frame = frame;
        int count = 0;
        if (frame is RealtimeVideoFrame video)
            video.ReadBgra((_, _, size) => count = size);
        else if (frame is RealtimeAudioFrame audio)
            audio.ReadPcm16((_, size) => count = size);
        ByteCount = count;
    }

    /// <inheritdoc/>
    public void ReadVideo(
        Action<nint, int, int> read
    ) => ((RealtimeVideoFrame)frame).ReadBgra(read);

    /// <inheritdoc/>
    public void ReadAudio(
        Action<nint, int> read
    ) => ((RealtimeAudioFrame)frame).ReadPcm16(read);

    /// <summary>
    /// Releases the retained SDK frame.
    /// </summary>
    public void Dispose() => frame.Dispose();
}

/// <summary>
/// Receives normalized media on a single recording thread. Buffers are borrowed only for the call.
/// </summary>
internal interface IRecordingWriter : IDisposable
{
    /// <summary>
    /// Opens an output file with a fixed video canvas.
    /// </summary>
    /// <param name="path">The destination file path.</param>
    /// <param name="width">The canvas width in pixels.</param>
    /// <param name="height">The canvas height in pixels.</param>
    void Open(
        string path,
        int width,
        int height
    );

    /// <summary>
    /// Writes a video sample on the recording timeline.
    /// </summary>
    /// <param name="pixels">The borrowed BGRA buffer.</param>
    /// <param name="stride">The row stride in bytes.</param>
    /// <param name="size">The buffer size in bytes.</param>
    /// <param name="width">The frame width in pixels.</param>
    /// <param name="height">The frame height in pixels.</param>
    /// <param name="time">The relative start time in 100-nanosecond units.</param>
    /// <param name="duration">The duration in 100-nanosecond units.</param>
    void Video(
        nint pixels,
        int stride,
        int size,
        int width,
        int height,
        long time,
        long duration
    );

    /// <summary>
    /// Writes an audio sample on the recording timeline.
    /// </summary>
    /// <param name="pcm">Mono 48 kHz PCM16 bytes.</param>
    /// <param name="time">The relative start time in 100-nanosecond units.</param>
    void Audio(
        ReadOnlySpan<byte> pcm,
        long time
    );

    /// <summary>
    /// Finalizes the recording before the file is offered for saving.
    /// </summary>
    void Finish();
}

/// <summary>
/// Describes the recorded clip and any interruption that occurred while writing it.
/// </summary>
/// <param name="Path">The temporary clip path, or null when no clip is available.</param>
/// <param name="Error">The failure message, or null on success.</param>
internal sealed record RecordingResult(
    string? Path,
    string? Error
);
