//
//  XmaxRealtime.Tracks.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK.Interop;
using Xmax.SDK.Rendering;
using Xmax.SDK.Runtime;

namespace Xmax.SDK;

internal sealed partial class XmaxRealtime
{
    /// <summary>Returns a preview wakeup, or null for a native runtime predating the signal.</summary>
    internal LocalPreviewSignal? SubscribeToPreview(
        ulong revision,
        CancellationToken stop
    )
    {
        try
        {
            return new LocalPreviewSignal(
                handle,
                revision,
                eventsStop.Token,
                stop
            );
        }
        catch (EntryPointNotFoundException)
        {
            return null;
        }
    }

    internal unsafe XmaxVideoFrame? AcquireLocalFrame(ulong revision)
    {
        if (handle.IsClosed) return null;
        using var lease = handle.Borrow();
        nint frame = 0;
        NativeError.Check(NativeMethods.xmax_realtime_acquire_stream_frame(lease.Value, 1, revision, &frame));
        return frame == 0 ? null : new(new NativeHandle(frame, HandleKind.Frame));
    }

    internal unsafe XmaxVideoFrame? AcquireResultFrame(ulong revision, out ulong contentRevision)
    {
        contentRevision = 0;
        if (handle.IsClosed) return null;
        using var lease = handle.Borrow();
        nint frame = 0;
        ulong content = 0;
        NativeError.Check(NativeMethods.xmax_realtime_acquire_result_video_frame(lease.Value, revision, &content, &frame));
        contentRevision = content;
        return frame == 0 ? null : new(new NativeHandle(frame, HandleKind.Frame));
    }

    private readonly object trackGate = new();
    private RealtimeMediaStream? currentLocalStream;
    private RealtimeMediaStream? currentRemoteStream;

    private RealtimeMediaStream CreateRemoteStream(nint value, ulong revision)
    {
        if (Volatile.Read(ref currentRemoteStream) is { } current && current.Revision == revision)
            return current;

        var format = ReadResultTrackFormat(value, revision);
        lock (trackGate)
        {
            if (currentRemoteStream?.Revision == revision)
                return currentRemoteStream;
            var stream = new RealtimeMediaStream(this, false, revision);
            stream.VideoTrack.InteractionFormat = currentLocalStream?.VideoTrack.VideoFormat;
            stream.VideoTrack.UpdateFormat(format);
            if (currentRemoteStream is null || currentRemoteStream.Revision < revision)
                Volatile.Write(ref currentRemoteStream, stream);
            return stream;
        }
    }

    private static unsafe RealtimeVideoFormat? ReadResultTrackFormat(nint value, ulong revision)
    {
        xmax_video_format format;
        var encoding = new xmax_encoding_config { struct_size = (uint)sizeof(xmax_encoding_config) };
        int result = NativeMethods.xmax_realtime_get_video_track_info(value, 0, revision, &format, &encoding, null);
        NativeError.Check(result);
        return result == 0 ? RealtimeVideoFormat.From(format).WithEncoding(encoding) : null;
    }

    private void RefreshResultTrackFormat(nint value)
    {
        if (Volatile.Read(ref currentRemoteStream) is { } stream && ReadResultTrackFormat(value, stream.Revision) is { } format)
            stream.VideoTrack.UpdateFormat(format);
    }

    private unsafe RealtimeMediaStream CreateLocalStream(
        nint value, bool cameraPreview = false, string? cameraDeviceId = null, bool isCamera = false
    )
    {
        ulong revision;
        NativeError.Check(NativeMethods.xmax_realtime_get_local_stream_revision(value, &revision));
        CameraDevice? device = null;
        if (cameraPreview || isCamera)
        {
            try
            {
                xmax_video_format cameraFormat;
                nint cameras = 0;
                NativeError.Check(NativeMethods.xmax_realtime_get_video_track_info(value, 1, revision, &cameraFormat, null, &cameras));
                if (cameras != 0) device = MediaDevices.ReadCameraList(cameras).FirstOrDefault();
            }
            catch (XmaxException) { /* Metadata discovery must not invalidate prepared capture. */ }
        }
        var format = ReadLocalFormat(value);
        lock (trackGate)
        {
            if (currentLocalStream?.Revision != revision)
                currentLocalStream = new(this, true, revision, cameraPreview);
            currentLocalStream.VideoTrack.UpdateFormat(format);
            currentLocalStream.VideoTrack.UpdateDevice(device);
            return currentLocalStream;
        }
    }

    private static unsafe RealtimeVideoFormat? ReadLocalFormat(nint value)
    {
        xmax_video_format format;
        NativeError.Check(NativeMethods.xmax_realtime_get_format(value, &format));
        return format.width == 0 ? null : RealtimeVideoFormat.From(format).WithEncoding(ReadEncoding(value));
    }

    private static unsafe xmax_encoding_config ReadEncoding(nint value)
    {
        var encoding = new xmax_encoding_config { struct_size = (uint)sizeof(xmax_encoding_config) };
        NativeError.Check(NativeMethods.xmax_realtime_get_encoding(value, &encoding));
        return encoding;
    }

    private unsafe void RefreshLocalTrackFormat(nint value)
    {
        ulong revision;
        NativeError.Check(NativeMethods.xmax_realtime_get_local_stream_revision(value, &revision));
        var format = ReadLocalFormat(value);
        lock (trackGate)
            if (currentLocalStream?.Revision == revision)
                currentLocalStream.VideoTrack.UpdateFormat(format);
    }
}
