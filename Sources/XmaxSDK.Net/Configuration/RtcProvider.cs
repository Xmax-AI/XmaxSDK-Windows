//
//  RtcProvider.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK.Interop;

namespace Xmax.SDK;

/// <summary>The RTC service used by one realtime controller.</summary>
public enum RtcProvider
{
    /// <summary>Tencent Cloud TRTC.</summary>
    Trtc,
    /// <summary>Agora RTC.</summary>
    Agora,
    /// <summary>Volcengine RTC.</summary>
    VeRtc
}

/// <summary>Resolves transport IDs and the adapters included in the installed runtime.</summary>
internal static class RtcProviders
{
    /// <summary>Returns the exact provider value accepted by the session endpoint.</summary>
    internal static string Identifier(RtcProvider provider) => provider switch
    {
        RtcProvider.Agora => "agora",
        RtcProvider.Trtc => "trtc",
        RtcProvider.VeRtc => "vertc",
        _ => throw new ArgumentOutOfRangeException(nameof(provider))
    };

    /// <summary>Returns the default for a built-in or custom model ID.</summary>
    internal static RtcProvider Default(string model) => model == "x2.0" ? RtcProvider.VeRtc : RtcProvider.Agora;

    /// <summary>Checks the native adapter set without creating any RTC engines.</summary>
    internal static unsafe bool Available(RtcProvider provider)
    {
        NativeLibraryLoader.Initialize();
        using var name = new Utf8(Identifier(provider));
        return NativeMethods.xmax_rtc_provider_available(name.Pointer) != 0;
    }
}
