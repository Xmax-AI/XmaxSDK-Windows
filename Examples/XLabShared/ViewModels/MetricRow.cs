//
//  MetricRow.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.ComponentModel;

namespace XLab.Shared.ViewModels;

/// <summary>
/// A labeled measurement displayed in the video statistics overlay.
/// </summary>
/// <param name="label">The fixed label for the measurement.</param>
internal sealed class MetricRow(
    string label
) : INotifyPropertyChanged
{
    /// <summary>
    /// Gets the measurement label.
    /// </summary>
    public string Label { get; } = label;

    private string value = "—";

    /// <summary>
    /// Gets or sets the formatted reading shown beside the label.
    /// </summary>
    public string Value
    {
        get => value;
        set
        {
            this.value = value;
            PropertyChanged?.Invoke(
                this,
                new(nameof(Value))
            );
        }
    }

    /// <inheritdoc/>
    public event PropertyChangedEventHandler? PropertyChanged;
}
