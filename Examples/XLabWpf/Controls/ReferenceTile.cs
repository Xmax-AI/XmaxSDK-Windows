//
//  ReferenceTile.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows;
using System.Windows.Controls;
using XLabWpf.Services;
using XLab.Shared.ViewModels;

namespace XLabWpf.Controls;

/// <summary>
/// A WPF button for a reference tile or upload action.
/// </summary>
public sealed class ReferenceTile : Button
{
    /// <summary>
    /// Hooks thumbnail loading to the tile's data and visibility.
    /// </summary>
    public ReferenceTile()
    {
        Loaded += (_, _) => LoadThumbnail();
        IsVisibleChanged += (_, _) =>
        {
            if (IsVisible)
                LoadThumbnail();
        };
        DataContextChanged += (_, _) => LoadThumbnail();
    }

    /// <summary>
    /// Retries a failed thumbnail load before forwarding the click.
    /// </summary>
    protected override void OnClick()
    {
        if (DataContext is ReferenceItem { HasError: true, Thumbnail: null } item)
        {
            item.HasError = false;
            LoadThumbnail();
        }
        base.OnClick();
    }

    /// <summary>
    /// Loads the bound reference thumbnail when the tile is visible.
    /// </summary>
    private async void LoadThumbnail()
    {
        if (!IsVisible ||
            DataContext is not ReferenceItem item ||
            item.IsUpload ||
            item.IsLoading ||
            item.Thumbnail is not null ||
            item.HasError)
            return;
        item.IsLoading = true;
        try
        {
            item.Thumbnail = await ThumbnailCache.LoadAsync(item.ThumbnailUrl);
            item.HasError = false;
        }
        catch (Exception error)
        {
            item.HasError = true;
            item.Error = "Unable to load thumbnail — click to retry. " + error.Message;
        }
        finally
        {
            item.IsLoading = false;
        }
    }
}
