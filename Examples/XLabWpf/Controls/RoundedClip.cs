//
//  RoundedClip.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows;
using System.Windows.Media;

namespace XLabWpf.Controls;

/// <summary>
/// An attached behavior that keeps a rounded clip aligned with an element.
/// </summary>
public static class RoundedClip
{
    /// <summary>
    /// Identifies the Radius attached property.
    /// </summary>
    public static readonly DependencyProperty RadiusProperty = DependencyProperty.RegisterAttached(
        "Radius",
        typeof(double),
        typeof(RoundedClip),
        new PropertyMetadata(
            0d,
            Changed
        )
    );

    /// <summary>
    /// Reads the corner radius used for clipping.
    /// </summary>
    /// <param name="value">The element to inspect.</param>
    /// <returns>The radius in device-independent pixels.</returns>
    public static double GetRadius(
        DependencyObject value
    ) => (double)value.GetValue(RadiusProperty);

    /// <summary>
    /// Sets the radius of the element's rounded clip.
    /// </summary>
    /// <param name="value">The element to clip.</param>
    /// <param name="radius">The corner radius in device-independent pixels.</param>
    public static void SetRadius(
        DependencyObject value,
        double radius
    ) => value.SetValue(
        RadiusProperty,
        radius
    );

    /// <summary>
    /// Updates the clip and its resize subscription when the radius changes.
    /// </summary>
    /// <param name="value">The affected element.</param>
    /// <param name="args">The radius change.</param>
    private static void Changed(
        DependencyObject value,
        DependencyPropertyChangedEventArgs args
    )
    {
        if (value is not FrameworkElement element)
            return;
        element.SizeChanged -= Resize;
        element.SizeChanged += Resize;
        Apply(element);
    }

    /// <summary>
    /// Recomputes the clip after a size change.
    /// </summary>
    /// <param name="sender">The resized element.</param>
    /// <param name="args">The new and previous sizes.</param>
    private static void Resize(
        object sender,
        SizeChangedEventArgs args
    ) => Apply((FrameworkElement)sender);

    /// <summary>
    /// Fits a rounded rectangle to the element's current bounds.
    /// </summary>
    /// <param name="element">The element to clip.</param>
    private static void Apply(
        FrameworkElement element
    ) => element.Clip = new RectangleGeometry(
        new Rect(
            0,
            0,
            element.ActualWidth,
            element.ActualHeight
        ),
        GetRadius(element),
        GetRadius(element)
    );
}
