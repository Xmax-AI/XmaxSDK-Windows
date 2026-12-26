//
//  Surfaces.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Numerics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Hosting;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;

namespace XLabWinUI.Controls;

/// <summary>
/// Applies a rounded composition clip that follows the element's size.
/// </summary>
internal static class RoundedClip
{
    /// <summary>
    /// Attaches a clip and updates its geometry on resize.
    /// </summary>
    /// <param name="element">The element to clip.</param>
    /// <param name="radius">The corner radius in device-independent pixels.</param>
    internal static void Attach(
        FrameworkElement element,
        float radius
    )
    {
        void Apply()
        {
            var visual = ElementCompositionPreview.GetElementVisual(element);
            var geometry = visual.Compositor.CreateRoundedRectangleGeometry();
            geometry.Size = new(
                (float)element.ActualWidth,
                (float)element.ActualHeight
            );
            geometry.CornerRadius = new(
                radius,
                radius
            );
            visual.Clip = visual.Compositor.CreateGeometricClip(geometry);
        }
        element.SizeChanged += (_, _) => Apply();
        element.Loaded += (_, _) => Apply();
    }
}

/// <summary>
/// A checkerboard background for the video area.
/// </summary>
internal sealed class CheckerboardSurface : Canvas
{
    /// <summary>
    /// Creates the checkerboard surface.
    /// </summary>
    internal CheckerboardSurface()
    {
        Background = Theme.Brush("#37373B");
        RoundedClip.Attach(
            this,
            24
        );
        SizeChanged += (_, _) =>
        {
            Children.Clear();
            for (int row = 0; row * 38 < ActualHeight; ++row)
                for (int column = 0; column * 38 < ActualWidth; ++column)
                {
                    var cell = new Rectangle
                    {
                        Width = 38,
                        Height = 38,
                        Fill = Theme.Brush((row + column) % 2 == 0 ? "#434347" : "#37373B")
                    };
                    SetLeft(
                        cell,
                        column * 38
                    );
                    SetTop(
                        cell,
                        row * 38
                    );
                    Children.Add(cell);
                }
        };
    }
}

/// <summary>
/// A wrapping panel that centers each row of reference tiles independently.
/// </summary>
internal sealed class CenteredWrapPanel : Panel
{
    private const double Cell = 84, Pitch = 96;

    /// <summary>
    /// Measures the tiles and computes the space needed for all rows.
    /// </summary>
    /// <param name="available">The available layout size.</param>
    /// <returns>The desired panel size.</returns>
    protected override Size MeasureOverride(
        Size available
    )
    {
        foreach (UIElement child in Children)
            child.Measure(new(
                Cell,
                Cell
            ));
        int columns = Math.Max(
            1,
            (int)Math.Floor((double.IsInfinity(available.Width) ? 1304 : available.Width + 12) / Pitch)
        );
        return new(
            double.IsInfinity(available.Width) ? columns * Pitch - 12 : available.Width,
            Math.Max(
                0,
                Math.Ceiling((double)Children.Count / columns) * Pitch - 12
            )
        );
    }

    /// <summary>
    /// Arranges each row around the horizontal center of the panel.
    /// </summary>
    /// <param name="final">The allocated panel size.</param>
    /// <returns>The size occupied by the panel.</returns>
    protected override Size ArrangeOverride(
        Size final
    )
    {
        int columns = Math.Max(1, (int)Math.Floor((final.Width + 12) / Pitch));
        for (int i = 0; i < Children.Count; ++i)
        {
            int row = i / columns, count = Math.Min(columns, Children.Count - row * columns);
            Children[i].Arrange(new Rect(
                (final.Width - (count * Pitch - 12)) / 2 + i % columns * Pitch,
                row * Pitch,
                Cell,
                Cell
            ));
        }
        return final;
    }
}
