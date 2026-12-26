//
//  ReferenceItem.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.ComponentModel;
using System.Runtime.CompilerServices;

namespace XLab.Shared.ViewModels;

/// <summary>
/// A selectable image reference or upload action in a generation category.
/// </summary>
internal sealed class ReferenceItem : INotifyPropertyChanged
{
    /// <summary>
    /// Gets the reference identifier.
    /// </summary>
    public string Id { get; init; } = "";

    /// <summary>
    /// Gets the generation mode that owns the tile.
    /// </summary>
    public string Mode { get; init; } = "charx";

    /// <summary>
    /// Gets the caption below the thumbnail.
    /// </summary>
    public string Name { get; init; } = "";

    /// <summary>
    /// Gets the source URL for the thumbnail.
    /// </summary>
    public string ThumbnailUrl { get; init; } = "";

    /// <summary>
    /// Gets or sets the image URL submitted for generation.
    /// </summary>
    public string ReferenceUrl { get; set; } = "";

    /// <summary>
    /// Gets the local image path for a user upload.
    /// </summary>
    public string? LocalPath { get; init; }

    /// <summary>
    /// Gets whether the tile opens the upload picker.
    /// </summary>
    public bool IsUpload { get; init; }

    private bool selected, loading, failed, uploading;
    private object? thumbnail;
    private string error = "";

    /// <summary>
    /// Gets or sets whether this reference is currently selected.
    /// </summary>
    public bool IsSelected
    {
        get => selected;
        set
        {
            if (selected == value)
                return;
            selected = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets whether the thumbnail is loading.
    /// </summary>
    public bool IsLoading
    {
        get => loading;
        set
        {
            loading = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets whether the tile should offer a retry.
    /// </summary>
    public bool HasError
    {
        get => failed;
        set
        {
            failed = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets whether the reference image is being uploaded.
    /// </summary>
    public bool IsUploading
    {
        get => uploading;
        set
        {
            uploading = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets the failure message associated with the tile.
    /// </summary>
    public string Error
    {
        get => error;
        set
        {
            error = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets the platform image displayed in the tile.
    /// </summary>
    public object? Thumbnail
    {
        get => thumbnail;
        set
        {
            thumbnail = value;
            Changed();
        }
    }

    /// <inheritdoc/>
    public event PropertyChangedEventHandler? PropertyChanged;

    /// <summary>
    /// Notifies bindings of a property change.
    /// </summary>
    /// <param name="name">The property name, inferred from the caller by default.</param>
    private void Changed(
        [CallerMemberName] string? name = null
    ) => PropertyChanged?.Invoke(
        this,
        new(name)
    );
}
