//
//  MainWindow.Recording.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace XLabWinUI;

public sealed partial class MainWindow
{
    private Task? recordingSaveTask;

    /// <summary>
    /// Starts or stops recording and offers to save a completed file.
    /// </summary>
    /// <returns>A task that tracks the recording action and any save prompt.</returns>
    private async Task ToggleRecordingAsync()
    {
        try
        {
            if (Model.IsRecording)
                await Model.StopRecordingAsync();
            else
                await Model.StartRecordingAsync();
            await PresentRecordingSaveAsync();
        }
        catch (Exception error)
        {
            Model.ReportError(error);
        }
    }

    /// <summary>
    /// Opens a single save prompt for the completed recording.
    /// </summary>
    /// <returns>The pending save task or a completed task if no file is ready.</returns>
    private Task PresentRecordingSaveAsync()
    {
        if (recordingSaveTask is not null)
            return recordingSaveTask;
        if (!Model.HasRecordingToSave || Model.IsFinishingRecording)
            return Task.CompletedTask;
        var finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        recordingSaveTask = finished.Task;
        _ = SaveRecordingWithPickerAsync(finished);
        return finished.Task;
    }

    /// <summary>
    /// Prompts for a destination and handles save or discard.
    /// </summary>
    /// <param name="finished">The completion shared by requests for the save prompt.</param>
    /// <returns>A task that tracks the picker and file operation.</returns>
    private async Task SaveRecordingWithPickerAsync(
        TaskCompletionSource finished
    )
    {
        try
        {
            ClosePopups();
            while (Model.HasRecordingToSave)
            {
                try
                {
                    var picker = new FileSavePicker
                    {
                        SuggestedStartLocation = PickerLocationId.VideosLibrary,
                        SuggestedFileName = "XLab-" + DateTime.Now.ToString("yyyyMMdd-HHmmss")
                    };
                    picker.FileTypeChoices.Add(
                        "MPEG-4 video",
                        new List<string> { ".mp4" }
                    );
                    InitializeWithWindow.Initialize(
                        picker,
                        WindowNative.GetWindowHandle(this)
                    );
                    var file = await picker.PickSaveFileAsync();
                    if (file is null)
                        await Model.DiscardRecordingAsync();
                    else
                        await Model.SaveRecordingAsync(file.Path);
                }
                catch (Exception error)
                {
                    var retry = new ContentDialog
                    {
                        XamlRoot = root.XamlRoot,
                        Title = "Unable to Save Recording",
                        Content = error.Message + "\nYour recording is still available. Try another location or discard it.",
                        PrimaryButtonText = "Try Again",
                        CloseButtonText = "Discard Recording",
                        DefaultButton = ContentDialogButton.Primary
                    };
                    if (await retry.ShowAsync() != ContentDialogResult.Primary)
                        await Model.DiscardRecordingAsync();
                }
            }
            finished.TrySetResult();
        }
        catch (Exception error)
        {
            Model.ReportError(error);
            finished.TrySetException(error);
        }
        finally
        {
            recordingSaveTask = null;
            RefreshUi();
        }
    }
}
