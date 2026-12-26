//
//  Theme.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Data;
using Microsoft.UI.Xaml.Markup;
using Microsoft.UI.Xaml.Media;
using Windows.UI;

namespace XLabWinUI.Controls;

/// <summary>
/// Shared WinUI resources and factories for XLab controls.
/// </summary>
internal static class Theme
{
    /// <summary>
    /// The typeface used for XLab labels and buttons.
    /// </summary>
    internal static readonly FontFamily Font = new("ms-appx:///Assets/DMSans.ttf#DM Sans");

    /// <summary>
    /// Creates a solid brush from a hexadecimal color.
    /// </summary>
    /// <param name="hex">The hexadecimal color string.</param>
    /// <returns>The corresponding WinUI brush.</returns>
    internal static SolidColorBrush Brush(
        string hex
    )
    {
        string text = hex.TrimStart('#');
        uint value = Convert.ToUInt32(
            text,
            16
        );
        return new(Color.FromArgb(
            text.Length == 8 ? (byte)(value >> 24) : (byte)255,
            (byte)(value >> 16),
            (byte)(value >> 8),
            (byte)value
        ));
    }

    /// <summary>
    /// The control template used by custom buttons.
    /// </summary>
    internal static readonly ControlTemplate ButtonTemplate = (ControlTemplate)XamlReader.Load("""
        <ControlTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" TargetType="Button">
          <Border Background="{TemplateBinding Background}" BorderBrush="{TemplateBinding BorderBrush}" BorderThickness="{TemplateBinding BorderThickness}" CornerRadius="{TemplateBinding CornerRadius}" Padding="{TemplateBinding Padding}">
            <ContentPresenter Content="{TemplateBinding Content}" HorizontalContentAlignment="{TemplateBinding HorizontalContentAlignment}" VerticalContentAlignment="{TemplateBinding VerticalContentAlignment}"/>
          </Border>
        </ControlTemplate>
        """);

    /// <summary>
    /// Creates a text label with the shared typeface.
    /// </summary>
    /// <param name="text">The label content.</param>
    /// <param name="size">The font size in device-independent pixels.</param>
    /// <param name="color">The hexadecimal foreground color.</param>
    /// <returns>The configured label.</returns>
    internal static TextBlock Text(
        string text = "",
        double size = 13,
        string color = "#111318"
    ) => new()
    {
        Text = text,
        FontFamily = Font,
        FontSize = size,
        Foreground = Brush(color),
        VerticalAlignment = VerticalAlignment.Center
    };

    /// <summary>
    /// Attaches a binding to a control property.
    /// </summary>
    /// <param name="target">The target object.</param>
    /// <param name="property">The property to bind.</param>
    /// <param name="path">The source property path.</param>
    /// <param name="source">The explicit source, if supplied.</param>
    /// <param name="mode">The direction of updates.</param>
    internal static void Bind(
        DependencyObject target,
        DependencyProperty property,
        string path,
        object? source = null,
        BindingMode mode = BindingMode.OneWay
    )
    {
        var binding = new Binding { Path = new PropertyPath(path), Mode = mode };
        if (source is not null)
            binding.Source = source;
        BindingOperations.SetBinding(
            target,
            property,
            binding
        );
    }

    /// <summary>
    /// Creates a link-style button.
    /// </summary>
    /// <param name="text">The visible link text.</param>
    /// <param name="action">The action to invoke on selection.</param>
    /// <returns>The configured button.</returns>
    internal static Button Link(
        string text,
        Action action
    )
    {
        var button = new Button
        {
            Template = ButtonTemplate,
            Content = Text(
                text,
                13,
                "#6B7380"
            ),
            Padding = new(0),
            Background = Brush("#00FFFFFF"),
            BorderThickness = new(0),
            Height = 36
        };
        button.Click += (_, _) => action();
        return button;
    }
}
