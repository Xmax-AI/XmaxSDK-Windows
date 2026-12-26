//
//  MainWindow.xaml.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using XLab.Shared.Services;
using System.ComponentModel;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Navigation;
using System.Windows.Threading;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using XLabWpf.Controls;
using XLabWpf.Services;
using XLab.Shared.ViewModels;
using Xmax.SDK.Wpf;

using Xmax.SDK;

namespace XLabWpf.Views;

/// <summary>
/// The WPF window that hosts the shared XLab session and video views.
/// </summary>
public partial class MainWindow : Window
{
    /// <summary>
    /// Gets the shared model bound to this window.
    /// </summary>
    internal MainViewModel Model { get; }

    /// <summary>
    /// Gets the preview view used to inspect local video presentation.
    /// </summary>
    internal XmaxRealtimeVideoView LocalVideoView => LocalView;

    /// <summary>
    /// Gets the result view used to inspect generated video presentation.
    /// </summary>
    internal XmaxRealtimeVideoView RemoteVideoView => RemoteView;

    /// <summary>
    /// Gets whether the API key editor is open.
    /// </summary>
    internal bool KeyPopupOpen => KeyPopup.IsOpen;

    /// <summary>
    /// Gets a snapshot of camera selection and video presentation for verification.
    /// </summary>
    internal object VideoDiagnostics => new
    {
        camera = Model.SelectedCamera?.Name,
        local = new
        {
            LocalView.IsLoaded,
            LocalView.IsVisible,
            LocalView.ActualWidth,
            LocalView.ActualHeight,
            LocalView.PresentedFrameCount,
            clip = LocalPanel.Clip?.Bounds.ToString()
        },
        remote = new
        {
            RemoteView.IsLoaded,
            RemoteView.IsVisible,
            RemoteView.ActualWidth,
            RemoteView.ActualHeight,
            RemoteView.PresentedFrameCount,
            clip = RemotePanel.Clip?.Bounds.ToString()
        }
    };

    /// <summary>
    /// Saves images of the video controls that have a layout size.
    /// </summary>
    /// <param name="directory">The destination directory for the PNG files.</param>
    internal void SaveVideoScreenshots(
        string directory
    )
    {
        if (LocalView.ActualWidth > 0 && LocalView.ActualHeight > 0)
            SaveElementScreenshot(
                LocalView,
                System.IO.Path.Combine(
                    directory,
                    "local-video.png"
                )
            );
        if (RemoteView.ActualWidth > 0 && RemoteView.ActualHeight > 0)
            SaveElementScreenshot(
                RemoteView,
                System.IO.Path.Combine(
                    directory,
                    "remote-video.png"
                )
            );
    }

    /// <summary>
    /// Closes the open toolbar menus.
    /// </summary>
    internal void DismissPopups()
    {
        foreach (var popup in new[] { CameraPopup, ModelPopup, ProviderPopup, KeyPopup, VolumePopup, WechatPopup })
            popup.IsOpen = false;
    }

    /// <summary>
    /// Gets the measured page and control geometry for layout checks.
    /// </summary>
    internal (double Width, double PageWidth, double HeaderWidth, double StageWidth, double StageHeight) LayoutMetrics =>
        (Root.ActualWidth, Page.ActualWidth, Header.ActualWidth, LandingStage.ActualWidth, LandingStage.ActualHeight);

    /// <summary>
    /// Saves the root visual for UI verification.
    /// </summary>
    /// <param name="path">The destination PNG path.</param>
    internal void SaveUiScreenshot(
        string path
    ) => SaveElementScreenshot(
        Root,
        path
    );

    /// <summary>
    /// Saves the contents of the API key popup for UI verification.
    /// </summary>
    /// <param name="path">The destination PNG path.</param>
    internal void SaveKeyPopupScreenshot(
        string path
    ) => SaveElementScreenshot(
        (FrameworkElement)KeyPopup.Child,
        path
    );

    /// <summary>
    /// Checks toolbar selection and key editing in the test window.
    /// </summary>
    /// <param name="output">The optional directory for menu screenshots.</param>
    /// <returns>A task that tracks the menu checks.</returns>
    internal async Task VerifyMenusAsync(
        string? output
    )
    {
        var original = Model.SelectedCamera;
        RealtimeModel originalModel = Model.SelectedModel;
        string originalKey = Model.ApiKey;
        string? remembered = CameraSelectionStore.Load();
        try
        {
            SetApiKey("ui-smoke-key");
            KeyPopup.IsOpen = true;
            await Task.Delay(180);
            if (ApiKeyInput.Text != Model.ApiKey || KeyButton.Text != new string('*', 16))
                throw new InvalidOperationException("The key editor must show plain text while the header stays masked.");
            ApiKeyInput.AppendText("x");
            if (Model.ApiKey != "ui-smoke-keyx" || KeyButton.Text != new string('*', 16))
                throw new InvalidOperationException("Editing the key did not preserve the header mask.");
            await Dispatcher.InvokeAsync(
                () => { },
                DispatcherPriority.ApplicationIdle
            );
            if (!string.IsNullOrEmpty(output))
            {
                SaveKeyPopupScreenshot(System.IO.Path.Combine(
                    output,
                    "api-key-plain.png"
                ));
                SaveUiScreenshot(System.IO.Path.Combine(
                    output,
                    "api-key-header.png"
                ));
            }
            ApiKeyInput.RaiseEvent(new KeyEventArgs(
                Keyboard.PrimaryDevice,
                PresentationSource.FromVisual(ApiKeyInput)!,
                0,
                Key.Enter
            )
            {
                RoutedEvent = Keyboard.PreviewKeyDownEvent
            });
            if (KeyPopup.IsOpen)
                throw new InvalidOperationException("Enter did not close the API Key editor.");
            CameraPopup.IsOpen = true;
            await Task.Delay(180);
            if (!string.IsNullOrEmpty(output))
                SaveElementScreenshot(
                    (FrameworkElement)CameraPopup.Child,
                    System.IO.Path.Combine(
                        output,
                        "camera-menu.png"
                    )
                );
            if (CameraList.Items.Count > 0)
            {
                CameraList.SelectedIndex = (CameraList.SelectedIndex + 1) % CameraList.Items.Count;
                var selected = CameraList.SelectedItem;
                CameraList.RaiseEvent(new KeyEventArgs(
                    Keyboard.PrimaryDevice,
                    PresentationSource.FromVisual(CameraList)!,
                    0,
                    Key.Enter
                )
                {
                    RoutedEvent = Keyboard.PreviewKeyDownEvent
                });
                if (CameraPopup.IsOpen || !Equals(
                    Model.SelectedCamera,
                    selected
                ))
                    throw new InvalidOperationException("Camera selection did not update and close the menu.");
                CameraPopup.IsOpen = true;
                await Task.Delay(100);
                if (CameraList.ItemContainerGenerator.ContainerFromItem(selected!) is ListBoxItem option)
                {
                    option.RaiseEvent(new MouseButtonEventArgs(
                        Mouse.PrimaryDevice,
                        0,
                        MouseButton.Left
                    )
                    {
                        RoutedEvent = Mouse.PreviewMouseUpEvent
                    });
                    if (CameraPopup.IsOpen)
                        throw new InvalidOperationException("Clicking the current camera did not close the menu.");
                }
            }
            CameraPopup.IsOpen = false;
            if (Model.HasProviderChoice && Model.SelectedProvider is { } originalProvider)
            {
                foreach (var provider in Model.Providers)
                {
                    ProviderClicked(
                        ProviderButton,
                        new RoutedEventArgs()
                    );
                    var item = ProviderOptions.Children.OfType<Button>().Single(button => Equals(
                        button.Tag,
                        provider
                    ));
                    item.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    if (ProviderPopup.IsOpen ||
                        Model.SelectedProvider != provider ||
                        Model.SelectedModel != originalModel ||
                        ProviderButton.Text != Model.ProviderDisplayName || Model.Session is not null)
                        throw new InvalidOperationException("RTC selection must only update the selected provider.");
                }
                Model.SelectedProvider = originalProvider;
            }
            ModelClicked(
                ModelButton,
                new RoutedEventArgs()
            );
            await Task.Delay(180);
            if (!string.IsNullOrEmpty(output))
                SaveElementScreenshot(
                    (FrameworkElement)ModelPopup.Child,
                    System.IO.Path.Combine(
                        output,
                        "model-menu.png"
                    )
                );
            if (ModelOptions.Children.Count != MainViewModel.Models.Count)
                throw new InvalidOperationException("The model menu must contain all supported models.");
            var selectedOption = ModelOptions.Children.OfType<Button>().Single(button => Equals(
                button.Tag,
                originalModel
            ));
            var selectedRow = (Grid)((Border)selectedOption.Content).Child;
            var label = (TextBlock)selectedRow.Children[0];
            var check = (TextBlock)selectedRow.Children[1];
            if (label.TranslatePoint(
                new Point(
                    label.ActualWidth,
                    0
                ),
                selectedRow
            ).X > check.TranslatePoint(
                new Point(),
                selectedRow
            ).X)
                throw new InvalidOperationException("The model name overlaps its selection indicator.");
            ArrangePage();
            var originalLayout = (LandingStage.Width, LandingStage.Height, LocalPanel.Height, RemotePanel.Height);
            foreach (RealtimeModel model in MainViewModel.Models.Reverse())
            {
                if (!ModelPopup.IsOpen)
                    ModelClicked(
                        ModelButton,
                        new RoutedEventArgs()
                    );
                var option = ModelOptions.Children.OfType<Button>().Single(button => Equals(
                    button.Tag,
                    model
                ));
                option.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                var info = XmaxClient.GetModelInfo(model);
                if (ModelPopup.IsOpen || Model.SelectedModel != model || ModelButton.Text != info.DisplayName)
                    throw new InvalidOperationException("Selecting a model must close the menu and update its label.");
                var expectedFormat = info.DefaultCameraFormat;
                if (Model.SelectedFormat != expectedFormat)
                    throw new InvalidOperationException("The camera must use the selected model's widescreen format.");
                ArrangePage();
                if ((LandingStage.Width, LandingStage.Height, LocalPanel.Height, RemotePanel.Height) != originalLayout)
                    throw new InvalidOperationException("Selecting a model changed the desktop video layout.");
            }
            if (Model.Session is not null)
                throw new InvalidOperationException("Opening the device menu started a camera session.");
            if (CameraList.Items.Count > 1)
            {
                Model.ApiKey = "ui-camera-selection-test";
                Model.SelectedCamera = null;
                await Model.StartLandingAsync();
                if (!CameraPopup.IsOpen || Model.Session is not null || Model.Active)
                    throw new InvalidOperationException("Starting without an explicit camera choice did not open the device picker.");
            }
        }
        finally
        {
            DismissPopups();
            Model.SelectedModel = originalModel;
            Model.SelectedCamera = original;
            SetApiKey(originalKey);
            Model.ClearError();
            CameraSelectionStore.Save(remembered);
        }
    }

    /// <summary>
    /// Samples the brightness range of a visible video view.
    /// </summary>
    /// <param name="view">The laid-out video view to sample.</param>
    /// <returns>The minimum and maximum sampled brightness.</returns>
    internal static (int Minimum, int Maximum) VideoLumaRange(
        XmaxRealtimeVideoView view
    )
    {
        if (!view.IsVisible || view.ActualWidth <= 0 || view.ActualHeight <= 0)
            throw new InvalidOperationException("The video view is not visible.");
        int width = (int)view.ActualWidth, height = (int)view.ActualHeight;
        var image = new RenderTargetBitmap(
            width,
            height,
            96,
            96,
            PixelFormats.Pbgra32
        );
        image.Render(view);
        byte[] pixels = new byte[width * height * 4];
        image.CopyPixels(
            pixels,
            width * 4,
            0
        );
        int minimum = 255, maximum = 0;
        for (int y = 0; y < height; y += 8)
            for (int x = 0; x < width; x += 8)
            {
                int offset = (y * width + x) * 4;
                int luma = (pixels[offset + 2] * 77 + pixels[offset + 1] * 150 + pixels[offset] * 29) >> 8;
                minimum = Math.Min(minimum, luma);
                maximum = Math.Max(maximum, luma);
            }
        return (minimum, maximum);
    }

    /// <summary>
    /// Renders a WPF element to a PNG file.
    /// </summary>
    /// <param name="element">The element to capture.</param>
    /// <param name="path">The destination path.</param>
    private static void SaveElementScreenshot(
        FrameworkElement element,
        string path
    )
    {
        System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(path)!);
        element.UpdateLayout();
        var bitmap = new RenderTargetBitmap(
            (int)element.ActualWidth,
            (int)element.ActualHeight,
            96,
            96,
            PixelFormats.Pbgra32
        );
        bitmap.Render(element);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var file = System.IO.File.Create(path);
        encoder.Save(file);
    }

    private bool closed;
    private bool closing;
    private bool layoutPending;
    private bool settingApiKey;
    private readonly ApiKeyStore? apiKeyStore;
    private readonly DispatcherTimer toastTimer = new() { Interval = TimeSpan.FromSeconds(6) };

    /// <summary>
    /// Creates the window with the default API key store.
    /// </summary>
    public MainWindow() : this(new ApiKeyStore())
    {
    }

    /// <summary>
    /// Creates the WPF host and connects the shared model to its views.
    /// </summary>
    /// <param name="apiKeyStore">The optional store for the user's API key.</param>
    internal MainWindow(
        ApiKeyStore? apiKeyStore
    )
    {
        this.apiKeyStore = apiKeyStore;
        InitializeComponent();
        Model = new(
            new WpfUiDispatcher(Dispatcher),
            new WpfThumbnailLoader()
        );
        DataContext = Model;
        LocalView.PlaybackFailed += Model.ReportError;
        RemoteView.PlaybackFailed += Model.ReportError;
        Model.ApiKeyRequired += () => { KeyPopup.IsOpen = true; };
        Model.CameraRequired += () => { CameraPopup.IsOpen = true; };
        Model.PropertyChanged += ModelChanged;
        foreach (var popup in new[] { CameraPopup, ModelPopup, ProviderPopup, KeyPopup, VolumePopup })
        {
            popup.Placement = PlacementMode.Custom;
            popup.CustomPopupPlacementCallback = (size, target, _) =>
            [
                new(
                    new Point(
                        target.Width - size.Width,
                        target.Height + 8
                    ),
                    PopupPrimaryAxis.Horizontal
                )
            ];
        }
        toastTimer.Tick += (_, _) =>
        {
            toastTimer.Stop();
            Model.ClearError();
        };
        Loaded += (_, _) => ArrangePage();
    }

    /// <summary>
    /// Loads the API key from an override or the configured store.
    /// </summary>
    /// <param name="overrideKey">The key to use in preference to the stored value.</param>
    internal void LoadApiKey(
        string? overrideKey = null
    )
    {
        try
        {
            SetApiKey(!string.IsNullOrWhiteSpace(overrideKey) ? overrideKey : apiKeyStore?.Load() ?? "");
        }
        catch (Win32Exception error)
        {
            Model.ReportError(error);
        }
    }
    /// <summary>
    /// Sets the API key programmatically without saving it as a user edit.
    /// </summary>
    /// <param name="key">The key to display in the editor.</param>
    internal void SetApiKey(
        string key
    )
    {
        settingApiKey = true;
        try
        {
            ApiKeyInput.Text = key;
        }
        finally
        {
            settingApiKey = false;
        }
    }

    /// <summary>
    /// Updates the model and persists user edits to the API key.
    /// </summary>
    /// <param name="sender">The key editor.</param>
    /// <param name="e">The text change notification.</param>
    private void ApiKeyChanged(
        object sender,
        TextChangedEventArgs e
    )
    {
        if (Model is null)
            return;
        Model.ApiKey = ApiKeyInput.Text;
        if (!settingApiKey && !Model.IsPreview)
        {
            try
            {
                apiKeyStore?.Save(Model.ApiKey);
            }
            catch (Win32Exception error)
            {
                Model.ReportError(error);
            }
        }
    }

    /// <summary>
    /// Checks the selected phase of the key persistence test.
    /// </summary>
    /// <param name="phase">The persistence scenario to verify.</param>
    internal void VerifyApiKeyMemory(
        string phase
    )
    {
        const string first = "xmax-memory-test-记忆", updated = "xmax-memory-test-updated";
        void Check(
            bool passed
        )
        {
            if (!passed)
                throw new InvalidOperationException("API Key memory verification failed: " + phase);
        }
        switch (phase)
        {
            case "write":
                Check(Model.ApiKey.Length == 0);
                ApiKeyInput.Text = first; // Exercise the same event as typing/pasting.
                Check(apiKeyStore!.Load() == first && Model.ApiKey == first);
                LoadApiKey("temporary-environment-override");
                Check(apiKeyStore.Load() == first && Model.ApiKey == "temporary-environment-override");
                break;
            case "read":
                Check(Model.ApiKey == first && ApiKeyInput.Text == first && Model.KeyLabel == new string('*', 16));
                ApiKeyInput.Text = updated;
                Check(apiKeyStore!.Load() == updated);
                break;
            case "clear":
                Check(Model.ApiKey == updated && ApiKeyInput.Text == updated);
                ApiKeyInput.Text = "";
                Check(apiKeyStore!.Load().Length == 0);
                break;
            case "empty":
                Check(Model.ApiKey.Length == 0 && ApiKeyInput.Text.Length == 0);
                break;
            default:
                throw new ArgumentOutOfRangeException(nameof(phase));
        }
    }

    /// <summary>
    /// Closes the key editor on Enter or Escape.
    /// </summary>
    /// <param name="sender">The key editor.</param>
    /// <param name="e">The key press.</param>
    private void ApiKeyKeyDown(
        object sender,
        KeyEventArgs e
    )
    {
        if (e.Key is Key.Enter or Key.Escape)
        {
            KeyPopup.IsOpen = false;
            e.Handled = true;
        }
    }

    /// <summary>
    /// Schedules layout after a change in page size.
    /// </summary>
    /// <param name="sender">The resized page.</param>
    /// <param name="e">The size change.</param>
    private void PageSizeChanged(
        object sender,
        SizeChangedEventArgs e
    ) => RequestLayout();

    /// <summary>
    /// Schedules layout when scrolling changes the viewport dimensions.
    /// </summary>
    /// <param name="sender">The scroll viewer.</param>
    /// <param name="e">The scroll and viewport changes.</param>
    private void PageScrolled(
        object sender,
        ScrollChangedEventArgs e
    )
    {
        if (e.ViewportWidthChange != 0 || e.ViewportHeightChange != 0)
            RequestLayout();
    }

    /// <summary>
    /// Coalesces pending requests to arrange the page on the UI thread.
    /// </summary>
    private void RequestLayout()
    {
        if (Model is null || layoutPending)
            return;
        layoutPending = true;
        // ViewportWidth is updated after SizeChanged; arrange once scrolling/layout has settled.
        Dispatcher.InvokeAsync(
            () =>
            {
                layoutPending = false;
                ArrangePage();
            },
            DispatcherPriority.Loaded
        );
    }

    /// <summary>
    /// Responds to changes in the shared session model.
    /// </summary>
    /// <param name="sender">The view model that raised the event.</param>
    /// <param name="e">The changed property.</param>
    private void ModelChanged(
        object? sender,
        PropertyChangedEventArgs e
    )
    {
        if (e.PropertyName == nameof(Model.Active))
        {
            DismissPopups();
            Keyboard.ClearFocus();
            PageScroller.ScrollToTop();
        }
        if (e.PropertyName is nameof(Model.Active) or nameof(Model.IsPreview))
            RequestLayout();
        if (e.PropertyName == nameof(Model.Error))
        {
            toastTimer.Stop();
            if (Model.Error.Length > 0)
                toastTimer.Start();
        }
    }

    /// <summary>
    /// Sizes and positions the page for the available viewport.
    /// </summary>
    internal void ArrangePage()
    {
        double width = PageScroller.ViewportWidth > 0 ? PageScroller.ViewportWidth : Root.ActualWidth;
        double height = PageScroller.ViewportHeight > 0 ? PageScroller.ViewportHeight : Root.ActualHeight;
        if (width <= 0 || height <= 0)
            return;
        Page.Width = width;
        Header.Width = Footer.Width = Workspace.Width = Math.Max(0, width - 56);
        Landing.Width = width;
        // Cap the landing preview width so larger viewports keep its visual scale.
        BrandLogo.Height = Math.Clamp(width * .008 + 24, 34, 52);
        BrandLogo.Width = BrandLogo.Height * 552 / 172;
        LandingTitle.FontSize = Math.Clamp(width * .01 + 18, 27, 45);
        LandingStage.Margin = new Thickness(
            0,
            Math.Clamp(width * .011 + 17, 26, 40),
            0,
            0
        );
        LandingStage.Width = Math.Min(
            width - 56,
            Math.Min(940, Math.Max(580, width * .45))
        );
        LandingStage.Height = LandingStage.Width * MainViewModel.DesktopVideoAspect;
        LandingTerms.Width = Math.Max(0, LandingStage.Width - 40);
        LandingTerms.FontSize = Math.Clamp(width * .0028 + 9.5, 12, 15);
        StartButton.FontSize = Math.Clamp(width * .003 + 12, 15, 18);
        double buttonPadding = Math.Clamp(width * .0075 + 18, 25, 40);
        StartButton.Padding = new Thickness(
            buttonPadding,
            0,
            buttonPadding,
            0
        );
        StartButton.Height = Math.Max(20, Math.Ceiling(StartButton.FontSize * 1.3)) + Math.Clamp(width * .0028 + 9, 12, 16) * 2;
        LocalPanel.Height = RemotePanel.Height = Math.Max(
            0,
            (width - 80) / 2 * MainViewModel.DesktopVideoAspect
        );
        FreePromptBox.Width = Math.Min(880, Workspace.Width);
        Workspace.Measure(new Size(
            Workspace.Width,
            double.PositiveInfinity
        ));
        double workspaceHeight = LocalPanel.Height + 34 + 42 + 28 + 190;
        const double headerTop = 24;
        double workspaceTop = headerTop + Header.Height + 8;
        double pageHeight = Math.Max(
            height,
            Model.Active ? workspaceTop + workspaceHeight + 32 : 760
        );
        Page.Height = pageHeight;
        Canvas.SetTop(
            Header,
            headerTop
        );
        Canvas.SetTop(
            Workspace,
            workspaceTop
        );
        Landing.Measure(new Size(
            width,
            double.PositiveInfinity
        ));
        Canvas.SetTop(
            Landing,
            Math.Max(
                headerTop + 108,
                (pageHeight - Landing.DesiredSize.Height) / 2 - 5
            )
        );
        Canvas.SetTop(
            Footer,
            pageHeight - 72
        );
        Canvas.SetTop(
            PreviewFooter,
            pageHeight - 20
        );
        PreviewFooter.Width = width;
    }

    /// <summary>
    /// Toggles the camera selection popup.
    /// </summary>
    /// <param name="sender">The camera button.</param>
    /// <param name="e">The routed click event.</param>
    private void CameraClicked(
        object sender,
        RoutedEventArgs e
    ) => CameraPopup.IsOpen = !CameraPopup.IsOpen;

    /// <summary>
    /// Populates and toggles the model menu.
    /// </summary>
    /// <param name="sender">The model button.</param>
    /// <param name="e">The routed click event.</param>
    private void ModelClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        FillChoices(
            ModelOptions,
            MainViewModel.Models,
            Model.SelectedModel,
            model => model.DisplayName,
            ModelSelected
        );
        ModelPopup.IsOpen = !ModelPopup.IsOpen;
    }

    /// <summary>
    /// Populates the provider menu for the selected model.
    /// </summary>
    /// <param name="sender">The provider button.</param>
    /// <param name="e">The routed click event.</param>
    private void ProviderClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        if (Model.SelectedProvider is not { } current)
            return;
        FillChoices(
            ProviderOptions,
            Model.Providers,
            current,
            MainViewModel.ProviderName,
            (button, _) =>
            {
                if (button is Button { Tag: RtcProvider provider })
                    Model.SelectedProvider = provider;
                ProviderPopup.IsOpen = false;
            }
        );
        ProviderPopup.IsOpen = !ProviderPopup.IsOpen;
    }

    /// <summary>
    /// Builds the menu rows and marks the current selection.
    /// </summary>
    /// <typeparam name="T">The type of option displayed by the menu.</typeparam>
    /// <param name="list">The destination panel.</param>
    /// <param name="choices">The available options in display order.</param>
    /// <param name="current">The selected option.</param>
    /// <param name="label">The visible label for an option.</param>
    /// <param name="select">The handler for a row click.</param>
    private void FillChoices<T>(
        StackPanel list,
        IReadOnlyList<T> choices,
        T current,
        Func<T, string> label,
        RoutedEventHandler select
    ) where T : struct
    {
        list.Children.Clear();
        foreach (var choice in choices)
        {
            bool selected = current.Equals(choice);
            var row = new Grid();
            row.ColumnDefinitions.Add(new());
            row.ColumnDefinitions.Add(new()
            {
                Width = new(22)
            });
            var color = (Brush)new BrushConverter().ConvertFromString(selected ? "#2F46E2" : "#111318")!;
            row.Children.Add(new TextBlock
            {
                Text = label(choice),
                VerticalAlignment = VerticalAlignment.Center,
                Foreground = color
            });
            if (selected)
            {
                var check = new TextBlock
                {
                    Text = "✓",
                    FontFamily = new("Segoe UI Symbol"),
                    HorizontalAlignment = HorizontalAlignment.Right,
                    VerticalAlignment = VerticalAlignment.Center,
                    Foreground = color
                };
                Grid.SetColumn(
                    check,
                    1
                );
                row.Children.Add(check);
            }
            var option = new Button
            {
                Style = (Style)FindResource("LinkButton"),
                Height = 36,
                Tag = choice,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Content = new Border
                {
                    Background = (Brush)new BrushConverter().ConvertFromString(selected ? "#EEF1FF" : "#00FFFFFF")!,
                    CornerRadius = new(8),
                    Width = 240,
                    Height = 36,
                    Padding = new(10, 0, 10, 0),
                    Child = row
                }
            };
            option.Click += select;
            list.Children.Add(option);
        }
    }

    /// <summary>
    /// Toggles the API key editor.
    /// </summary>
    /// <param name="sender">The key button.</param>
    /// <param name="e">The routed click event.</param>
    private void KeyClicked(
        object sender,
        RoutedEventArgs e
    ) => KeyPopup.IsOpen = !KeyPopup.IsOpen;

    /// <summary>
    /// Toggles the remote volume popup.
    /// </summary>
    /// <param name="sender">The volume button.</param>
    /// <param name="e">The routed click event.</param>
    private void VolumeClicked(
        object sender,
        RoutedEventArgs e
    ) => VolumePopup.IsOpen = !VolumePopup.IsOpen;

    /// <summary>
    /// Focuses the key editor when the popup opens.
    /// </summary>
    /// <param name="sender">The key popup.</param>
    /// <param name="e">The popup event.</param>
    private void KeyOpened(
        object sender,
        EventArgs e
    ) => ApiKeyInput.Focus();

    /// <summary>
    /// Focuses the camera list and brings the selected device into view.
    /// </summary>
    /// <param name="sender">The camera popup.</param>
    /// <param name="e">The popup event.</param>
    private void CameraOpened(
        object sender,
        EventArgs e
    )
    {
        CameraList.SelectedItem = Model.SelectedCamera;
        CameraList.Focus();
        if (CameraList.SelectedItem is { } selected)
            CameraList.ScrollIntoView(selected);
    }

    /// <summary>
    /// Closes the camera menu when the selector becomes unavailable.
    /// </summary>
    /// <param name="sender">The camera selector.</param>
    /// <param name="e">The enabled state change.</param>
    private void CameraEnabledChanged(
        object sender,
        DependencyPropertyChangedEventArgs e
    )
    {
        if (e.NewValue is false && CameraPopup is not null)
            CameraPopup.IsOpen = false;
    }

    /// <summary>
    /// Selects the camera under the pointer.
    /// </summary>
    /// <param name="sender">The camera list.</param>
    /// <param name="e">The mouse button event.</param>
    private void CameraOptionClicked(
        object sender,
        MouseButtonEventArgs e
    )
    {
        if (e.OriginalSource is DependencyObject source && ItemsControl.ContainerFromElement(
            CameraList,
            source
        ) is ListBoxItem { DataContext: Xmax.SDK.CameraDevice selected })
        {
            Model.SelectedCamera = selected;
            CameraPopup.IsOpen = false;
            e.Handled = true;
        }
    }

    /// <summary>
    /// Confirms or dismisses the camera menu from the keyboard.
    /// </summary>
    /// <param name="sender">The camera list.</param>
    /// <param name="e">The key press.</param>
    private void CameraOptionKeyDown(
        object sender,
        KeyEventArgs e
    )
    {
        if (e.Key is Key.Enter or Key.Escape)
        {
            if (e.Key == Key.Enter && CameraList.SelectedItem is Xmax.SDK.CameraDevice selected)
                Model.SelectedCamera = selected;
            CameraPopup.IsOpen = false;
            e.Handled = true;
        }
    }

    /// <summary>
    /// Applies the selected model and closes the menu.
    /// </summary>
    /// <param name="sender">The selected model button.</param>
    /// <param name="e">The routed click event.</param>
    private void ModelSelected(
        object sender,
        RoutedEventArgs e
    )
    {
        if (sender is Button { Tag: RealtimeModel model })
            Model.SelectedModel = model;
        ModelPopup.IsOpen = false;
    }

    /// <summary>
    /// Toggles beauty effects for the session.
    /// </summary>
    /// <param name="sender">The beauty button.</param>
    /// <param name="e">The routed click event.</param>
    private void BeautyClicked(
        object sender,
        RoutedEventArgs e
    ) => Model.BeautyEnabled = !Model.BeautyEnabled;

    /// <summary>
    /// Toggles the video statistics overlays.
    /// </summary>
    /// <param name="sender">The statistics button.</param>
    /// <param name="e">The routed click event.</param>
    private void StatisticsClicked(
        object sender,
        RoutedEventArgs e
    ) => Model.StatisticsVisible = !Model.StatisticsVisible;

    /// <summary>
    /// Ends the session and displays any shutdown error.
    /// </summary>
    /// <param name="sender">The stop button.</param>
    /// <param name="e">The routed click event.</param>
    private async void StopClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        try
        {
            await Model.StopAsync();
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Selects a reference, opens the picker, or retries a failed upload.
    /// </summary>
    /// <param name="sender">The reference tile.</param>
    /// <param name="e">The routed click event.</param>
    private async void ReferenceClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        if (sender is not ReferenceTile { DataContext: ReferenceItem item })
            return;
        if (item.IsUpload)
        {
            ChooseUpload();
            return;
        }
        try
        {
            if (item.LocalPath is not null && item.ReferenceUrl.Length == 0)
                await Model.UploadReferenceAsync(
                    item.LocalPath,
                    item
                );
            else
                await Model.SelectReferenceAsync(item);
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Opens the image picker for a new reference.
    /// </summary>
    /// <param name="sender">The upload button.</param>
    /// <param name="e">The routed click event.</param>
    private void UploadClicked(
        object sender,
        RoutedEventArgs e
    ) => ChooseUpload();

    /// <summary>
    /// Removes the image attached to the custom prompt.
    /// </summary>
    /// <param name="sender">The remove button.</param>
    /// <param name="e">The routed click event.</param>
    private void RemoveFreeReferenceClicked(
        object sender,
        RoutedEventArgs e
    ) => Model.RemoveFreeReference();

    /// <summary>
    /// Selects the custom reference or retries its upload.
    /// </summary>
    /// <param name="sender">The custom reference control.</param>
    /// <param name="e">The routed click event.</param>
    private async void FreeReferenceClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        if (Model.FreeReference is not { } item)
            return;
        try
        {
            if (item.LocalPath is not null && item.ReferenceUrl.Length == 0)
                await Model.UploadReferenceAsync(
                    item.LocalPath,
                    item
                );
            else
                await Model.SelectReferenceAsync(item);
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Prompts for a reference image and submits the selected file.
    /// </summary>
    private async void ChooseUpload()
    {
        if (Model.IsPreview)
        {
            Model.ReportError(new InvalidOperationException("Reference uploads require a live session."));
            return;
        }
        var picker = new OpenFileDialog
        {
            Title = "Choose a reference image",
            Filter = "Images|*.jpg;*.jpeg;*.png;*.webp;*.bmp"
        };
        if (picker.ShowDialog(this) != true)
            return;
        try
        {
            await Model.UploadReferenceAsync(picker.FileName);
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Clears the current error message.
    /// </summary>
    /// <param name="sender">The dismiss button.</param>
    /// <param name="e">The routed click event.</param>
    private void DismissError(
        object sender,
        RoutedEventArgs e
    ) => Model.ClearError();

    /// <summary>
    /// Opens the destination assigned to a link button.
    /// </summary>
    /// <param name="sender">The link button.</param>
    /// <param name="e">The routed click event.</param>
    private void ExternalClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        if (sender is Button { Tag: string url })
            OpenLink(url);
    }

    /// <summary>
    /// Handles navigation from an inline hyperlink.
    /// </summary>
    /// <param name="sender">The hyperlink.</param>
    /// <param name="e">The requested destination.</param>
    private void Navigate(
        object sender,
        RequestNavigateEventArgs e
    )
    {
        OpenLink(e.Uri.AbsoluteUri);
        e.Handled = true;
    }

    /// <summary>
    /// Opens a link using the system handler.
    /// </summary>
    /// <param name="url">The destination URL.</param>
    private void OpenLink(
        string url
    )
    {
        try
        {
            Process.Start(new ProcessStartInfo(url) { UseShellExecute = true });
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Shows the WeChat contact image.
    /// </summary>
    /// <param name="sender">The contact button.</param>
    /// <param name="e">The routed click event.</param>
    private async void WechatClicked(
        object sender,
        RoutedEventArgs e
    )
    {
        WechatPopup.IsOpen = true;
        try
        {
            WechatImage.Source = await ThumbnailCache.LoadAsync("https://assets.22duck.fun/image/wechatAccount.jpg");
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Defers closing the window until the view model has released the session.
    /// </summary>
    /// <param name="e">The cancelable close request.</param>
    protected override async void OnClosing(
        CancelEventArgs e
    )
    {
        if (closed)
        {
            base.OnClosing(e);
            return;
        }
        e.Cancel = true;
        base.OnClosing(e);
        if (closing)
            return;
        closing = true;
        DismissPopups();
        IsEnabled = false;
        toastTimer.Stop();
        try
        {
            await Model.DisposeAsync();
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
        finally
        {
            closed = true;
            // Disposal can complete synchronously; close after the current Closing event returns.
            if (!Dispatcher.HasShutdownStarted)
                _ = Dispatcher.InvokeAsync(() =>
                {
                    if (IsVisible)
                        Close();
                });
        }
    }
}
