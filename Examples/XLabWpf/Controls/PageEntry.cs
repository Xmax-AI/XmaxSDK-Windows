//
//  PageEntry.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;

namespace XLabWpf.Controls;

/// <summary>
/// An attached behavior that animates a page when it becomes visible.
/// </summary>
/// <remarks>
/// The page fades in and moves 14 device-independent pixels over 450 milliseconds.
/// </remarks>
public static class PageEntry
{
    /// <summary>
    /// Identifies the Enabled attached property.
    /// </summary>
    public static readonly DependencyProperty EnabledProperty = DependencyProperty.RegisterAttached(
        "Enabled",
        typeof(bool),
        typeof(PageEntry),
        new PropertyMetadata(
            false,
            EnabledChanged
        )
    );

    private static readonly DependencyProperty PendingProperty = DependencyProperty.RegisterAttached(
        "Pending",
        typeof(DispatcherOperation),
        typeof(PageEntry)
    );

    /// <summary>
    /// Reads the page entry setting.
    /// </summary>
    /// <param name="target">The element to inspect.</param>
    /// <returns>True when the entry behavior is enabled.</returns>
    public static bool GetEnabled(
        DependencyObject target
    ) => (bool)target.GetValue(EnabledProperty);

    /// <summary>
    /// Controls the entry animation for a page.
    /// </summary>
    /// <param name="target">The element to configure.</param>
    /// <param name="value">Whether to enable the behavior.</param>
    public static void SetEnabled(
        DependencyObject target,
        bool value
    ) => target.SetValue(
        EnabledProperty,
        value
    );

    /// <summary>
    /// Updates the page event subscriptions when the behavior changes.
    /// </summary>
    /// <param name="target">The affected element.</param>
    /// <param name="args">The old and new settings.</param>
    private static void EnabledChanged(
        DependencyObject target,
        DependencyPropertyChangedEventArgs args
    )
    {
        if (target is not FrameworkElement page)
            return;
        if ((bool)args.NewValue)
        {
            page.RenderTransform = new TranslateTransform();
            page.Loaded += Loaded;
            page.Unloaded += Unloaded;
            page.IsVisibleChanged += VisibilityChanged;
            if (page.IsLoaded)
                Reveal(page);
        }
        else
        {
            page.Loaded -= Loaded;
            page.Unloaded -= Unloaded;
            page.IsVisibleChanged -= VisibilityChanged;
            Reset(page);
        }
    }

    /// <summary>
    /// Starts the entry behavior when a page loads.
    /// </summary>
    /// <param name="sender">The page that loaded.</param>
    /// <param name="args">The routed load event.</param>
    private static void Loaded(
        object sender,
        RoutedEventArgs args
    ) => Reveal((FrameworkElement)sender);

    /// <summary>
    /// Clears the transition when a page leaves the visual tree.
    /// </summary>
    /// <param name="sender">The unloaded page.</param>
    /// <param name="args">The routed unload event.</param>
    private static void Unloaded(
        object sender,
        RoutedEventArgs args
    ) => Reset((FrameworkElement)sender);

    /// <summary>
    /// Responds to changes in page visibility.
    /// </summary>
    /// <param name="sender">The affected page.</param>
    /// <param name="args">The visibility change.</param>
    private static void VisibilityChanged(
        object sender,
        DependencyPropertyChangedEventArgs args
    ) => Reveal((FrameworkElement)sender);

    /// <summary>
    /// Restores the page's resting visual state.
    /// </summary>
    /// <param name="page">The page to reset.</param>
    private static void Reset(
        FrameworkElement page
    )
    {
        (page.GetValue(PendingProperty) as DispatcherOperation)?.Abort();
        page.ClearValue(PendingProperty);
        page.BeginAnimation(
            UIElement.OpacityProperty,
            null
        );
        if (page.RenderTransform is TranslateTransform shift)
            shift.BeginAnimation(
                TranslateTransform.YProperty,
                null
            );
    }

    /// <summary>
    /// Plays the entry animation when system settings allow.
    /// </summary>
    /// <param name="page">The page to reveal.</param>
    private static void Reveal(
        FrameworkElement page
    )
    {
        Reset(page);
        if (!page.IsVisible)
            return;
        page.SetValue(
            PendingProperty,
            page.Dispatcher.InvokeAsync(
                () =>
                {
                    page.ClearValue(PendingProperty);
                    if (!page.IsLoaded || !page.IsVisible || !SystemParameters.ClientAreaAnimation)
                        return;
                    page.BeginAnimation(
                        UIElement.OpacityProperty,
                        Animation(0, 1)
                    );
                    ((TranslateTransform)page.RenderTransform).BeginAnimation(
                        TranslateTransform.YProperty,
                        Animation(14, 0)
                    );
                },
                DispatcherPriority.Loaded
            )
        );
    }

    /// <summary>
    /// Creates a keyframe animation for one page transition property.
    /// </summary>
    /// <param name="from">The initial value.</param>
    /// <param name="to">The final value.</param>
    /// <returns>The configured keyframe animation.</returns>
    private static DoubleAnimationUsingKeyFrames Animation(
        double from,
        double to
    ) => new()
    {
        Duration = TimeSpan.FromMilliseconds(450),
        FillBehavior = FillBehavior.Stop,
        KeyFrames =
        {
            new LinearDoubleKeyFrame(
                from,
                KeyTime.FromTimeSpan(TimeSpan.Zero)
            ),
            new SplineDoubleKeyFrame(
                to,
                KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(450)),
                new KeySpline(0, 0, .58, 1)
            )
        }
    };
}
