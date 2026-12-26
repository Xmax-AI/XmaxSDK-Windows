//
//  MainViewModel.Recording.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using XLab.Shared.Recording;
using Xmax.SDK;

namespace XLab.Shared.ViewModels;

internal sealed partial class MainViewModel
{
    private RemoteMediaRecorder? recorder, completedRecording;
    private IXmaxRealtimeManaging? recordingSession;
    private Task? recordingRegistration, recordingStop;
    private bool savingRecording;
    private string? recordingPath;

    /// <summary>
    /// Gets whether a recorder is attached to the session.
    /// </summary>
    public bool IsRecording => recorder is not null;

    /// <summary>
    /// Gets whether a recording is being finalized.
    /// </summary>
    public bool IsFinishingRecording => recordingStop is not null;

    /// <summary>
    /// Gets whether a completed recording is being saved.
    /// </summary>
    public bool IsSavingRecording => savingRecording;

    /// <summary>
    /// Gets whether a temporary recording awaits a save or discard decision.
    /// </summary>
    public bool HasRecordingToSave => recordingPath is not null;

    /// <summary>
    /// Gets whether the session and recorder state allow the recording action.
    /// </summary>
    public bool CanRecord => Active && RemoteReady && !IsPreview && !Busy && session is not null &&
        !IsRecording && !IsFinishingRecording && !HasRecordingToSave && !IsSavingRecording;

    /// <summary>
    /// Gets the recording button label for the current operation.
    /// </summary>
    public string RecordLabel =>
        IsFinishingRecording ? "Finishing…"
        : HasRecordingToSave || IsSavingRecording ? "Saving…"
        : IsRecording ? "Stop Recording"
        : "Record";

    /// <summary>
    /// Refreshes recording controls after a session or recorder state change.
    /// </summary>
    private void RecordingChanged()
    {
        foreach (string property in new[]
        {
            nameof(IsRecording),
            nameof(IsFinishingRecording),
            nameof(IsSavingRecording),
            nameof(HasRecordingToSave),
            nameof(CanRecord),
            nameof(RecordLabel)
        })
            Changed(property);
    }

    /// <summary>
    /// Registers a recorder for generated media when recording is available.
    /// </summary>
    /// <returns>A task that tracks recorder registration.</returns>
    public async Task StartRecordingAsync()
    {
        if (!CanRecord)
            return;
        var target = session!;
        RemoteMediaRecorder? started = null;
        started = new(() => dispatcher.InvokeAsync(() =>
        {
            if (recorder == started)
                _ = FinishInterruptedRecordingAsync();
        }));
        recorder = started;
        recordingSession = target;
        RecordingChanged();
        try
        {
            recordingRegistration = target.SetRemoteMediaFrameListenerAsync(started.Append);
            await recordingRegistration;
        }
        catch (Exception error)
        {
            started.Fail(error.Message);
            await StopRecordingAsync();
        }
    }

    /// <summary>
    /// Finalizes an interrupted recording and reports errors to the host.
    /// </summary>
    /// <returns>A task that tracks recorder shutdown.</returns>
    private async Task FinishInterruptedRecordingAsync()
    {
        try
        {
            await StopRecordingAsync();
        }
        catch (Exception error)
        {
            ReportError(error);
        }
    }

    /// <summary>
    /// Stops recording and shares any pending finalization with concurrent callers.
    /// </summary>
    /// <returns>A task that completes after finalization.</returns>
    public Task StopRecordingAsync()
    {
        if (recordingStop is not null)
            return recordingStop;
        if (recorder is null)
            return Task.CompletedTask;
        var stopped = recorder;
        var target = recordingSession;
        var registration = recordingRegistration;
        recorder = null;
        recordingSession = null;
        recordingRegistration = null;
        stopped.StopAccepting();
        var finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        recordingStop = finished.Task;
        RecordingChanged();
        _ = FinishRecordingAsync(
            stopped,
            target,
            registration,
            finished
        );
        return finished.Task;
    }

    /// <summary>
    /// Detaches the recorder and finishes writing its temporary file.
    /// </summary>
    /// <param name="stopped">The recorder being stopped.</param>
    /// <param name="target">The manager that supplied the media.</param>
    /// <param name="registration">The pending listener registration, if any.</param>
    /// <param name="finished">The completion shared by callers waiting for shutdown.</param>
    /// <returns>A task that tracks listener removal and file finalization.</returns>
    private async Task FinishRecordingAsync(
        RemoteMediaRecorder stopped,
        IXmaxRealtimeManaging? target,
        Task? registration,
        TaskCompletionSource finished
    )
    {
        try
        {
            try
            {
                if (registration is not null)
                    await registration;
            }
            catch
            {
                // A failed registration may still require listener cleanup.
            }
            try
            {
                if (target is not null)
                    await target.SetRemoteMediaFrameListenerAsync(null);
            }
            catch (Exception error)
            {
                stopped.Fail(error.Message);
            }
            var result = await stopped.FinishAsync();
            if (result.Path is not null)
            {
                completedRecording = stopped;
                recordingPath = result.Path;
            }
            else
                await stopped.DisposeAsync();
            if (result.Error is not null)
                ReportError(new IOException(result.Error));
            finished.TrySetResult();
        }
        catch (Exception error)
        {
            finished.TrySetException(error);
        }
        finally
        {
            recordingStop = null;
            RecordingChanged();
        }
    }

    /// <summary>
    /// Saves the completed recording to the user-selected path.
    /// </summary>
    /// <param name="destination">The destination MP4 path.</param>
    /// <returns>A task that tracks the save operation.</returns>
    public async Task SaveRecordingAsync(
        string destination
    )
    {
        if (recordingPath is null || savingRecording)
            return;
        savingRecording = true;
        RecordingChanged();
        try
        {
            await RemoteMediaRecorder.SaveAsync(
                recordingPath,
                destination
            );
            await DiscardCompletedRecordingAsync();
        }
        finally
        {
            savingRecording = false;
            RecordingChanged();
        }
    }

    /// <summary>
    /// Discards the pending recording.
    /// </summary>
    /// <returns>A task that tracks removal of the recording.</returns>
    public Task DiscardRecordingAsync() => savingRecording ? Task.CompletedTask : DiscardCompletedRecordingAsync();

    /// <summary>
    /// Removes the completed temporary file and refreshes the recording controls.
    /// </summary>
    /// <returns>A task that tracks temporary file cleanup.</returns>
    private async Task DiscardCompletedRecordingAsync()
    {
        var completed = completedRecording;
        // Clear only after the file has been saved or the user explicitly discards it.
        if (completed is not null)
            await completed.DisposeAsync();
        completedRecording = null;
        recordingPath = null;
        RecordingChanged();
    }
}
