//
//  CenteredWrapPanel.cs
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
/// A wrapping panel that centers each row of reference tiles independently.
/// </summary>
public sealed class CenteredWrapPanel : Panel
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
        foreach (UIElement child in InternalChildren)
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
                Math.Ceiling((double)InternalChildren.Count / columns) * Pitch - 12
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
        for (int i = 0; i < InternalChildren.Count; ++i)
        {
            int row = i / columns, count = Math.Min(columns, InternalChildren.Count - row * columns);
            double start = (final.Width - (count * Pitch - 12)) / 2;
            InternalChildren[i].Arrange(new Rect(
                start + i % columns * Pitch,
                row * Pitch,
                Cell,
                Cell
            ));
        }
        return final;
    }
}
