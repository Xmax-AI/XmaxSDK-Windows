//
//  LocalPreviewSignal.cs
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

namespace Xmax.SDK.Rendering;

/// <summary>
/// Coalesces native preview wakeups for one view. Pixels stay in the native latest-frame slot.
/// </summary>
internal sealed class LocalPreviewSignal : IDisposable
{
    /// <summary>The initial permit covers a frame that arrived before the view attached.</summary>
    private readonly SemaphoreSlim ready = new(
        1,
        1
    );

    /// <summary>Cancels a pending wait when either the controller or the view stops.</summary>
    private readonly CancellationTokenSource lifetime;

    /// <summary>Keeps the controller alive through synchronous callback removal.</summary>
    private readonly NativeHandle.Lease lease;

    /// <summary>The stream identity shared by successive cameras on this track.</summary>
    private readonly ulong revision;

    /// <summary>The native registration key and managed root for this view's semaphore.</summary>
    private GCHandle context;

    /// <summary>Registers a single preview worker for the specified local stream.</summary>
    internal unsafe LocalPreviewSignal(
        NativeHandle handle,
        ulong revision,
        CancellationToken controllerStop,
        CancellationToken viewStop
    )
    {
        this.revision = revision;
        lease = handle.Borrow();
        try
        {
            lifetime = CancellationTokenSource.CreateLinkedTokenSource(
                controllerStop,
                viewStop
            );
            context = GCHandle.Alloc(ready);
            SetSignal((nint)(delegate* unmanaged[Cdecl]<nint, void>)&Notify);
        }
        catch
        {
            Release();
            throw;
        }
    }

    /// <summary>Waits for permission to check the latest frame or cancellation by either owner.</summary>
    internal Task WaitAsync() => ready.WaitAsync(lifetime.Token);

    /// <summary>Installs the native wakeup, or removes it synchronously for a null callback.</summary>
    private unsafe void SetSignal(
        nint callback
    )
    {
        NativeError.Check(NativeMethods.xmax_realtime_set_local_preview_signal(
            lease.Value,
            revision,
            (void*)GCHandle.ToIntPtr(context),
            callback
        ));
    }

    /// <summary>
    /// Signals at most one pending acquisition. Native callbacks run serially with each other
    /// and with removal, so only the waiting worker can decrease the count during this call.
    /// </summary>
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Notify(
        nint context
    )
    {
        var ready = (SemaphoreSlim)GCHandle.FromIntPtr(context).Target!;
        if (ready.CurrentCount == 0)
            ready.Release();
    }

    /// <summary>Releases resources once native code can no longer use the context.</summary>
    private void Release()
    {
        if (context.IsAllocated)
            context.Free();
        lease.Dispose();
        lifetime?.Dispose();
        ready.Dispose();
    }

    /// <summary>
    /// Detaches this view and releases its borrowed controller handle.
    /// </summary>
    public void Dispose()
    {
        if (!context.IsAllocated)
            return;

        SetSignal(0);
        Release();
    }
}
