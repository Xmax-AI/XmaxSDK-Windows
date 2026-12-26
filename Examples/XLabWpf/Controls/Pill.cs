//
//  Pill.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows;
using System.Windows.Controls;

namespace XLabWpf.Controls;

/// <summary>
/// A rounded toolbar button with optional text, icon, and emphasis styles.
/// </summary>
public sealed class Pill : Button
{
    /// <summary>
    /// Identifies the Text dependency property.
    /// </summary>
    public static readonly DependencyProperty TextProperty = DependencyProperty.Register(
        nameof(Text),
        typeof(string),
        typeof(Pill),
        new PropertyMetadata("")
    );

    /// <summary>
    /// Identifies the Glyph dependency property.
    /// </summary>
    public static readonly DependencyProperty GlyphProperty = DependencyProperty.Register(
        nameof(Glyph),
        typeof(string),
        typeof(Pill),
        new PropertyMetadata("")
    );

    /// <summary>
    /// Identifies the Primary dependency property.
    /// </summary>
    public static readonly DependencyProperty PrimaryProperty = DependencyProperty.Register(
        nameof(Primary),
        typeof(bool),
        typeof(Pill),
        new PropertyMetadata(false)
    );

    /// <summary>
    /// Identifies the Accent dependency property.
    /// </summary>
    public static readonly DependencyProperty AccentProperty = DependencyProperty.Register(
        nameof(Accent),
        typeof(bool),
        typeof(Pill),
        new PropertyMetadata(false)
    );

    /// <summary>
    /// Identifies the Destructive dependency property.
    /// </summary>
    public static readonly DependencyProperty DestructiveProperty = DependencyProperty.Register(
        nameof(Destructive),
        typeof(bool),
        typeof(Pill),
        new PropertyMetadata(false)
    );

    /// <summary>
    /// Identifies the TrailingGlyph dependency property.
    /// </summary>
    public static readonly DependencyProperty TrailingGlyphProperty = DependencyProperty.Register(
        nameof(TrailingGlyph),
        typeof(bool),
        typeof(Pill),
        new PropertyMetadata(false)
    );

    /// <summary>
    /// Identifies the ShowsShadow dependency property.
    /// </summary>
    public static readonly DependencyProperty ShowsShadowProperty = DependencyProperty.Register(
        nameof(ShowsShadow),
        typeof(bool),
        typeof(Pill),
        new PropertyMetadata(true)
    );

    /// <summary>
    /// Identifies the LabelVerticalOffset dependency property.
    /// </summary>
    public static readonly DependencyProperty LabelVerticalOffsetProperty = DependencyProperty.Register(
        nameof(LabelVerticalOffset),
        typeof(double),
        typeof(Pill),
        new PropertyMetadata(0d)
    );

    /// <summary>
    /// Gets or sets the button caption.
    /// </summary>
    public string Text
    {
        get => (string)GetValue(TextProperty);
        set => SetValue(
            TextProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets the name of the icon beside the caption.
    /// </summary>
    public string Glyph
    {
        get => (string)GetValue(GlyphProperty);
        set => SetValue(
            GlyphProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets whether to use the primary action style.
    /// </summary>
    public bool Primary
    {
        get => (bool)GetValue(PrimaryProperty);
        set => SetValue(
            PrimaryProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets whether to emphasize the button with the accent color.
    /// </summary>
    public bool Accent
    {
        get => (bool)GetValue(AccentProperty);
        set => SetValue(
            AccentProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets whether to highlight a destructive action.
    /// </summary>
    public bool Destructive
    {
        get => (bool)GetValue(DestructiveProperty);
        set => SetValue(
            DestructiveProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets whether to place the icon after the caption.
    /// </summary>
    public bool TrailingGlyph
    {
        get => (bool)GetValue(TrailingGlyphProperty);
        set => SetValue(
            TrailingGlyphProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets whether the button template displays a shadow.
    /// </summary>
    public bool ShowsShadow
    {
        get => (bool)GetValue(ShowsShadowProperty);
        set => SetValue(
            ShowsShadowProperty,
            value
        );
    }

    /// <summary>
    /// Gets or sets the vertical adjustment of the caption in device-independent pixels.
    /// </summary>
    public double LabelVerticalOffset
    {
        get => (double)GetValue(LabelVerticalOffsetProperty);
        set => SetValue(
            LabelVerticalOffsetProperty,
            value
        );
    }
}
