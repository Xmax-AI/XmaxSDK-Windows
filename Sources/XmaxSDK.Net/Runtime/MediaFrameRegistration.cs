//
//  MediaFrameRegistration.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xmax.SDK.Interop;

namespace Xmax.SDK.Runtime;

/// <summary>Retains managed receivers until their local or remote native queue releases them.</summary>
internal static unsafe class MediaFrameRegistration
{
    private sealed record Context(Action<RealtimeMediaFrame> Receive, Action<Exception> Failure);

    /// <summary>Installs a receiver for the selected remote timeline, or local input when delivery is null.</summary>
    internal static void Set(
        nint realtime,
        RealtimeMediaFrameDelivery? delivery,
        Action<RealtimeMediaFrame>? listener,
        Action<Exception> failure
    )
    {
        void Register(xmax_remote_media_listener* value) =>
            NativeError.Check(delivery is { } mode
                ? NativeMethods.xmax_realtime_set_remote_media_frame_listener_for_delivery(realtime, (int)mode, value)
                : NativeMethods.xmax_realtime_set_local_media_frame_listener(realtime, value));

        if (listener is null)
        {
            Register(null);
            return;
        }
        var context = GCHandle.Alloc(new Context(listener, failure));
        var native = new xmax_remote_media_listener
        {
            struct_size = (uint)sizeof(xmax_remote_media_listener), user_data = (void*)GCHandle.ToIntPtr(context),
            on_frame = (nint)(delegate* unmanaged[Cdecl]<void*, nint, void>)&Receive,
            release_user_data = (nint)(delegate* unmanaged[Cdecl]<void*, void>)&Release
        };
        try { Register(&native); }
        catch { context.Free(); throw; }
        // Ownership transfers to native release_user_data only after registration succeeds.
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Receive(void* userData, nint borrowed)
    {
        Context? context = null;
        RealtimeMediaFrame? packet = null;
        try
        {
            context = (Context)GCHandle.FromIntPtr((nint)userData).Target!;
            nint retained = 0;
            NativeError.Check(NativeMethods.xmax_media_frame_retain(borrowed, &retained));
            packet = RealtimeMediaFrame.TakeOwnership(retained);
            context.Receive(packet);
            packet = null; // The application now owns this retained packet.
        }
        catch (Exception error) { try { context?.Failure(error); } catch { } }
        finally { packet?.Dispose(); }
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Release(void* userData)
    { try { GCHandle.FromIntPtr((nint)userData).Free(); } catch { /* never cross a native callback boundary */ } }
}
