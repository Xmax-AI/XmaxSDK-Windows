//
//  RealtimeConfiguration.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK;

/// <summary>
/// The model and initial automatic-quality policy for one realtime controller.
/// </summary>
public sealed record RealtimeConfiguration
{

    private RealtimeModel model = XmaxClient.DefaultModel;
    private string? customId;

    /// <summary>The explicit selection sent to the service, or null to omit the field.</summary>
    internal RtcProvider? RequestedProvider { get; private init; }

    /// <summary>The RTC service fixed for the lifetime of this controller.</summary>
    public RtcProvider Provider
    {
        get => RequestedProvider ?? RtcProviders.Default(RequestedModelId);
        init
        {
            _ = RtcProviders.Identifier(value);
            RequestedProvider = value;
        }
    }

    /// <summary>Creates a configuration with the Windows defaults.</summary>
    public RealtimeConfiguration() { }

    /// <summary>Creates a configuration for a known realtime model.</summary>
    public RealtimeConfiguration(RealtimeModel model, bool isAdaptiveQualityEnabled)
        : this(model, null, isAdaptiveQualityEnabled) { }

    /// <summary>Configures a model and an optional RTC service. Omit the provider to use the model default.</summary>
    public RealtimeConfiguration(RealtimeModel model, RtcProvider? provider = null, bool isAdaptiveQualityEnabled = true)
    {
        Model = model;
        if (provider is { } selected) Provider = selected;
        IsAdaptiveQualityEnabled = isAdaptiveQualityEnabled;
    }

    /// <summary>Uses the exact server ID. Unknown IDs use X2.1 capabilities locally.</summary>
    public RealtimeConfiguration(string model, bool isAdaptiveQualityEnabled)
        : this(model, null, isAdaptiveQualityEnabled) { }

    /// <summary>Configures a server model ID and an optional RTC service.</summary>
    public RealtimeConfiguration(string model, RtcProvider? provider = null, bool isAdaptiveQualityEnabled = true)
    {
        if (provider is { } selected) Provider = selected;
        ArgumentException.ThrowIfNullOrWhiteSpace(model);
        if (model.Contains('\0')) throw new ArgumentException("Model ID cannot contain NUL.", nameof(model));
        IsAdaptiveQualityEnabled = isAdaptiveQualityEnabled;
        foreach (var candidate in Enum.GetValues<RealtimeModel>())
        {
            if (candidate.Id != model) continue;
            Model = candidate;
            return;
        }
        customId = model;
    }

    internal string RequestedModelId => customId ?? Model.Id;

    /// <summary>The model used for local media capabilities. The default is X2.1.</summary>
    public RealtimeModel Model
    {
        get => model;
        init { model = value; customId = null; }
    }

    /// <summary>
    /// Gets whether independent uplink and downlink adaptation is enabled; the default is true.
    /// </summary>
    /// <remarks>
    /// Disabled connections start at the highest quality level and ignore persisted quality history; manual level changes remain available.
    /// </remarks>
    public bool IsAdaptiveQualityEnabled { get; init; } = true;
}
