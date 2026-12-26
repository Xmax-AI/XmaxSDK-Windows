//
//  IThumbnailLoader.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace XLab.Shared.Platform;

/// <summary>
/// Loads reference thumbnails in the image format used by the host UI.
/// </summary>
internal interface IThumbnailLoader
{
    /// <summary>
    /// Loads a thumbnail for a reference tile.
    /// </summary>
    /// <param name="source">The local path or image URL.</param>
    /// <returns>A task that supplies the platform image for the tile.</returns>
    Task<object> LoadAsync(
        string source
    );
}
