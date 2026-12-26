//
//  MainWindow.Verification.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Media;
using XLabWpf.Controls;
using XLab.Shared.ViewModels;

namespace XLabWpf.Views;

public partial class MainWindow
{
    /// <summary>
    /// Activates a reference tile for UI verification.
    /// </summary>
    /// <param name="item">The tile's reference item.</param>
    /// <returns>A task that tracks the simulated click.</returns>
    internal async Task ClickReferenceAsync(
        ReferenceItem item
    )
    {
        Model.SelectedMode = item.Mode;
        Workspace.UpdateLayout();
        var tile = Descendants<ReferenceTile>(Workspace).First(button => ReferenceEquals(
            button.DataContext,
            item
        ));
        tile.BringIntoView();
        var peer = UIElementAutomationPeer.CreatePeerForElement(tile)!;
        ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
        await Dispatcher.InvokeAsync(
            () => { },
            System.Windows.Threading.DispatcherPriority.ApplicationIdle
        );
        if (!item.IsSelected ||
            Model.CharacterReferences
                .Concat(Model.ClothingReferences)
                .Concat(Model.StyleReferences)
                .Count(reference => reference.IsSelected) != 1)
            throw new InvalidOperationException("Clicking the reference button did not select it: " + item.Name);
        await Model.WaitForConditionsAsync().WaitAsync(TimeSpan.FromSeconds(45));
        if (Model.Error.Length > 0)
            throw new InvalidOperationException(Model.Error);
    }

    /// <summary>
    /// Checks the behavior of the upload control in UI verification.
    /// </summary>
    /// <returns>A task that tracks the simulated upload click.</returns>
    internal async Task VerifyUploadClickAsync()
    {
        var tile = Descendants<ReferenceTile>(Workspace)
            .First(button => button.IsVisible && button.DataContext is ReferenceItem { IsUpload: true });
        var peer = UIElementAutomationPeer.CreatePeerForElement(tile)!;
        ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
        await Dispatcher.InvokeAsync(
            () => { },
            System.Windows.Threading.DispatcherPriority.ApplicationIdle
        );
        if (!Model.Error.Contains("Reference uploads require a live session."))
            throw new InvalidOperationException("Clicking Upload did not reach its handler.");
        Model.ClearError();
    }

    /// <summary>
    /// Verifies page entry and records the observed transition.
    /// </summary>
    /// <param name="active">Whether to show the session page.</param>
    /// <param name="output">The optional output location for verification artifacts.</param>
    /// <returns>A task that supplies the observed transition metrics.</returns>
    internal async Task<object> VerifyPageEntryAsync(
        bool active,
        string? output
    )
    {
        var page = active ? (FrameworkElement)Workspace : Landing;
        await Dispatcher.InvokeAsync(
            () => { },
            System.Windows.Threading.DispatcherPriority.ApplicationIdle
        );
        await Task.Delay(80);
        double opacity = page.Opacity, shift = ((TranslateTransform)page.RenderTransform).Y;
        if (SystemParameters.ClientAreaAnimation && !(opacity > 0 && opacity < 1 && shift > 0 && shift < 14))
            throw new InvalidOperationException("The visible page did not fade and slide during entry.");
        if (!string.IsNullOrEmpty(output))
            SaveUiScreenshot(System.IO.Path.Combine(
                output,
                active ? "transition-generation.png" : "transition-landing.png"
            ));
        await Task.Delay(500);
        if (!page.IsVisible ||
            Math.Abs(page.Opacity - 1) > .001 ||
            Math.Abs(((TranslateTransform)page.RenderTransform).Y) > .001 ||
            PageScroller.VerticalOffset != 0)
            throw new InvalidOperationException("Page entry did not settle at the correct position.");
        if (!active && (!Footer.IsVisible || Footer.Opacity != 1 || ((TranslateTransform)Footer.RenderTransform).Y != 0))
            throw new InvalidOperationException("The landing footer did not finish its entry animation.");
        return new
        {
            page = active ? "generation" : "landing",
            durationMilliseconds = 450,
            offsetDip = 14,
            animationEnabled = SystemParameters.ClientAreaAnimation,
            sampledOpacity = opacity,
            sampledOffset = shift,
            settled = true
        };
    }

    /// <summary>
    /// Enumerates matching descendants of a visual for UI verification.
    /// </summary>
    /// <typeparam name="T">The type of visual to include.</typeparam>
    /// <param name="parent">The root of the visual subtree.</param>
    /// <returns>The matching descendants in traversal order.</returns>
    private static IEnumerable<T> Descendants<T>(
        DependencyObject parent
    ) where T : DependencyObject
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); ++i)
        {
            var child = VisualTreeHelper.GetChild(
                parent,
                i
            );
            if (child is T match)
                yield return match;
            foreach (var descendant in Descendants<T>(child))
                yield return descendant;
        }
    }
}
