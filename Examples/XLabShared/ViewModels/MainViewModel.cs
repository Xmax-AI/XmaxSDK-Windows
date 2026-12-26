//
//  MainViewModel.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using XLab.Shared.Platform;
using Xmax.SDK;
using XLab.Shared.Services;

namespace XLab.Shared.ViewModels;

/// <summary>
/// Coordinates input selection, local preview, generation, and recording for both desktop hosts.
/// </summary>
/// <remarks>
/// The host supplies UI dispatch and thumbnail loading. Dispose the model when the window closes to
/// release the active session.
/// </remarks>
internal sealed partial class MainViewModel : INotifyPropertyChanged, IAsyncDisposable
{
    private readonly IUiDispatcher dispatcher;
    private readonly IThumbnailLoader thumbnails;
    private IXmaxRealtimeManaging? session;
    private RealtimeMediaStream? localStream;

    /// <summary>
    /// Gets the current realtime manager, if a session has been prepared.
    /// </summary>
    /// <remarks>
    /// The view model owns the manager. A change of input or session shutdown can retire it.
    /// </remarks>
    internal IXmaxRealtimeManaging? Session => session;

    private CancellationTokenSource? operationCancellation;
    private int revision;
    private int foregroundOperations;
    private bool busy;
    private string status = "准备就绪 · 摄像头预览不需要 API Key", error = "", metrics = "等待视频统计";
    private CameraDevice? camera;
    private string sessionKey = "", sessionSource = "";
    private string? videoFile;
    private bool sessionAudio;
    private RealtimeModel sessionModel;
    private RtcProvider? sessionProvider;
    private RtcProvider? selectedProvider;

    /// <summary>
    /// Gets the RTC providers supported by the selected model.
    /// </summary>
    public IReadOnlyList<RtcProvider> Providers => SelectedModel.SupportedRtcProviders;

    /// <summary>
    /// Gets or sets the preferred RTC provider for the selected model.
    /// </summary>
    public RtcProvider? SelectedProvider
    {
        get => selectedProvider;
        set
        {
            if (!CanEdit ||
                Active ||
                value is not { } provider ||
                selectedProvider == value ||
                !Providers.Contains(provider))
                return;
            selectedProvider = provider;
            Changed();
            Changed(nameof(ProviderDisplayName));
        }
    }

    /// <summary>
    /// Formats a provider name for the selection menu.
    /// </summary>
    /// <param name="provider">The provider to display.</param>
    /// <returns>The provider's display name.</returns>
    public static string ProviderName(
        RtcProvider provider
    ) => provider switch
    {
        RtcProvider.VeRtc => "VeRTC",
        RtcProvider.Trtc => "TRTC",
        RtcProvider.Agora => "Agora",
        _ => throw new ArgumentOutOfRangeException(nameof(provider))
    };

    /// <summary>
    /// Gets the current provider label or the generic RTC caption.
    /// </summary>
    public string ProviderDisplayName => SelectedProvider is { } value ? ProviderName(value) : "RTC";

    /// <summary>
    /// Gets whether the selected model offers more than one provider.
    /// </summary>
    public bool HasProviderChoice => Providers.Count > 1;

    private const XmaxEnvironment ServiceEnvironment = XmaxEnvironment.China;
    private RealtimeVideoFormat sessionFormat;
    private RealtimeVideoTrack? local, remote;

    /// <summary>
    /// Gets the camera devices available to the input selector.
    /// </summary>
    public ObservableCollection<CameraDevice> Cameras { get; } = [];

    /// <summary>
    /// Gets the realtime models offered by the model selector.
    /// </summary>
    public static IReadOnlyList<RealtimeModel> Models { get; } = Array.AsReadOnly(Enum.GetValues<RealtimeModel>());

    /// <summary>
    /// The height-to-width ratio of each desktop video panel.
    /// </summary>
    internal const double DesktopVideoAspect = 9d / 16;

    private RealtimeModel selectedModel = new RealtimeConfiguration().Model;
    private string modelDisplayName = "X2.1";

    /// <summary>
    /// Gets or sets the model that determines camera format and available RTC providers.
    /// </summary>
    public RealtimeModel SelectedModel
    {
        get => selectedModel;
        set
        {
            if (!CanEdit || Active || selectedModel == value || !Models.Contains(value))
                return;
            var displayName = value.DisplayName;
            selectedModel = value;
            modelDisplayName = displayName;
            Changed(nameof(Providers));
            Changed(nameof(HasProviderChoice));
            Changed(nameof(SelectedFormat));
            Changed();
            Changed(nameof(ModelDisplayName));
        }
    }

    /// <summary>
    /// Gets the model label shown in the toolbar.
    /// </summary>
    public string ModelDisplayName => modelDisplayName;

    private string apiKey = "";

    /// <summary>
    /// Gets or sets the API key used for live operations.
    /// </summary>
    public string ApiKey
    {
        get => apiKey;
        set
        {
            apiKey = value;
            Changed();
            Changed(nameof(KeyLabel));
        }
    }

    /// <summary>
    /// Gets or sets the generation prompt.
    /// </summary>
    public string Prompt { get; set; } = "";

    /// <summary>
    /// Gets or sets the image reference sent with the prompt.
    /// </summary>
    public string ReferenceImage { get; set; } = "";

    /// <summary>
    /// Gets or sets whether to include microphone audio with camera input.
    /// </summary>
    public bool Microphone { get; set; }

    /// <summary>
    /// Gets or sets whether to include the selected video file's audio track.
    /// </summary>
    public bool IncludeFileAudio { get; set; } = true;

    /// <summary>
    /// Gets or sets the local video path, or null to use a camera.
    /// </summary>
    public string? VideoFile
    {
        get => videoFile;
        set
        {
            if (!CanEdit || Active || videoFile == value)
                return;
            videoFile = value;
            Changed();
            Changed(nameof(StartLabel));
            Changed(nameof(LocalTitle));
            RefreshCommands();
        }
    }

    /// <summary>
    /// Gets or sets whether to request facial detail restoration.
    /// </summary>
    public bool FaceRestoration { get; set; }

    /// <summary>
    /// Gets or sets the camera to use for local capture.
    /// </summary>
    public CameraDevice? SelectedCamera
    {
        get => camera;
        set
        {
            camera = value;
            if (value is not null && !IsPreview)
                CameraSelectionStore.Save(value.Id);
            Changed();
            Changed(nameof(LocalTitle));
        }
    }

    /// <summary>
    /// Gets the default camera format of the selected model.
    /// </summary>
    public RealtimeVideoFormat SelectedFormat => SelectedModel.DefaultCameraFormat;

    /// <summary>
    /// Gets whether an operation is blocking changes to input settings.
    /// </summary>
    public bool Busy
    {
        get => busy;
        private set
        {
            busy = value;
            Changed();
            Changed(nameof(CanEdit));
            Changed(nameof(StartLabel));
            RefreshCommands();
        }
    }

    /// <summary>
    /// Gets the session status message.
    /// </summary>
    public string Status
    {
        get => status;
        private set
        {
            status = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets the current error message or an empty string when cleared.
    /// </summary>
    public string Error
    {
        get => error;
        private set
        {
            error = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets the latest video or startup summary.
    /// </summary>
    public string Metrics
    {
        get => metrics;
        private set
        {
            metrics = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets the track bound to the local preview.
    /// </summary>
    public RealtimeVideoTrack? LocalVideo
    {
        get => local;
        private set
        {
            local = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets the track bound to the generated video panel.
    /// </summary>
    public RealtimeVideoTrack? RemoteVideo
    {
        get => remote;
        private set
        {
            if (remote == value)
                return;
            remote = value;
            Changed();
        }
    }

    /// <summary>
    /// Gets the command that refreshes the list of cameras.
    /// </summary>
    public AsyncCommand RefreshCommand { get; }

    /// <summary>
    /// Gets the command that starts local preview.
    /// </summary>
    public AsyncCommand PreviewCommand { get; }

    /// <summary>
    /// Gets the command that submits the current generation settings.
    /// </summary>
    public AsyncCommand GenerateCommand { get; }

    /// <summary>
    /// Gets the command that ends the session.
    /// </summary>
    public AsyncCommand StopCommand { get; }

    /// <inheritdoc/>
    public event PropertyChangedEventHandler? PropertyChanged;

    /// <summary>
    /// Creates the shared view model with the host's UI services.
    /// </summary>
    /// <param name="dispatcher">The dispatcher for UI callbacks and timers.</param>
    /// <param name="thumbnails">The platform image loader for reference tiles.</param>
    /// <param name="beautyPreferencesPath">The optional location of saved beauty settings.</param>
    public MainViewModel(
        IUiDispatcher dispatcher,
        IThumbnailLoader thumbnails,
        string? beautyPreferencesPath = null
    )
    {
        this.dispatcher = dispatcher;
        var providers = Providers;
        if (providers.Count > 0)
            selectedProvider = providers.Contains(RtcProvider.VeRtc) ? RtcProvider.VeRtc : providers[0];
        this.thumbnails = thumbnails;
        InitializeBeauty(beautyPreferencesPath);
        elapsedTimer = dispatcher.CreateTimer(TimeSpan.FromSeconds(1));
        RefreshCommand = new(
            () => GuardAsync(RefreshCamerasAsync),
            () => !Busy
        );
        PreviewCommand = new(
            () => GuardAsync(PreviewAsync),
            () => !Busy && (VideoFile is not null || Cameras.Count > 0)
        );
        GenerateCommand = new(
            () => GuardAsync(GenerateAsync),
            () => !Busy && (VideoFile is not null || Cameras.Count > 0)
        );
        StopCommand = new(
            () => GuardAsync(StopAsync),
            () => session is not null
        );
        InitializePresentation();
    }

    /// <summary>
    /// Discovers cameras unless the host is previewing the UI offline.
    /// </summary>
    /// <returns>A task that tracks the initial device refresh.</returns>
    public async Task InitializeAsync()
    {
        try
        {
            if (!IsPreview)
                await GuardAsync(RefreshCamerasAsync);
        }
        catch (Exception failure)
        {
            ReportError(failure);
        }
    }

    /// <summary>
    /// Reloads the camera list and preserves the current selection when available.
    /// </summary>
    /// <returns>A task that completes after updating the selector.</returns>
    public async Task RefreshCamerasAsync()
    {
        var devices = await MediaDevices.ListCameraDevicesAsync();
        string? previous = SelectedCamera?.Id ?? CameraSelectionStore.Load();
        Cameras.Clear();
        foreach (var item in devices)
            Cameras.Add(item);
        // Auto-select a sole device only when there is no previous selection to restore.
        SelectedCamera = previous is not null
            ? Cameras.FirstOrDefault(item => item.Id == previous)
            : Cameras.Count == 1 ? Cameras[0]
            : null;
        Status = Cameras.Count == 0 ? "未发现摄像头，请检查设备和 Windows 相机权限。" : $"发现 {Cameras.Count} 个摄像头";
        RefreshCommands();
    }

    /// <summary>
    /// Prepares the local stream and shows the session page.
    /// </summary>
    /// <returns>A task that completes when local preview is ready.</returns>
    public async Task PreviewAsync()
    {
        await EnsureSessionAsync();
        Active = true;
        BeginElapsed();
    }

    /// <summary>
    /// Creates a client for the configured service environment.
    /// </summary>
    /// <param name="key">The API key for this operation.</param>
    /// <returns>A client owned by the caller.</returns>
    private static XmaxClient CreateClient(
        string key
    ) => new(new XmaxConfiguration
    {
        ApiKey = key,
        Environment = ServiceEnvironment
    });

    /// <summary>
    /// Reuses a compatible session or creates a manager and waits for the local stream to be ready.
    /// </summary>
    /// <returns>A task that tracks stream preparation.</returns>
    /// <remarks>
    /// Callbacks capture the session revision so late notifications cannot overwrite state from a newer
    /// session.
    /// </remarks>
    private async Task EnsureSessionAsync()
    {
        var file = VideoFile;
        var source = file ?? SelectedCamera?.Id;
        var audio = file is null ? Microphone : IncludeFileAudio;
        if (source is null)
        {
            RequireCamera();
            throw new InvalidOperationException("Select a camera before starting. Choose your physical camera for live video.");
        }
        if (session is not null && localStream is not null && sessionKey == ApiKey &&
            sessionSource == source &&
            sessionAudio == audio &&
            sessionFormat == SelectedFormat &&
            sessionModel == SelectedModel &&
            sessionProvider == SelectedProvider)
            return;
        await StopAsync();
        int current = ++revision;
        using var client = CreateClient(ApiKey);
        var next = client.CreateRealtimeManager(new RealtimeConfiguration(
            SelectedModel,
            SelectedProvider
        ));
        session = next;
        sessionKey = ApiKey;
        sessionSource = source;
        sessionAudio = audio;
        sessionFormat = SelectedFormat;
        sessionModel = SelectedModel;
        sessionProvider = SelectedProvider;
        LocalVideo = RemoteVideo = null;
        foreach (var row in TimingRows
            .Concat(UplinkRows)
            .Concat(UplinkNetworkRows)
            .Concat(DownlinkRows)
            .Concat(DownlinkNetworkRows))
            row.Value = "—";
        var previewReady = new TaskCompletionSource<RealtimeState>(TaskCreationOptions.RunContinuationsAsynchronously);
        await next.SetStateListenerAsync(state =>
        {
            if (current != revision)
                return;
            if (state.ConnectionState == RealtimeConnectionState.Ready || state.Reason is RealtimeReason.Failure)
                previewReady.TrySetResult(state);
            ReceiveState(state);
        });
        await next.SetUplinkVideoStatisticsListenerAsync(stats =>
        {
            if (current == revision)
                ReceiveUplinkStatistics(stats);
        });
        await next.SetDownlinkVideoStatisticsListenerAsync(stats =>
        {
            if (current == revision)
                ReceiveDownlinkStatistics(stats);
        });
        await next.SetLaunchTimingListenerAsync(timing =>
        {
            if (current == revision)
                ReceiveLaunchTiming(timing);
        });
        await next.SetNetworkQualityListenerAsync(quality =>
        {
            if (current == revision)
                ReceiveNetworkQuality(quality);
        });
        RefreshCommands();
        Status = file is null ? "正在准备摄像头…" : "正在读取视频…";
        var preparation = new CancellationTokenSource();
        operationCancellation = preparation;
        var preparationToken = preparation.Token;
        try
        {
            await BindBeautyAsync(
                next,
                current
            );
            preparationToken.ThrowIfCancellationRequested();
            var inputStream = file is not null
                ? await next.CreateLocalVideoStreamAsync(
                    file,
                    includeAudio: audio
                )
                : await next.CreateLocalCameraStreamAsync(
                    videoFormat: RealtimeCameraRatio.Ratio16x9,
                    camera: RealtimeCamera.Device(source),
                    mirror: true,
                    microphone: audio ? RealtimeMicrophone.SystemDefault : RealtimeMicrophone.Disabled
                );
            if (current != revision)
                throw new OperationCanceledException(preparationToken);
            LocalVideo = inputStream.VideoTrack;
            var ready = await previewReady.Task.WaitAsync(preparationToken);
            if (ready.Reason is RealtimeReason.Failure failure)
                throw failure.Error;
            if (current != revision)
                throw new OperationCanceledException(preparationToken);
            localStream = inputStream;
        }
        catch (Exception failure) when (current != revision)
        {
            throw new OperationCanceledException(
                "Media preparation was stopped.",
                failure,
                preparationToken
            );
        }
        catch
        {
            if (current == revision)
                await StopAsync();
            throw;
        }
        finally
        {
            if (current == revision)
            {
                operationCancellation?.Dispose();
                operationCancellation = null;
            }
        }
    }

    /// <summary>
    /// Ends recording, cancels pending operations, and closes the realtime session.
    /// </summary>
    /// <returns>A task shared by callers waiting for the current shutdown.</returns>
    public async Task StopAsync()
    {
        if (closingSession is { } closing)
        {
            await closing.Task;
            return;
        }
        var completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        closingSession = completion;
        try
        {
            BeginBeautyStop();
            Active = false;
            pendingConditions = null;
            ++intent;
            elapsedTimer.Stop();
            foreach (var upload in uploadCancellations.Values.ToArray())
                upload.Cancel();
            ++revision;
            var previous = session;
            session = null;
            localStream = null;
            var cancellation = operationCancellation;
            operationCancellation = null;
            if (cancellation is not null)
                await cancellation.CancelAsync();
            await StopRecordingAsync();
            LocalVideo = RemoteVideo = null;
            Status = previous is null ? "准备就绪" : "正在关闭会话…";
            RefreshCommands();
            try
            {
                if (previous is not null)
                    await CloseRealtimeAsync(previous);
            }
            finally
            {
                cancellation?.Dispose();
                Status = "会话已关闭";
            }
        }
        catch (Exception failure)
        {
            completion.TrySetException(failure);
        }
        finally
        {
            EndBeautyStop();
            closingSession = null;
            completion.TrySetResult();
        }
        await completion.Task;
    }

    /// <summary>
    /// Applies the busy state and displays failures from a UI command.
    /// </summary>
    /// <param name="operation">The operation to run.</param>
    /// <returns>A task that completes after restoring command availability.</returns>
    private async Task GuardAsync(
        Func<Task> operation
    )
    {
        Busy = ++foregroundOperations > 0;
        Error = "";
        try
        {
            await operation();
        }
        catch (OperationCanceledException)
        {
            Status = "操作已取消";
        }
        catch (Exception failure)
        {
            ReportError(failure);
        }
        finally
        {
            Busy = --foregroundOperations > 0;
        }
    }

    /// <summary>
    /// Displays a failure with SDK error codes when available.
    /// </summary>
    /// <param name="failure">The exception to present.</param>
    public void ReportError(
        Exception failure
    ) => Error = failure is XmaxException sdk
        ? $"{sdk.Message} (SDK {sdk.Result}, API {sdk.ApiCode}, HTTP {sdk.HttpStatus})" : failure.Message;

    /// <summary>
    /// Rechecks the availability of session and recording actions.
    /// </summary>
    private void RefreshCommands()
    {
        RefreshCommand.Refresh();
        PreviewCommand.Refresh();
        GenerateCommand.Refresh();
        StopCommand.Refresh();
        StartCommand?.Refresh();
        SubmitPromptCommand?.Refresh();
        RecordingChanged();
    }

    /// <summary>
    /// Notifies bindings of a property change.
    /// </summary>
    /// <param name="name">The property name, inferred from the caller by default.</param>
    private void Changed(
        [CallerMemberName] string? name = null
    ) => PropertyChanged?.Invoke(
        this,
        new(name)
    );

    /// <summary>
    /// Stops the session and releases its realtime resources.
    /// </summary>
    /// <returns>A value task that tracks session shutdown.</returns>
    public ValueTask DisposeAsync() => new(StopAsync());
}
