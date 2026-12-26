//
//  ReferenceCatalog.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Text.Json;
using System.Reflection;
using XLab.Shared.ViewModels;

namespace XLab.Shared.Services;

/// <summary>
/// Reads the reference presets embedded in the shared assembly.
/// </summary>
internal static class ReferenceCatalog
{
    /// <summary>
    /// Creates reference items in catalog order.
    /// </summary>
    /// <returns>The items used to populate the generation modes.</returns>
    internal static IReadOnlyList<ReferenceItem> Load()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("XLab.Shared.presets.json")!;
        using var document = JsonDocument.Parse(stream);
        return document.RootElement.EnumerateArray().Select(item => new ReferenceItem
        {
            Id = item.GetProperty("id").GetString()!,
            Mode = item.GetProperty("mode").GetString()!,
            Name = item.GetProperty("name").GetString()!,
            ThumbnailUrl = item.GetProperty("thumbnail").GetString()!,
            ReferenceUrl = item.GetProperty("reference").GetString()!
        }).ToList();
    }
}
