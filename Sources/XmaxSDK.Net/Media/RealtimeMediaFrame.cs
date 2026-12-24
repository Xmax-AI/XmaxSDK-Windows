//
//  RealtimeMediaFrame.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK.Interop;

namespace Xmax.SDK;

/// <summary>An owned input video or remote media packet.</summary>
/// <remarks>Dispose the packet after use or transfer ownership. Delivery is serialized.
/// Check for discontinuities. Playback packets are due on arrival and must not be scheduled again.</remarks>
public abstract class RealtimeMediaFrame : IDisposable
{
    private protected NativeHandle Handle { get; }

    /// <summary>Gets the identity of this media timeline. Use TaskId and FrameId to match input and result.</summary>
    public ulong StreamId { get; }

    /// <summary>Gets the generation task ID carried by this video frame, or null when unavailable.</summary>
    public string? TaskId { get; }

    /// <summary>Gets the zero-based input frame number within the task, or null when unavailable.</summary>
    public long? FrameId { get; }

    /// <summary>Gets whether the track begins a run, changes clock or format, or follows discarded output.</summary>
    public bool IsDiscontinuous { get; }

    /// <summary>Gets the local input timestamp, remote receiver timestamp, or scheduled playback deadline.</summary>
    public MediaTime PresentationTime { get; }

    /// <summary>Gets the exact audio duration or a suggested video duration, which may be unavailable.</summary>
    public MediaTime Duration { get; }

    private protected unsafe RealtimeMediaFrame(NativeHandle handle, xmax_media_frame_view view)
    {
        Handle = handle;
        StreamId = view.stream_id;
        TaskId = view.task_id == null ? null : NativeError.Text(view.task_id);
        FrameId = view.frame_id == null ? null : *view.frame_id;
        IsDiscontinuous = view.is_discontinuous != 0;
        PresentationTime = new(view.presentation_time.value, view.presentation_time.timescale);
        Duration = new(view.duration.value, view.duration.timescale);
    }

    internal static RealtimeMediaFrame TakeOwnership(nint value)
    {
        var handle = new NativeHandle(value, HandleKind.MediaFrame);
        try
        {
            var view = ReadView(value);
            return (MediaType)view.type switch
            {
                MediaType.Audio => new RealtimeAudioFrame(handle, view),
                MediaType.Video => new RealtimeVideoFrame(handle, view),
                _ => throw new NotSupportedException("The SDK returned an unknown remote media frame type.")
            };
        }
        catch
        {
            handle.Dispose();
            throw;
        }
    }

    private protected static unsafe xmax_media_frame_view ReadView(nint value)
    {
        var view = new xmax_media_frame_view { struct_size = (uint)sizeof(xmax_media_frame_view) };
        NativeError.Check(NativeMethods.xmax_media_frame_get_view(value, &view));
        return view;
    }

    /// <summary>Releases this packet and its retained native storage.</summary>
    public void Dispose() => Handle.Dispose();
}
