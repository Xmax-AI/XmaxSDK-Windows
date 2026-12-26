//
//  MainViewModel.Presentation.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Collections.ObjectModel;
using System.Diagnostics;
using XLab.Shared.Platform;
using XLab.Shared.Services;
using Xmax.SDK;

namespace XLab.Shared.ViewModels;

internal sealed partial class MainViewModel
{
    private bool active, statisticsVisible = true, preview;
    private string selectedMode = "charx";
    private double volume;
    private long intent;
    private DateTimeOffset? startedAt;
    private readonly IUiTimer elapsedTimer;
    private (GenerationContext Context, bool FaceRestoration, long Intent, int Revision)? pendingConditions;
    private Task? updateTask;

    /// <summary>
    /// Waits for queued generation changes to finish.
    /// </summary>
    /// <returns>The current update task, or a completed task if the queue is idle.</returns>
    internal Task WaitForConditionsAsync() => updateTask ?? Task.CompletedTask;

    private readonly Dictionary<ReferenceItem, CancellationTokenSource> uploadCancellations = [];

    /// <summary>
    /// Gets whether XLab is displaying the session page.
    /// </summary>
    public bool Active
    {
        get => active;
        private set
        {
            if (active == value)
                return;
            active = value;
            Changed();
            Changed(nameof(StartLabel));
            Changed(nameof(BeautyPanelVisible));
            RecordingChanged();
        }
    }

    /// <summary>
    /// Gets whether the UI is running in offline preview mode.
    /// </summary>
    /// <remarks>
    /// This mode exercises the interface without starting a live SDK session.
    /// </remarks>
    public bool IsPreview
    {
        get => preview;
        private set
        {
            preview = value;
            Changed();
            Changed(nameof(StartLabel));
            Changed(nameof(StopLabel));
            Changed(nameof(Elapsed));
            Changed(nameof(LocalPlaceholder));
        }
    }

    /// <summary>
    /// Gets whether the user can edit the input settings.
    /// </summary>
    public bool CanEdit => !Busy;

    /// <summary>
    /// Gets the local video placeholder for offline preview.
    /// </summary>
    public string LocalPlaceholder => IsPreview ? "UI Preview\nCamera is disabled" : "";

    /// <summary>
    /// Gets the result placeholder for the current generation state.
    /// </summary>
    public string ResultPlaceholder =>
        IsPreview ? "UI Preview\nGeneration is disabled"
        : RemoteReady ? ""
        : State == RealtimeConnectionState.Connected ? "Generating…"
        : "Select a reference to generate…";

    /// <summary>
    /// Gets the local panel title, including the selected source when available.
    /// </summary>
    public string LocalTitle =>
        IsPreview ? "Local"
        : VideoFile is not null ? "Local · " + System.IO.Path.GetFileName(VideoFile)
        : string.IsNullOrEmpty(SelectedCamera?.Name) ? "Local"
        : "Local · " + SelectedCamera.Name;

    /// <summary>
    /// Gets the masked API key label.
    /// </summary>
    public string KeyLabel => ApiKey.Length == 0 ? "" : "****************";

    /// <summary>
    /// Gets the start button caption for the selected input and startup state.
    /// </summary>
    public string StartLabel =>
        Busy ? "Starting…"
        : IsPreview ? "Preview UI"
        : VideoFile is not null ? "Start Video"
        : "Start Camera";

    /// <summary>
    /// Gets the action label for leaving the current session or preview.
    /// </summary>
    public string StopLabel => IsPreview ? "Exit Preview" : "Stop Session";

    /// <summary>
    /// Gets the elapsed session time in minutes and seconds or the preview label.
    /// </summary>
    public string Elapsed =>
        IsPreview ? "Preview"
        : (DateTimeOffset.UtcNow - (startedAt ?? DateTimeOffset.UtcNow)).ToString(@"mm\:ss");

    /// <summary>
    /// Gets or sets whether the video panels display statistics.
    /// </summary>
    public bool StatisticsVisible
    {
        get => statisticsVisible;
        set
        {
            statisticsVisible = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets the active reference category or custom prompt mode.
    /// </summary>
    public string SelectedMode
    {
        get => selectedMode;
        set
        {
            if (selectedMode == value)
                return;
            selectedMode = value;
            ++intent;
            pendingConditions = null;
            ClearError();
            Changed();
        }
    }

    /// <summary>
    /// Gets or sets the remote playback volume as a fraction of full volume.
    /// </summary>
    public double Volume
    {
        get => volume;
        set
        {
            volume = Math.Clamp(value, 0, 1);
            Changed();
            Changed(nameof(VolumeLabel));
            Changed(nameof(VolumeGlyph));
            if (session is not null)
                _ = ApplyVolumeAsync(
                    session,
                    volume
                );
        }
    }

    /// <summary>
    /// Gets the remote volume label with the current percentage.
    /// </summary>
    public string VolumeLabel => $"Remote volume                         {Volume:P0}";

    /// <summary>
    /// Gets the icon name for the current mute state.
    /// </summary>
    public string VolumeGlyph => Volume > 0 ? "volume" : "muted";

    /// <summary>
    /// Gets the reference tiles for character replacement.
    /// </summary>
    public ObservableCollection<ReferenceItem> CharacterReferences { get; } = [];

    /// <summary>
    /// Gets the reference tiles for clothing replacement.
    /// </summary>
    public ObservableCollection<ReferenceItem> ClothingReferences { get; } = [];

    /// <summary>
    /// Gets the reference tiles for style transfer.
    /// </summary>
    public ObservableCollection<ReferenceItem> StyleReferences { get; } = [];

    private ReferenceItem? freeReference;

    /// <summary>
    /// Gets the optional reference for the custom prompt.
    /// </summary>
    public ReferenceItem? FreeReference
    {
        get => freeReference;
        private set
        {
            if (freeReference is not null)
                freeReference.PropertyChanged -= FreeReferenceChanged;
            freeReference = value;
            if (value is not null)
                value.PropertyChanged += FreeReferenceChanged;
            Changed();
            Changed(nameof(HasFreeReference));
            SubmitPromptCommand?.Refresh();
        }
    }

    /// <summary>
    /// Gets whether a reference is attached to the custom prompt.
    /// </summary>
    public bool HasFreeReference => FreeReference is not null;

    /// <summary>
    /// Rechecks prompt availability when the attached reference changes.
    /// </summary>
    /// <param name="sender">The observed reference.</param>
    /// <param name="e">The property change notification.</param>
    private void FreeReferenceChanged(
        object? sender,
        System.ComponentModel.PropertyChangedEventArgs e
    ) => SubmitPromptCommand.Refresh();

    /// <summary>
    /// Gets the startup stages, remote video details, and elapsed total in display order.
    /// </summary>
    public MetricRow[] TimingRows { get; } = LaunchMetrics.Select(metric => new MetricRow(metric.Label)).ToArray();

    /// <summary>
    /// Gets the outgoing video resolution, frame rate, and bitrate rows.
    /// </summary>
    public MetricRow[] UplinkRows { get; } = [new("Uplink resolution"), new("Uplink frame rate"), new("Uplink bitrate")];

    /// <summary>
    /// Gets the outgoing network measurements.
    /// </summary>
    public MetricRow[] UplinkNetworkRows { get; } = [new("Uplink packet loss"), new("Uplink network quality"), new("Uplink RTT")];

    /// <summary>
    /// Gets the incoming video resolution, frame rate, and bitrate rows.
    /// </summary>
    public MetricRow[] DownlinkRows { get; } = [new("Downlink resolution"), new("Downlink frame rate"), new("Downlink bitrate")];

    /// <summary>
    /// Gets the incoming network and delay measurements.
    /// </summary>
    public MetricRow[] DownlinkNetworkRows { get; } =
    [
        new("Playback buffer delay"),
        new("Downlink packet loss"),
        new("Downlink network quality"),
        new("RTT (cloud)"),
        new("E2E (RTC estimate)")
    ];

    /// <summary>
    /// Gets the command that starts the session from the landing page.
    /// </summary>
    public AsyncCommand StartCommand { get; private set; } = null!;

    /// <summary>
    /// Gets the command that submits a custom prompt.
    /// </summary>
    public AsyncCommand SubmitPromptCommand { get; private set; } = null!;

    /// <summary>
    /// Occurs when the host needs to request an API key.
    /// </summary>
    public event Action? ApiKeyRequired;

    /// <summary>
    /// Occurs when the host needs to request a camera selection.
    /// </summary>
    public event Action? CameraRequired;

    /// <summary>
    /// Wires the page commands and elapsed time updates.
    /// </summary>
    private void InitializePresentation()
    {
        foreach (string mode in new[] { "charx", "clothx", "vibex" })
            References(mode).Add(new()
            {
                IsUpload = true,
                Mode = mode,
                Name = "Upload"
            });
        foreach (var item in ReferenceCatalog.Load())
            References(item.Mode).Add(item);
        StartCommand = new(
            () => GuardAsync(StartLandingAsync),
            () => !Busy
        );
        SubmitPromptCommand = new(
            () => GuardAsync(SubmitPromptAsync),
            CanSubmitPrompt
        );
        elapsedTimer.Tick += (_, _) => Changed(nameof(Elapsed));
    }

    /// <summary>
    /// Configures a page for offline inspection without opening media devices.
    /// </summary>
    /// <param name="sessionPage">Whether to show the session page instead of the landing page.</param>
    public void ConfigurePreview(
        bool sessionPage
    )
    {
        IsPreview = true;
        ResetBeautyForPreview();
        Active = sessionPage;
        if (sessionPage)
            MarkSelected(CharacterReferences.First(item => !item.IsUpload));
        Changed(nameof(LocalTitle));
    }

    /// <summary>
    /// Starts the default character selection or requests missing input.
    /// </summary>
    /// <returns>A task that tracks startup and cleanup on failure.</returns>
    public async Task StartLandingAsync()
    {
        if (IsPreview)
        {
            Active = true;
            MarkSelected(CharacterReferences.First(item => !item.IsUpload));
            return;
        }
        if (string.IsNullOrWhiteSpace(ApiKey))
        {
            RequireKey();
            return;
        }
        if (VideoFile is null && SelectedCamera is null)
        {
            RequireCamera();
            return;
        }
        var first = CharacterReferences.First(item => !item.IsUpload);
        SelectedMode = "charx";
        MarkSelected(first);
        string freePrompt = Prompt;
        Prompt = ModePrompt("charx");
        ReferenceImage = first.ReferenceUrl;
        FaceRestoration = false;
        try
        {
            await GenerateAsync();
        }
        catch
        {
            await StopAsync();
            throw;
        }
        finally
        {
            Prompt = freePrompt;
            Changed(nameof(Prompt));
        }
    }

    /// <summary>
    /// Prompts the host to collect an API key.
    /// </summary>
    private void RequireKey()
    {
        Error = "API Key is required — click the key button in the top-right corner to enter it.";
        ApiKeyRequired?.Invoke();
    }

    /// <summary>
    /// Prompts the host to select a camera.
    /// </summary>
    private void RequireCamera()
    {
        Error = Cameras.Count == 0
            ? "No camera is available. Connect a camera and try again."
            : "Select a camera before starting. Choose your physical camera for live video.";
        CameraRequired?.Invoke();
    }

    /// <summary>
    /// Starts updating the session duration.
    /// </summary>
    private void BeginElapsed()
    {
        if (startedAt is null || !elapsedTimer.IsEnabled)
            startedAt = DateTimeOffset.UtcNow;
        elapsedTimer.Start();
        Changed(nameof(Elapsed));
    }

    /// <summary>
    /// Clears the error shown by the host.
    /// </summary>
    public void ClearError() => Error = "";

    /// <summary>
    /// Selects the reference collection for a preset category.
    /// </summary>
    /// <param name="mode">The preset mode identifier.</param>
    /// <returns>The collection bound to the category.</returns>
    private ObservableCollection<ReferenceItem> References(
        string mode
    ) => mode switch
    {
        "charx" => CharacterReferences,
        "clothx" => ClothingReferences,
        _ => StyleReferences
    };

    /// <summary>
    /// Enumerates all preset tiles and the optional custom reference.
    /// </summary>
    private IEnumerable<ReferenceItem> AllReferences =>
        CharacterReferences
            .Concat(ClothingReferences)
            .Concat(StyleReferences)
            .Concat(FreeReference is { } reference ? new[] { reference } : []);

    /// <summary>
    /// Updates the selection across reference collections.
    /// </summary>
    /// <param name="selected">The tile to select.</param>
    private void MarkSelected(
        ReferenceItem selected
    )
    {
        foreach (var item in AllReferences)
            item.IsSelected = item == selected;
    }

    /// <summary>
    /// Looks up the prompt for a preset category.
    /// </summary>
    /// <param name="mode">The preset mode identifier.</param>
    /// <returns>The generation prompt for this mode.</returns>
    private static string ModePrompt(
        string mode
    ) => mode switch
    {
        "charx" => "视频中角色替换成参考图中角色",
        "clothx" => "视频中人物衣服替换成参考图中衣服",
        _ => "视频风格变为参考图指定的风格"
    };

    /// <summary>
    /// Selects a reference and queues its generation conditions when live.
    /// </summary>
    /// <param name="item">The reference tile chosen by the user.</param>
    /// <returns>A task that tracks the selection and any resulting update.</returns>
    public async Task SelectReferenceAsync(
        ReferenceItem item
    )
    {
        if (item.IsUpload || item.IsUploading || !Active)
            return;
        ClearError();
        MarkSelected(item);
        if (IsPreview)
            return;
        if (string.IsNullOrWhiteSpace(ApiKey))
        {
            RequireKey();
            return;
        }
        string text = item.Mode == "free" ? Prompt : ModePrompt(item.Mode);
        await QueueConditionsAsync(
            new(
                text,
                item.ReferenceUrl
            ),
            faceRestoration: item.Mode == "clothx"
        );
    }

    /// <summary>
    /// Submits the custom prompt once its optional reference is ready.
    /// </summary>
    /// <returns>A task that tracks the requested generation change.</returns>
    public async Task SubmitPromptAsync()
    {
        if (!FreeReferenceReady)
            return;
        if (IsPreview)
            return;
        if (string.IsNullOrWhiteSpace(ApiKey))
        {
            RequireKey();
            return;
        }
        if (string.IsNullOrWhiteSpace(Prompt))
            throw new InvalidOperationException("Describe what you want to see first.");
        await QueueConditionsAsync(new(
            Prompt,
            FreeReference?.ReferenceUrl
        ));
    }

    /// <summary>
    /// Gets whether the optional custom reference can accompany a prompt.
    /// </summary>
    private bool FreeReferenceReady =>
        FreeReference is null ||
        !FreeReference.IsUploading && !FreeReference.HasError && FreeReference.ReferenceUrl.Length > 0;

    /// <summary>
    /// Checks whether the user can submit a custom prompt.
    /// </summary>
    /// <returns>True when the UI is available and the reference is ready.</returns>
    private bool CanSubmitPrompt() => !Busy && FreeReferenceReady;

    /// <summary>
    /// Queues the latest conditions for the current session.
    /// </summary>
    /// <param name="context">The prompt and optional reference image.</param>
    /// <param name="faceRestoration">Whether to request facial detail restoration.</param>
    /// <returns>The task processing the queued changes.</returns>
    /// <remarks>
    /// While a request is in flight, a newer selection replaces the pending one.
    /// </remarks>
    private Task QueueConditionsAsync(
        GenerationContext context,
        bool faceRestoration = false
    )
    {
        pendingConditions = (context, faceRestoration, ++intent, revision);
        if (updateTask is null || updateTask.IsCompleted)
            updateTask = ApplyConditionsAsync();
        return updateTask;
    }

    /// <summary>
    /// Applies the latest pending conditions and skips obsolete sessions.
    /// </summary>
    /// <returns>A task that completes when no further change is pending.</returns>
    private async Task ApplyConditionsAsync()
    {
        while (pendingConditions is { } pending)
        {
            pendingConditions = null;
            var current = session;
            if (current is null || pending.Revision != revision)
                continue;
            try
            {
                await GenerateOnStreamAsync(
                    current,
                    pending.Context,
                    pending.FaceRestoration,
                    pending.Revision
                );
            }
            catch (Exception failure) when (pending.Revision == revision && pending.Intent == intent)
            {
                ReportError(failure);
            }
            catch (Exception) when (pending.Revision != revision || pending.Intent != intent)
            {
            }
        }
    }

    /// <summary>
    /// Uploads a reference image and updates its tile.
    /// </summary>
    /// <param name="path">The local image path.</param>
    /// <param name="existing">The tile to retry, or null to create a new tile.</param>
    /// <returns>A task that tracks the upload and any resulting selection.</returns>
    /// <remarks>
    /// Uploads request a safety check. A completed upload can change the selection only while its
    /// session and mode are still current.
    /// </remarks>
    public async Task UploadReferenceAsync(
        string path,
        ReferenceItem? existing = null
    )
    {
        if (existing?.IsUploading == true)
            return;
        string mode = SelectedMode;
        if (IsPreview)
        {
            Error = "Reference uploads require a live session.";
            return;
        }
        if (string.IsNullOrWhiteSpace(ApiKey))
        {
            RequireKey();
            return;
        }
        var item = existing ?? new ReferenceItem
        {
            Id = Guid.NewGuid().ToString("N"),
            Name = System.IO.Path.GetFileNameWithoutExtension(path),
            Mode = mode,
            ThumbnailUrl = path,
            LocalPath = path
        };
        item.IsUploading = true;
        item.HasError = false;
        if (existing is null)
        {
            if (mode == "free")
                FreeReference = item;
            else
                References(mode).Insert(
                    1,
                    item
                );
        }
        var cancellation = new CancellationTokenSource();
        uploadCancellations.Add(
            item,
            cancellation
        );
        int current = revision;
        try
        {
            try
            {
                item.Thumbnail = await thumbnails.LoadAsync(path);
            }
            catch (Exception)
            {
                // Uploads can still accept encoded WebP without a local codec.
            }
            using var client = CreateClient(sessionKey);
            await using var storage = client.CreateStorageManager();
            var uploaded = await storage.UploadImageAsync(
                path,
                safetyCheck: true,
                cancellationToken: cancellation.Token
            );
            item.ReferenceUrl = uploaded.Url;
            item.IsUploading = false;
            if (current == revision && mode == SelectedMode && (mode != "free" || FreeReference == item))
                await SelectReferenceAsync(item);
        }
        catch (OperationCanceledException)
        {
            item.IsUploading = false;
            item.HasError = true;
            item.Error = "Upload canceled — click to retry.";
        }
        catch (Exception failure)
        {
            item.IsUploading = false;
            item.HasError = true;
            item.Error = failure.Message;
            ReportError(failure);
        }
        finally
        {
            uploadCancellations.Remove(item);
            cancellation.Dispose();
        }
    }

    /// <summary>
    /// Cancels an outstanding custom reference upload and removes the tile.
    /// </summary>
    public void RemoveFreeReference()
    {
        if (FreeReference is { } item && uploadCancellations.TryGetValue(
            item,
            out var cancellation
        ))
            cancellation.Cancel();
        FreeReference = null;
        ++intent;
        pendingConditions = null;
    }

    /// <summary>
    /// Applies the requested playback volume and reports failures for the current session.
    /// </summary>
    /// <param name="current">The target realtime manager.</param>
    /// <param name="value">The volume as a fraction of full volume.</param>
    /// <returns>A task that tracks the volume change.</returns>
    private async Task ApplyVolumeAsync(
        IXmaxRealtimeManaging current,
        double value
    )
    {
        try
        {
            await current.SetRemoteVolumeAsync((float)value);
        }
        catch (Exception failure)
        {
            if (current == session)
                ReportError(failure);
        }
    }
}
