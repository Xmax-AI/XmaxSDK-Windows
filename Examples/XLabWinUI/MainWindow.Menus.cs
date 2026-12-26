//
//  MainWindow.Menus.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.ComponentModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Windows.Foundation;
using Windows.Storage.Pickers;
using Windows.System;
using XLab.Shared.ViewModels;
using XLabWinUI.Controls;
using XLabWinUI.Platform;
using Xmax.SDK;

namespace XLabWinUI;

public sealed partial class MainWindow
{
    private readonly List<Popup> popups = [];
    private TextBox? apiKeyInput;
    private Action<string>? setKeyInput;

    /// <summary>
    /// Gets the API key popup after it has been created.
    /// </summary>
    internal Popup? KeyPopup { get; private set; }

    /// <summary>
    /// Shows a popup anchored to a control.
    /// </summary>
    /// <param name="target">The anchor element.</param>
    /// <param name="content">The content to display.</param>
    /// <param name="width">The popup width in device-independent pixels.</param>
    /// <param name="padding">The padding around the content.</param>
    /// <returns>The open popup.</returns>
    private Popup OpenPopup(
        FrameworkElement target,
        FrameworkElement content,
        double width,
        double padding = 10
    )
    {
        ClosePopups();
        var surface = new Border
        {
            Width = width,
            Background = Theme.Brush("#FFFFFF"),
            BorderBrush = Theme.Brush("#E5E7EB"),
            BorderThickness = new(1),
            CornerRadius = new(12),
            Padding = new(padding),
            Child = content
        };
        surface.Measure(new Size(
            width,
            double.PositiveInfinity
        ));
        var popup = new Popup { Child = surface, IsLightDismissEnabled = true, XamlRoot = root.XamlRoot };
        var point = target.TransformToVisual(root).TransformPoint(new Point(
            target.ActualWidth - width,
            target.ActualHeight + 8
        ));
        popup.HorizontalOffset = Math.Clamp(
            point.X,
            8,
            Math.Max(8, root.ActualWidth - width - 8)
        );
        popup.VerticalOffset = point.Y;
        popups.Add(popup);
        popup.IsOpen = true;
        return popup;
    }

    /// <summary>
    /// Closes and unregisters the active popups.
    /// </summary>
    private void ClosePopups()
    {
        foreach (var popup in popups)
            popup.IsOpen = false;
        popups.Clear();
    }

    /// <summary>
    /// Opens the input menu with camera choices and a video file option.
    /// </summary>
    private void OpenCameras()
    {
        var list = new StackPanel { Spacing = 2 };
        foreach (var camera in Model.Cameras)
        {
            bool selected = Model.VideoFile is null && Model.SelectedCamera?.Id == camera.Id;
            var row = new Grid();
            row.ColumnDefinitions.Add(new());
            row.ColumnDefinitions.Add(new()
            {
                Width = new(22)
            });
            var text = Theme.Text(
                camera.Name,
                12,
                selected ? "#2F46E2" : "#111318"
            );
            text.FontFamily = new("Microsoft YaHei UI");
            text.TextTrimming = TextTrimming.CharacterEllipsis;
            row.Children.Add(text);
            if (selected)
            {
                var check = Theme.Text(
                    "✓",
                    12,
                    "#2F46E2"
                );
                check.FontFamily = new("Segoe UI Symbol");
                check.HorizontalAlignment = HorizontalAlignment.Right;
                Grid.SetColumn(
                    check,
                    1
                );
                row.Children.Add(check);
            }
            var button = new Button
            {
                Template = Theme.ButtonTemplate,
                Content = row,
                Height = 34,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Padding = new(8, 0, 8, 0),
                CornerRadius = new(8),
                BorderThickness = new(0),
                Background = Theme.Brush(selected ? "#EEF1FF" : "#00FFFFFF")
            };
            AutomationProperties.SetName(
                button,
                camera.Name
            );
            button.Click += (_, _) =>
            {
                Model.VideoFile = null;
                Model.SelectedCamera = camera;
                ClosePopups();
            };
            list.Children.Add(button);
        }
        if (Model.Cameras.Count == 0)
            list.Children.Add(Theme.Text(
                "No cameras found",
                12,
                "#6B7380"
            ));
        var choose = new Button
        {
            Template = Theme.ButtonTemplate,
            Content = Theme.Text(
                "Choose Video File…",
                12,
                "#2F46E2"
            ),
            Height = 34,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Left,
            Padding = new(8, 0, 8, 0),
            CornerRadius = new(8),
            BorderThickness = new(0),
            Background = Theme.Brush(Model.VideoFile is null ? "#00FFFFFF" : "#EEF1FF")
        };
        AutomationProperties.SetName(
            choose,
            "Choose Video File"
        );
        choose.Click += async (_, _) =>
        {
            ClosePopups();
            try
            {
                var picker = new FileOpenPicker { SuggestedStartLocation = PickerLocationId.VideosLibrary };
                foreach (string extension in new[] { ".mp4", ".mov", ".m4v", ".avi", ".wmv", ".mkv", ".webm" })
                    picker.FileTypeFilter.Add(extension);
                WinRT.Interop.InitializeWithWindow.Initialize(
                    picker,
                    WinRT.Interop.WindowNative.GetWindowHandle(this)
                );
                var file = await picker.PickSingleFileAsync();
                if (file is not null)
                    Model.VideoFile = file.Path;
            }
            catch (Exception error)
            {
                Model.ReportError(error);
            }
        };
        list.Children.Add(choose);
        OpenPopup(
            cameraButton,
            list,
            276,
            8
        );
    }

    /// <summary>
    /// Opens the realtime model selector.
    /// </summary>
    private void OpenModels() => OpenChoices(
        modelButton,
        MainViewModel.Models,
        Model.SelectedModel,
        model => model.DisplayName,
        model => model.Id,
        model => Model.SelectedModel = model
    );

    /// <summary>
    /// Opens the provider selector when a provider is selected.
    /// </summary>
    private void OpenProviders()
    {
        if (Model.SelectedProvider is { } current)
            OpenChoices(
                providerButton,
                Model.Providers,
                current,
                MainViewModel.ProviderName,
                MainViewModel.ProviderName,
                provider => Model.SelectedProvider = provider
            );
    }

    /// <summary>
    /// Displays a choice menu with the current option marked.
    /// </summary>
    /// <typeparam name="T">The type of option displayed by the menu.</typeparam>
    /// <param name="anchor">The button that anchors the popup.</param>
    /// <param name="choices">The available options in display order.</param>
    /// <param name="current">The selected option.</param>
    /// <param name="label">The visible label for an option.</param>
    /// <param name="name">The accessible name for an option.</param>
    /// <param name="select">The callback that applies the selection.</param>
    private void OpenChoices<T>(
        Pill anchor,
        IReadOnlyList<T> choices,
        T current,
        Func<T, string> label,
        Func<T, string> name,
        Action<T> select
    ) where T : struct
    {
        var list = new StackPanel { Spacing = 2 };
        foreach (var choice in choices)
        {
            bool selected = current.Equals(choice);
            var row = new Grid();
            row.Children.Add(Theme.Text(
                label(choice),
                13,
                selected ? "#2F46E2" : "#111318"
            ));
            if (selected)
            {
                var check = Theme.Text(
                    "✓",
                    13,
                    "#2F46E2"
                );
                check.FontFamily = new("Segoe UI Symbol");
                check.HorizontalAlignment = HorizontalAlignment.Right;
                row.Children.Add(check);
            }
            var option = new Button
            {
                Template = Theme.ButtonTemplate,
                Content = row,
                Height = 36,
                Background = Theme.Brush(selected ? "#EEF1FF" : "#00FFFFFF"),
                BorderThickness = new(0),
                CornerRadius = new(8),
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Padding = new(10, 0, 10, 0)
            };
            AutomationProperties.SetName(
                option,
                name(choice)
            );
            option.Click += (_, _) =>
            {
                select(choice);
                ClosePopups();
            };
            list.Children.Add(option);
        }
        OpenPopup(
            anchor,
            list,
            256,
            7
        );
    }

    /// <summary>
    /// Opens the API key editor and handles user edits.
    /// </summary>
    private void OpenKey()
    {
        var stack = new StackPanel { Spacing = 12 };
        apiKeyInput = new TextBox
        {
            Text = Model.ApiKey,
            PlaceholderText = "API Key",
            IsSpellCheckEnabled = false,
            IsTextPredictionEnabled = false,
            FontFamily = Theme.Font,
            FontSize = 14,
            Padding = new(12, 9, 12, 9),
            Background = Theme.Brush("#F7F8FA"),
            Foreground = Theme.Brush("#111318"),
            BorderBrush = Theme.Brush("#E5E7EB"),
            BorderThickness = new(1),
            CornerRadius = new(10)
        };
        apiKeyInput.Resources["TextControlBorderThemeThicknessFocused"] = new Thickness(1);
        apiKeyInput.Resources["TextControlBorderBrushFocused"] = Theme.Brush("#2F46E2");
        apiKeyInput.Resources["TextControlBackgroundFocused"] = Theme.Brush("#F7F8FA");
        apiKeyInput.Resources["TextControlPlaceholderForeground"] = Theme.Brush("#9CA3AF");
        var input = apiKeyInput;
        string? ignoredText = Model.ApiKey;
        setKeyInput = value =>
        {
            ignoredText = value;
            input.Text = value;
        };
        AutomationProperties.SetName(
            apiKeyInput,
            "API Key input"
        );
        apiKeyInput.TextChanged += (_, _) =>
        {
            string value = input.Text;
            bool programmatic = ignoredText == value;
            ignoredText = null;
            Model.ApiKey = value;
            if (!programmatic && !settingApiKey && !Model.IsPreview)
                try
                {
                    apiKeyStore?.Save(Model.ApiKey);
                }
                catch (Win32Exception error)
                {
                    Model.ReportError(error);
                }
        };
        apiKeyInput.KeyDown += (_, args) =>
        {
            if (args.Key is VirtualKey.Enter or VirtualKey.Escape)
            {
                ClosePopups();
                args.Handled = true;
            }
        };
        stack.Children.Add(apiKeyInput);
        var help = Theme.Text(
            "",
            12,
            "#6B7380"
        );
        help.Margin = new(2, 0, 2, 0);
        help.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = "Get an API key from the " });
        help.Inlines.Add(LinkInline(
            "Xmax Open Platform",
            "https://platform.xmaxsi.com/api-keys",
            "#2F46E2"
        ));
        help.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = "." });
        stack.Children.Add(help);
        KeyPopup = OpenPopup(
            keyButton,
            stack,
            316,
            16
        );
        DispatcherQueue.TryEnqueue(() => apiKeyInput.Focus(FocusState.Programmatic));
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
            Model.ApiKey = key;
            setKeyInput?.Invoke(key);
        }
        finally
        {
            settingApiKey = false;
        }
    }

    /// <summary>
    /// Loads the API key from an override or the configured store.
    /// </summary>
    /// <param name="overrideKey">The key to use in preference to the stored value.</param>
    private void LoadApiKey(
        string? overrideKey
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
    /// Opens the remote playback volume control.
    /// </summary>
    private void OpenVolume()
    {
        var stack = new StackPanel { Spacing = 10 };
        var label = Theme.Text(
            $"Remote volume                         {Model.Volume:P0}",
            12
        );
        stack.Children.Add(label);
        var slider = new Slider { Minimum = 0, Maximum = 1, StepFrequency = .01, Value = Model.Volume };
        slider.ValueChanged += (_, args) =>
        {
            Model.Volume = args.NewValue;
            label.Text = $"Remote volume                         {Model.Volume:P0}";
        };
        stack.Children.Add(slider);
        OpenPopup(
            volumeButton,
            stack,
            240,
            14
        );
    }

    /// <summary>
    /// Opens the image picker and uploads the selected reference.
    /// </summary>
    /// <returns>A task that tracks selection and upload.</returns>
    private async Task ChooseUploadAsync()
    {
        if (Model.IsPreview)
        {
            Model.ReportError(new InvalidOperationException("Reference uploads require a live session."));
            return;
        }
        try
        {
            var picker = new FileOpenPicker { SuggestedStartLocation = PickerLocationId.PicturesLibrary };
            foreach (string extension in new[] { ".jpg", ".jpeg", ".png", ".webp", ".bmp" })
                picker.FileTypeFilter.Add(extension);
            WinRT.Interop.InitializeWithWindow.Initialize(
                picker,
                WinRT.Interop.WindowNative.GetWindowHandle(this)
            );
            var file = await picker.PickSingleFileAsync();
            if (file is not null)
                await Model.UploadReferenceAsync(file.Path);
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Selects a tile or retries its pending upload.
    /// </summary>
    /// <param name="item">The selected reference item.</param>
    /// <returns>A task that tracks the requested action.</returns>
    private async Task SelectReferenceAsync(
        ReferenceItem item
    )
    {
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
    /// Opens the WeChat contact panel.
    /// </summary>
    private async void OpenWechat()
    {
        try
        {
            var stack = new StackPanel { Spacing = 8 };
            stack.Children.Add(new Image
            {
                Source = await ThumbnailCache.LoadAsync("https://assets.22duck.fun/image/wechatAccount.jpg"),
                Width = 180,
                Height = 180
            });
            stack.Children.Add(Theme.Text(
                "Follow us on WeChat",
                12
            ));
            OpenPopup(
                brand,
                stack,
                210,
                14
            );
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }
}
