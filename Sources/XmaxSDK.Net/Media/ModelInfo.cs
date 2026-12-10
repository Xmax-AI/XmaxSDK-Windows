//
//  ModelInfo.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK;

/// <summary>
/// The supported formats, defaults, and input limits of a generation model.
/// </summary>
/// <param name="Identifier">The model identifier accepted by realtime configuration.</param>
/// <param name="DisplayName">The model display name.</param>
/// <param name="SupportedVideoFormats">The model-supported generation canvas sizes with their default frame rates.</param>
/// <param name="DefaultCameraFormat">The default camera output format.</param>
/// <param name="MinimumInputPixels">The minimum area in pixels used for external media sizing and adaptive uplink encoding.</param>
/// <param name="MaximumInputPixels">The maximum input-pixel count, expressed as width multiplied by height.</param>
/// <param name="InputSizeAlignment">The canvas dimension alignment used when the model has no fixed format list.</param>
public sealed record ModelInfo(
    string Identifier,
    string DisplayName,
    IReadOnlyList<RealtimeVideoFormat> SupportedVideoFormats,
    RealtimeVideoFormat DefaultCameraFormat,
    uint MinimumInputPixels,
    uint MaximumInputPixels,
    uint InputSizeAlignment
)
{
    /// <summary>The model's default frames per second.</summary>
    public uint DefaultFrameRate { get; init; } = DefaultCameraFormat.Fps;
}
