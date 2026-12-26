//
//  MainViewModel.Beauty.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using XLab.Shared.Services;
using Xmax.SDK;

namespace XLab.Shared.ViewModels;

internal sealed partial class MainViewModel
{
    private BeautyPreferencesStore beautyStore = null!;
    private BeautyPreferences beauty = BeautyPreferences.Default;
    private readonly SemaphoreSlim beautyOperations = new(1, 1);
    private CancellationTokenSource? beautyDebounce;
    private Task beautyUpdate = Task.CompletedTask;
    private int beautyIntent;
    private bool beautyClosing;

    /// <summary>
    /// Gets or sets whether to apply beauty effects to generated video.
    /// </summary>
    /// <remarks>
    /// Each effect strength ranges from zero to one. The panel ignores slider edits while beauty is
    /// disabled.
    /// </remarks>
    public bool BeautyEnabled
    {
        get => beauty.Enabled;
        set => UpdateBeauty(beauty with { Enabled = value });
    }

    /// <summary>
    /// Gets whether the active session should display beauty controls.
    /// </summary>
    public bool BeautyPanelVisible => Active && BeautyEnabled;

    /// <summary>
    /// Gets whether the panel accepts changes during the session lifecycle.
    /// </summary>
    public bool BeautyCanEdit => !beautyClosing;

    /// <summary>
    /// Gets or sets the skin smoothing strength.
    /// </summary>
    public double BeautySmoothness
    {
        get => beauty.Options.Smoothness;
        set => SetStrength(
            value,
            options => options with { Smoothness = (float)value }
        );
    }

    /// <summary>
    /// Gets or sets the skin lightening strength.
    /// </summary>
    public double BeautyLightening
    {
        get => beauty.Options.Lightening;
        set => SetStrength(
            value,
            options => options with { Lightening = (float)value }
        );
    }

    /// <summary>
    /// Gets or sets the sharpening strength.
    /// </summary>
    public double BeautySharpness
    {
        get => beauty.Options.Sharpness;
        set => SetStrength(
            value,
            options => options with { Sharpness = (float)value }
        );
    }

    /// <summary>
    /// Gets or sets the redness adjustment.
    /// </summary>
    public double BeautyRedness
    {
        get => beauty.Options.Redness;
        set => SetStrength(
            value,
            options => options with { Redness = (float)value }
        );
    }

    /// <summary>
    /// Waits for the most recently scheduled beauty update.
    /// </summary>
    /// <returns>The current update task, or a completed task if no update is pending.</returns>
    internal Task WaitForBeautyAsync() => beautyUpdate;

    /// <summary>
    /// Loads the initial beauty settings.
    /// </summary>
    /// <param name="path">The optional preferences file path.</param>
    private void InitializeBeauty(
        string? path
    )
    {
        beautyStore = new(path);
        beauty = beautyStore.Load();
    }

    /// <summary>
    /// Resets beauty settings for the offline UI preview.
    /// </summary>
    private void ResetBeautyForPreview()
    {
        ++beautyIntent;
        beautyDebounce?.Cancel();
        beautyDebounce?.Dispose();
        beautyDebounce = null;
        beauty = BeautyPreferences.Default;
        NotifyBeauty();
    }

    /// <summary>
    /// Applies a valid slider value to the current beauty options.
    /// </summary>
    /// <param name="value">The requested strength.</param>
    /// <param name="change">The transformation for the selected effect.</param>
    private void SetStrength(
        double value,
        Func<RealtimeVideoBeautyOptions, RealtimeVideoBeautyOptions> change
    )
    {
        if (!BeautyEnabled || !double.IsFinite(value) || value < 0 || value > 1)
            return;
        UpdateBeauty(beauty with
        {
            Options = change(beauty.Options)
        });
    }

    /// <summary>
    /// Stores a settings change and schedules an update for the active session.
    /// </summary>
    /// <param name="value">The requested beauty settings.</param>
    private void UpdateBeauty(
        BeautyPreferences value
    )
    {
        if (beautyClosing || beauty == value)
            return;
        value.Options.Validate();
        beauty = value;
        int intent = ++beautyIntent;
        beautyDebounce?.Cancel();
        beautyDebounce?.Dispose();
        beautyDebounce = new();
        beautyUpdate = DebounceBeautyAsync(
            session,
            revision,
            intent,
            beautyDebounce.Token
        );
        NotifyBeauty();
    }

    /// <summary>
    /// Waits for edits to settle before saving and applying the latest beauty settings.
    /// </summary>
    /// <param name="current">The target realtime manager.</param>
    /// <param name="epoch">The session revision.</param>
    /// <param name="intent">The settings revision.</param>
    /// <param name="token">A token canceled by a newer edit or session shutdown.</param>
    /// <returns>A task that tracks the deferred update.</returns>
    private async Task DebounceBeautyAsync(
        IXmaxRealtimeManaging? current,
        int epoch,
        int intent,
        CancellationToken token
    )
    {
        try
        {
            await Task.Delay(
                120,
                token
            );
            if (!IsPreview)
                beautyStore.Save(beauty);
            if (current is not null && !IsPreview)
                await ApplyBeautyAsync(
                    current,
                    epoch,
                    intent,
                    token
                );
        }
        catch (OperationCanceledException)
        {
        }
    }

    /// <summary>
    /// Registers the beauty error listener and applies the initial settings to a new session.
    /// </summary>
    /// <param name="current">The new realtime manager.</param>
    /// <param name="epoch">The session revision.</param>
    /// <returns>A task that tracks the initial settings update.</returns>
    private async Task BindBeautyAsync(
        IXmaxRealtimeManaging current,
        int epoch
    )
    {
        await current.SetRemoteVideoBeautyErrorListenerAsync(_ => dispatcher.InvokeAsync(() =>
        {
            if (current == session && epoch == revision && !beautyClosing)
                BeautyFailed();
        }));
        await ApplyBeautyAsync(
            current,
            epoch,
            beautyIntent,
            default
        );
    }

    /// <summary>
    /// Serializes SDK beauty changes and ignores obsolete requests.
    /// </summary>
    /// <param name="current">The target realtime manager.</param>
    /// <param name="epoch">The session revision.</param>
    /// <param name="intent">The settings revision.</param>
    /// <param name="token">A token for canceling the pending update.</param>
    /// <returns>A task that tracks the SDK update.</returns>
    private async Task ApplyBeautyAsync(
        IXmaxRealtimeManaging current,
        int epoch,
        int intent,
        CancellationToken token
    )
    {
        await beautyOperations.WaitAsync(token);
        try
        {
            if (current != session || epoch != revision || intent != beautyIntent || beautyClosing)
                return;
            try
            {
                await current.SetRemoteVideoBeautyAsync(beauty.Enabled ? beauty.Options : null);
            }
            catch (Exception error)
            {
                if (current != session || epoch != revision || intent != beautyIntent || beautyClosing ||
                    error is OperationCanceledException or ObjectDisposedException or
                        XmaxException { Code: XmaxErrorCode.InvalidState or XmaxErrorCode.Cancelled })
                    return;
                try
                {
                    await current.SetRemoteVideoBeautyAsync(null);
                }
                catch
                {
                }
                if (current == session && epoch == revision && intent == beautyIntent && !beautyClosing)
                    BeautyFailed();
            }
        }
        finally
        {
            beautyOperations.Release();
        }
    }

    /// <summary>
    /// Disables beauty after an error and keeps generation running.
    /// </summary>
    private void BeautyFailed()
    {
        if (!BeautyEnabled || beautyClosing)
            return;
        UpdateBeauty(beauty with
        {
            Enabled = false
        });
        Error = "Beauty is unavailable and has been turned off. Generation will continue.";
    }

    /// <summary>
    /// Suspends edits and cancels deferred updates before closing the session.
    /// </summary>
    private void BeginBeautyStop()
    {
        beautyClosing = true;
        ++beautyIntent;
        beautyDebounce?.Cancel();
        beautyDebounce?.Dispose();
        beautyDebounce = null;
        if (!IsPreview)
            beautyStore.Save(beauty);
        Changed(nameof(BeautyCanEdit));
    }

    /// <summary>
    /// Allows beauty controls to accept edits again.
    /// </summary>
    private void EndBeautyStop()
    {
        beautyClosing = false;
        Changed(nameof(BeautyCanEdit));
    }

    /// <summary>
    /// Refreshes bindings for the panel and its effect strengths.
    /// </summary>
    private void NotifyBeauty()
    {
        foreach (string name in new[]
        {
            nameof(BeautyEnabled),
            nameof(BeautyPanelVisible),
            nameof(BeautySmoothness),
            nameof(BeautyLightening),
            nameof(BeautySharpness),
            nameof(BeautyRedness)
        })
            Changed(name);
    }
}
