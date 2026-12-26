//
//  LoadingIndicator.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Animation;

namespace XLabWinUI.Controls;

/// <summary>
/// A rotating arc that indicates a pending toolbar action.
/// </summary>
/// <remarks>
/// XAML primitives avoid a first-layout failure of the default ProgressRing template
/// in the unpackaged x64 app on Windows on ARM.
/// </remarks>
internal sealed class LoadingIndicator : Grid
{
    private readonly Microsoft.UI.Xaml.Shapes.Path arc = new()
    {
        StrokeThickness = 1.8,
        StrokeStartLineCap = PenLineCap.Round,
        StrokeEndLineCap = PenLineCap.Round,
        Data = new PathGeometry
        {
            Figures =
            {
                new PathFigure
                {
                    StartPoint = new(7, 1.5),
                    Segments =
                    {
                        new ArcSegment
                        {
                            Point = new(1.5, 7),
                            Size = new(5.5, 5.5),
                            IsLargeArc = true,
                            SweepDirection = SweepDirection.Clockwise
                        }
                    }
                }
            }
        }
    };
    private readonly Storyboard rotation = new();
    private bool active;

    /// <summary>
    /// Gets or sets the stroke brush of the rotating arc.
    /// </summary>
    internal Brush? Foreground
    {
        get => arc.Stroke;
        set => arc.Stroke = value;
    }

    /// <summary>
    /// Gets or sets whether the indicator should animate.
    /// </summary>
    internal bool IsActive
    {
        get => active;
        set
        {
            if (active == value)
                return;
            active = value;
            UpdateAnimation();
        }
    }

    /// <summary>
    /// Creates the arc and its rotation animation.
    /// </summary>
    internal LoadingIndicator()
    {
        Width = Height = 14;
        Visibility = Visibility.Collapsed;
        IsHitTestVisible = false;
        VerticalAlignment = VerticalAlignment.Center;
        var transform = new RotateTransform { CenterX = 7, CenterY = 7 };
        arc.RenderTransform = transform;
        Children.Add(arc);
        var animation = new DoubleAnimation
        {
            From = 0,
            To = 360,
            Duration = new(TimeSpan.FromMilliseconds(800)),
            RepeatBehavior = RepeatBehavior.Forever,
            EnableDependentAnimation = true
        };
        Storyboard.SetTarget(
            animation,
            transform
        );
        Storyboard.SetTargetProperty(
            animation,
            "Angle"
        );
        rotation.Children.Add(animation);
        Loaded += (_, _) => UpdateAnimation();
        Unloaded += (_, _) => rotation.Stop();
    }

    /// <summary>
    /// Updates visibility and rotation for the current loading state.
    /// </summary>
    private void UpdateAnimation()
    {
        rotation.Stop();
        if (active && IsLoaded)
            rotation.Begin();
    }
}
