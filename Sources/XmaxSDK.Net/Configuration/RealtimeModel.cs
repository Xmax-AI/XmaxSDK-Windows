//
//  RealtimeModel.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK;

/// <summary>The service model used for realtime generation.</summary>
public enum RealtimeModel
{
    /// <summary>The X2.1 realtime generation model.</summary>
    [Obsolete("X2.1 will be phased out. Use RealtimeModel.X2_2 for new integrations.")]
    X2_1 = 1,

    /// <summary>The X2.1 Flash realtime generation model.</summary>
    [Obsolete("X2.1 Flash will be phased out. Use RealtimeModel.X2_2Flash for new integrations.")]
    X2_1Flash = 2,

    /// <summary>The X2.2 realtime generation model.</summary>
    X2_2 = 3,

    /// <summary>The X2.2 Flash realtime generation model.</summary>
    X2_2Flash = 4
}

/// <summary>Model identity and local media capabilities.</summary>
public static class RealtimeModelExtensions
{
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<RealtimeModel, ModelInfo> Cache = new();

    private static ModelInfo Capabilities(RealtimeModel model) => Cache.GetOrAdd(model, XmaxClient.GetModelInfo);

    extension(RealtimeModel model)
    {
        /// <summary>The model identifier sent to the realtime service.</summary>
        public string Id => XmaxClient.GetModelIdentifier(model);

        /// <summary>The display name of the model.</summary>
        public string DisplayName => Capabilities(model).DisplayName;

        /// <summary>The RTC services available in this build, with the model default first when available.</summary>
        public IReadOnlyList<RtcProvider> SupportedRtcProviders => XmaxClient.GetSupportedRtcProviders(model.Id);

        /// <summary>The supported camera and generation formats.</summary>
        public IReadOnlyList<RealtimeVideoFormat> SupportedVideoFormats => Capabilities(model).SupportedVideoFormats;

        /// <summary>The minimum input area in pixels.</summary>
        public uint MinimumInputPixels => Capabilities(model).MinimumInputPixels;

        /// <summary>The maximum input area in pixels.</summary>
        public uint MaximumInputPixels => Capabilities(model).MaximumInputPixels;

        /// <summary>The alignment used for variable input sizes.</summary>
        public uint InputSizeAlignment => Capabilities(model).InputSizeAlignment;

        /// <summary>The model's default frames per second.</summary>
        public uint DefaultFrameRate => Capabilities(model).DefaultFrameRate;

        /// <summary>The default camera format on Windows.</summary>
        public RealtimeVideoFormat DefaultCameraFormat => Capabilities(model).DefaultCameraFormat;
    }
}
