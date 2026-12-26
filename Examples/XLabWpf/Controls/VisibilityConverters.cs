//
//  VisibilityConverters.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Globalization;
using System.Windows;
using System.Windows.Data;

namespace XLabWpf.Controls;

/// <summary>
/// Shows content unless the bound value is true.
/// </summary>
public sealed class FalseVisibleConverter : IValueConverter
{
    /// <summary>
    /// Maps the source flag to visibility.
    /// </summary>
    /// <param name="value">The source flag.</param>
    /// <param name="target">The requested target type.</param>
    /// <param name="parameter">The unused converter parameter.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>Collapsed for true, otherwise visible.</returns>
    public object Convert(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => value is true ? Visibility.Collapsed : Visibility.Visible;

    /// <summary>
    /// Leaves the source unchanged on reverse conversion.
    /// </summary>
    /// <param name="value">The target value.</param>
    /// <param name="target">The requested source type.</param>
    /// <param name="parameter">The converter parameter.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>The binding sentinel that suppresses the update.</returns>
    public object ConvertBack(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => Binding.DoNothing;
}

/// <summary>
/// Shows content for the selected generation mode.
/// </summary>
public sealed class ModeVisibleConverter : IValueConverter
{
    /// <summary>
    /// Compares the current mode with the mode assigned to a panel.
    /// </summary>
    /// <param name="value">The current generation mode.</param>
    /// <param name="target">The requested target type.</param>
    /// <param name="parameter">The mode represented by the panel.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>Visible for a matching mode, otherwise collapsed.</returns>
    public object Convert(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => Equals(
        value,
        parameter
    ) ? Visibility.Visible : Visibility.Collapsed;

    /// <summary>
    /// Leaves the source unchanged on reverse conversion.
    /// </summary>
    /// <param name="value">The target value.</param>
    /// <param name="target">The requested source type.</param>
    /// <param name="parameter">The converter parameter.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>The binding sentinel that suppresses the update.</returns>
    public object ConvertBack(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => Binding.DoNothing;
}

/// <summary>
/// Binds a mode selector's checked state to the selected generation mode.
/// </summary>
public sealed class ModeCheckedConverter : IValueConverter
{
    /// <summary>
    /// Checks whether the selector represents the current mode.
    /// </summary>
    /// <param name="value">The current generation mode.</param>
    /// <param name="target">The requested target type.</param>
    /// <param name="parameter">The mode represented by this selector.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>True when the modes match.</returns>
    public object Convert(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => Equals(
        value,
        parameter
    );

    /// <summary>
    /// Applies a newly checked mode without changing the source on uncheck.
    /// </summary>
    /// <param name="value">The new checked state.</param>
    /// <param name="target">The requested source type.</param>
    /// <param name="parameter">The mode represented by this selector.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>The selected mode or the sentinel that suppresses the update.</returns>
    public object ConvertBack(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => value is true ? parameter : Binding.DoNothing;
}

/// <summary>
/// Computes rounded ends for a capsule from its height.
/// </summary>
public sealed class CapsuleRadiusConverter : IValueConverter
{
    /// <summary>
    /// Converts a control height to a uniform corner radius.
    /// </summary>
    /// <param name="value">The control height in device-independent pixels.</param>
    /// <param name="target">The requested target type.</param>
    /// <param name="parameter">The unused converter parameter.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>Half the height, or a radius of 18 when the height is unavailable.</returns>
    public object Convert(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => new CornerRadius(value is double height ? height / 2 : 18);

    /// <summary>
    /// Leaves the source unchanged on reverse conversion.
    /// </summary>
    /// <param name="value">The target value.</param>
    /// <param name="target">The requested source type.</param>
    /// <param name="parameter">The converter parameter.</param>
    /// <param name="culture">The binding culture.</param>
    /// <returns>The binding sentinel that suppresses the update.</returns>
    public object ConvertBack(
        object value,
        Type target,
        object parameter,
        CultureInfo culture
    ) => Binding.DoNothing;
}
