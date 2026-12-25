//
//  XmaxRealtime.Streams.cs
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

namespace Xmax.SDK;

internal sealed partial class XmaxRealtime
{
    /// <summary>Creates the session and joins RTC without publishing local media.</summary>
    /// <param name="cancellationToken">Cancels this connection attempt.</param>
    public Task ConnectAsync(CancellationToken cancellationToken = default) =>
        operations.Run(value => ConnectRoom(value, cancellationToken), cancellationToken);

    /// <summary>Updates the conditions of an active generation task.</summary>
    /// <param name="context">New conditions, or null to reuse successful conditions.</param>
    /// <param name="faceRestoration">Whether to restore the original face for this request.</param>
    /// <param name="safetyCheck">Ignored for condition updates.</param>
    /// <param name="cancellationToken">Cancels this generation request.</param>
    public Task StartGenerationAsync(
        GenerationContext? context = null,
        bool faceRestoration = false,
        bool? safetyCheck = null,
        CancellationToken cancellationToken = default
    ) =>
        operations.Run(value =>
        {
            ulong revision = StartStream(value, 0, context, faceRestoration, safetyCheck, cancellationToken);
            ResetResultInteraction(revision);
            return revision;
        }, cancellationToken);

    /// <summary>Joins RTC if needed, publishes the local stream and returns the result stream after the first frame.</summary>
    /// <param name="localStream">The current local media stream.</param>
    /// <param name="context">Initial conditions, or null to reuse successful conditions.</param>
    /// <param name="faceRestoration">Whether to restore the original face for this request.</param>
    /// <param name="safetyCheck">Overrides the environment default for a new task. Ignored for updates.</param>
    /// <param name="cancellationToken">Cancels this generation request.</param>
    public Task<RealtimeMediaStream> StartGenerationAsync(
        RealtimeMediaStream localStream,
        GenerationContext? context = null,
        bool faceRestoration = false,
        bool? safetyCheck = null,
        CancellationToken cancellationToken = default
    )
    {
        ValidateLocalStream(localStream);
        return operations.Run(value =>
        {
            ulong revision = StartStream(value, localStream.Revision, context, faceRestoration, safetyCheck, cancellationToken);
            ResetResultInteraction(revision);
            return CreateRemoteStream(value, revision);
        }, cancellationToken);
    }

    private void ResetResultInteraction(ulong revision)
    {
        if (Volatile.Read(ref currentRemoteStream) is { } stream && stream.Revision == revision)
            stream.VideoTrack.ResetInteraction();
    }

    private void ValidateLocalStream(RealtimeMediaStream localStream)
    {
        ArgumentNullException.ThrowIfNull(localStream);
        if (!ReferenceEquals(localStream.Owner, this) || !localStream.IsLocal)
            throw new ArgumentException("A local stream owned by this controller is required.", nameof(localStream));
    }

    private static unsafe int ConnectRoom(nint value, CancellationToken token)
    {
        var cancellation = GCHandle.Alloc(token);
        try
        {
            int result = NativeMethods.xmax_realtime_connect_stream_cancellable(
                value, 0, null, &IsRequestCancelled, (void*)GCHandle.ToIntPtr(cancellation)
            );
            if (result < 0) token.ThrowIfCancellationRequested();
            NativeError.Check(result);
            return result;
        }
        finally { cancellation.Free(); }
    }

    private static unsafe ulong StartStream(
        nint value,
        ulong revision,
        GenerationContext? context,
        bool faceRestoration,
        bool? safetyCheck,
        CancellationToken cancellationToken
    )
    {
        using var prompt = new Utf8(context?.Prompt);
        using var reference = new Utf8(context?.ReferencePath);
        var native = new xmax_generation_context
        {
            struct_size = (uint)sizeof(xmax_generation_context),
            prompt = prompt.Pointer,
            reference_path = reference.Pointer,
            face_restoration = faceRestoration ? 1 : 0
        };
        ulong remote;
        var cancellation = GCHandle.Alloc(cancellationToken);
        try
        {
            int result = NativeMethods.xmax_realtime_start_generation(
                value, revision, context is null ? null : &native, faceRestoration ? 1 : 0,
                safetyCheck switch { true => 1, false => 0, null => -1 },
                &remote, revision == 0 ? 1 : 0, &IsRequestCancelled, (void*)GCHandle.ToIntPtr(cancellation));
            if (result < 0) cancellationToken.ThrowIfCancellationRequested();
            NativeError.Check(result);
            return remote;
        }
        finally { cancellation.Free(); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int IsRequestCancelled(nint context) =>
        ((CancellationToken)GCHandle.FromIntPtr(context).Target!).IsCancellationRequested ? 1 : 0;
}
