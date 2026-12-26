//
//  Program.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using Xmax.SDK;
using Xmax.SDK.Interop;
using Xmax.SDK.Rendering;
using Xmax.SDK.Runtime;

static void Check(bool value, string message) { if (!value) throw new Exception(message); }
static async Task ThrowsAsync<T>(Func<Task> body) where T : Exception
{ try { await body(); } catch (T) { return; } throw new Exception($"Expected {typeof(T).Name}"); }
static unsafe NativeHandle CreateNativeClient()
{
    var options = new xmax_client_options { struct_size = (uint)sizeof(xmax_client_options), abi_version = 2 };
    nint value = 0;
    NativeError.Check(NativeMethods.xmax_client_create_with_options(&options, &value));
    return new(value, HandleKind.Client);
}

int passed = 0;
async Task Test(string name, Func<Task> body)
{ await body(); ++passed; Console.WriteLine($"PASS {name}"); }

try
{
    if (args.Length > 0)
        await Test("C and C# layouts and event values match the public ABI", () =>
        {
            foreach (var line in File.ReadAllLines(args[0]))
            {
                string[] items = line.Split(' ');
                var type = typeof(XmaxClient).Assembly.GetType((items[0] == "enum" ? "Xmax.SDK." : "Xmax.SDK.Interop.") + items[1])!;
                long actual = items[0] == "enum" ? Convert.ToInt64(Enum.Parse(type, items[2])) : items[0] == "sizeof" ? Marshal.SizeOf(type) : Marshal.OffsetOf(type, items[2]).ToInt64();
                Check(actual == long.Parse(items[^1]), $"ABI mismatch: {line}, managed {actual}");
            }
            return Task.CompletedTask;
        });
    await Test("RTC selection preserves explicit and implicit providers", async () =>
    {
        var defaults = new RealtimeConfiguration();
        Check(defaults.Provider == RtcProvider.Agora && defaults.RequestedProvider is null, "implicit default");
        Check(new RealtimeConfiguration("x2.0").Provider == RtcProvider.VeRtc, "X2.0 default");
        Check(new RealtimeConfiguration("custom-id", false).Provider == RtcProvider.Agora, "legacy signature");
        Check(new RealtimeConfiguration("x2.2", RtcProvider.Agora).RequestedProvider == RtcProvider.Agora, "explicit default");
        var providers = RealtimeModel.X2_2.SupportedRtcProviders;
        Check(providers.SequenceEqual(XmaxClient.GetSupportedRtcProviders("custom-id")), "custom provider list");
        Check(providers.Distinct().Count() == providers.Count, "provider uniqueness");
        if (providers.Contains(RtcProvider.Agora)) Check(providers[0] == RtcProvider.Agora, "X2.2 order");
        if (providers.Contains(RtcProvider.VeRtc))
            Check(XmaxClient.GetSupportedRtcProviders("x2.0")[0] == RtcProvider.VeRtc, "X2.0 order");
        using var client = new XmaxClient();
        foreach (var provider in providers)
        {
            var config = new RealtimeConfiguration(RealtimeModel.X2_2Flash, provider, false);
            Check(config.Provider == provider && !config.IsAdaptiveQualityEnabled, "provider and adaptation");
            await using var controller = client.CreateRealtimeManager(config);
        }
        try
        {
            _ = new RealtimeConfiguration("x2.2", (RtcProvider)1234);
            throw new Exception("Invalid provider accepted");
        }
        catch (ArgumentOutOfRangeException) { }
    });
    // Opt-in hardware check; the normal regression suite never opens a physical capture device.
    if (Environment.GetEnvironmentVariable("XMAX_TEST_CAMERA_OPTIONS") == "1")
    {
        await Test("real camera starts every model aspect with automatic capture", async () =>
        {
            var devices = await MediaDevices.ListCameraDevicesAsync();
            var selected = devices.FirstOrDefault(item => item.Name.Contains("MacBook", StringComparison.OrdinalIgnoreCase))
                ?? devices.FirstOrDefault(item => item.IsDefault) ?? devices.First();
            using var client = new XmaxClient();
            await using var realtime = client.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2 });
            foreach (var expected in new[] { new RealtimeVideoFormat(1920, 1080), new(1080, 1920),
                new(1408, 1408), new(1152, 1536), new(1536, 1152) })
            {
                var stream = await realtime.CreateLocalCameraStreamAsync(
                    videoFormat: expected, camera: RealtimeCamera.Device(selected.Id), mirror: false);
                await stream.VideoTrack.NotifyPreviewAttachedAsync();
                int received = 0;
                long last = -1;
                var deadline = DateTime.UtcNow.AddSeconds(15);
                while (received < 3 && DateTime.UtcNow < deadline)
                {
                    using var frame = stream.VideoTrack.TryAcquireFrame();
                    if (frame is not null && frame.TimestampMicroseconds > last)
                    {
                        Check(frame.Width == expected.Width && frame.Height == expected.Height, "automatic capture preserves output dimensions");
                        last = frame.TimestampMicroseconds; ++received;
                    }
                    await Task.Delay(20);
                }
                Check(received == 3, "automatic capture produces continuous preview frames");
                Console.WriteLine($"Automatic camera {selected.Name}: {expected}, frames={received}");
                await realtime.CloseAsync();
            }
        });
        await Test("real camera respects model ratios, rotation, mirror, and retained playback", async () =>
        {
            var devices = await MediaDevices.ListCameraDevicesAsync();
            var selected = devices.FirstOrDefault(item => item.Name.Contains("MacBook", StringComparison.OrdinalIgnoreCase))
                ?? devices.FirstOrDefault(item => item.IsDefault) ?? devices.First();
            using var client = new XmaxClient();
            await using var realtime = client.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2Flash });
            await realtime.SetRemoteVolumeAsync(.55f);
            foreach (bool explicitMirror in new[] { true, false })
            {
                var stream = await realtime.CreateLocalCameraStreamAsync(
                    videoFormat: explicitMirror ? RealtimeCameraRatio.Ratio9x16 : RealtimeCameraRatio.Ratio16x9,
                    camera: RealtimeCamera.Device(selected.Id),
                    rotation: explicitMirror ? CameraRotation.Clockwise90 : CameraRotation.None,
                    mirror: explicitMirror ? false : null, warmupMs: 100);
                await stream.VideoTrack.NotifyPreviewAttachedAsync();
                var expected = explicitMirror ? new RealtimeVideoFormat(704, 1280) : new RealtimeVideoFormat(1280, 704);
                var expectedMirror = !explicitMirror && (selected.Position == CameraPosition.Front ||
                    selected.Position == CameraPosition.Unspecified && selected.IsDefault);
                int received = 0;
                long last = -1;
                var deadline = DateTime.UtcNow.AddSeconds(15);
                while (received < 3 && DateTime.UtcNow < deadline)
                {
                    using var frame = stream.VideoTrack.TryAcquireFrame();
                    if (frame is not null && frame.TimestampMicroseconds > last)
                    {
                        Check(frame.Width == expected.Width && frame.Height == expected.Height, "rotated target dimensions");
                        Check(frame.Mirrored == expectedMirror, "explicit/automatic mirror state");
                        last = frame.TimestampMicroseconds; ++received;
                    }
                    await Task.Delay(20);
                }
                Check(received == 3 && stream.VideoTrack.VideoFormat == expected, "processed camera frames and target metadata");
                Check(stream.VideoTrack.Device?.Id == selected.Id, "track metadata identifies the selected native camera");
                Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "preview attachment and usable frame gate readiness");
                Check(await realtime.GetRemoteVolumeAsync() == .55f && !await realtime.GetMicrophoneEnabledAsync(), "volume retained and microphone disabled");
                Console.WriteLine($"Camera {selected.Name}: {expected}, mirror={expectedMirror}, frames={received}");
                await realtime.CloseAsync();
            }
            foreach (string action in new[] { "close", "stop", "dispose" })
            {
                var pending = client.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2Flash });
                try
                {
                    var creating = pending.CreateLocalCameraStreamAsync(camera: RealtimeCamera.Device(selected.Id));
                    Task cleanup = action == "close" ? pending.CloseAsync()
                        : action == "stop" ? pending.StopLocalCameraStreamAsync() : pending.DisposeAsync().AsTask();
                    await cleanup.WaitAsync(TimeSpan.FromSeconds(15));
                    try { await creating.WaitAsync(TimeSpan.FromSeconds(15)); }
                    catch (OperationCanceledException) { }
                    catch (ObjectDisposedException) when (action == "dispose") { }
                    if (action != "dispose")
                    {
                        Check((await pending.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle,
                            "cleanup leaves pending camera creation idle");
                        Check(await pending.GetCurrentCameraVideoFormatAsync() is null, "cleanup releases pending capture");
                    }
                    Console.WriteLine($"Camera creation interrupted through {action} without a caller token");
                }
                finally { await pending.DisposeAsync(); }
            }
        });
        Console.WriteLine($"{passed} opt-in camera checks passed");
        return 0;
    }
    await Test("trajectory pointer ends immediately and the trail fades independently", () =>
    {
        var effect = new DefaultTrajectoryEffect();
        long started = Stopwatch.GetTimestamp();
        var first = new TrajectoryPoint(20, 20);
        var last = new TrajectoryPoint(80, 60);
        effect.Sample(first, started);
        Check(effect.Head?.Center == first && effect.Strokes.Count == 0, "stationary pointer has a head but no trail");
        effect.Sample(last, started);
        var stroke = effect.Strokes.Single();
        Check(stroke.From == first && stroke.To == last && effect.Head?.Center == last, "move joins the displayed coordinates");
        effect.End();
        long halfway = started + Stopwatch.Frequency / 2;
        Check(effect.Head is null && effect.Advance(halfway), "release removes the pointer and retains the trail");
        Check(stroke.Opacity(halfway) is > .2 and < .3, "trail fades exponentially");
        effect.Advance(started + 2 * Stopwatch.Frequency);
        Check(effect.Strokes.Count == 0, "expired trail clears");
        effect.Sample(first, halfway);
        effect.Reset();
        Check(effect.Head is null && effect.Strokes.Count == 0, "reset clears all effects");
        return Task.CompletedTask;
    });
    await Test("X2.2 models preserve the corresponding X2.1 capabilities and deprecate only older IDs", () =>
    {
        Check((int)new RealtimeConfiguration().Model == 1, "existing default model");
        foreach (var (legacy, current, id) in new[] {
            ((RealtimeModel)1, RealtimeModel.X2_2, "x2.2"),
            ((RealtimeModel)2, RealtimeModel.X2_2Flash, "x2.2-flash") })
        {
            var oldInfo = XmaxClient.GetModelInfo(legacy);
            var info = XmaxClient.GetModelInfo(current);
            Check(oldInfo.Identifier == id.Replace("x2.2", "x2.1") && info.Identifier == id, "server identifiers");
            Check(info.SupportedVideoFormats.SequenceEqual(oldInfo.SupportedVideoFormats) &&
                  info.DefaultCameraFormat == oldInfo.DefaultCameraFormat &&
                  info.MinimumInputPixels == oldInfo.MinimumInputPixels &&
                  info.MaximumInputPixels == oldInfo.MaximumInputPixels &&
                  info.InputSizeAlignment == oldInfo.InputSizeAlignment, "model media capabilities");
            var warning = typeof(RealtimeModel).GetField(legacy.ToString())!
                .GetCustomAttributes(typeof(ObsoleteAttribute), false).Cast<ObsoleteAttribute>().Single();
            Check(!warning.IsError && warning.Message!.Contains(current.ToString()), "migration warning");
            Check(!typeof(RealtimeModel).GetField(current.ToString())!.IsDefined(typeof(ObsoleteAttribute), false),
                "X2.2 models are current");
        }
        return Task.CompletedTask;
    });
    await Test("model properties and string IDs preserve the requested server model", async () =>
    {
        using var client = new XmaxClient();
        foreach (var model in Enum.GetValues<RealtimeModel>())
        {
            var info = XmaxClient.GetModelInfo(model);
            Check(model.Id == info.Identifier && model.DisplayName == info.DisplayName &&
                model.DefaultFrameRate == 30 && model.DefaultCameraFormat == info.DefaultCameraFormat &&
                model.SupportedVideoFormats.SequenceEqual(info.SupportedVideoFormats) &&
                model.MinimumInputPixels == info.MinimumInputPixels && model.MaximumInputPixels == info.MaximumInputPixels &&
                model.InputSizeAlignment == info.InputSizeAlignment, "model exposes matching capabilities");
            var config = new RealtimeConfiguration(model.Id, false);
            Check(config == new RealtimeConfiguration(model, false) && config.RequestedModelId == model.Id && !config.IsAdaptiveQualityEnabled,
                "known string ID matches its model");
            await using var known = client.CreateRealtimeManager(config);
        }
        var custom = new RealtimeConfiguration("preview-custom");
        Check(custom.Model.Id == "x2.1" && (custom with { IsAdaptiveQualityEnabled = false }).RequestedModelId == "preview-custom",
            "custom IDs use local fallback and survive policy changes");
        Check((custom with { Model = RealtimeModel.X2_2Flash }).RequestedModelId == "x2.2-flash", "explicit override replaces custom ID");
        await using var manager = client.CreateRealtimeManager(custom);
        foreach (var invalid in new[] { "", "  ", "x2.2\0extra" })
            await ThrowsAsync<ArgumentException>(() => { _ = new RealtimeConfiguration(invalid); return Task.CompletedTask; });
    });
    await Test("model capabilities, client ownership and ABI flags", async () =>
    {
        Check(XmaxRuntime.Version.Length > 0, "version");
        using (var apiClient = new XmaxClient(new() { ApiKey = "offline-test" }))
        {
            await using IXmaxRealtimeManaging manager = apiClient.CreateRealtimeManager();
            await using IXmaxStorageManaging storage = apiClient.CreateStorageManager();
            IMediaServicing media = apiClient.CreateMediaService();
            Check(!manager.GetType().IsPublic && !storage.GetType().IsPublic && !media.GetType().IsPublic,
                "factories expose interfaces with private implementations");
        }
        Check(typeof(XmaxClient).Assembly.GetExportedTypes().All(type => type.Name is not
            ("IXmaxVideoSource" or "RealtimeEvent" or "VideoMirrorConfiguration" or "EncodingConfiguration")),
            "retired types must not remain in the public assembly surface");
        var model = XmaxClient.GetModelInfo();
        Check(model.Identifier == "x2.1", "default model");
        Check(new RealtimeConfiguration().IsAdaptiveQualityEnabled, "adaptive quality defaults to enabled");
        Check(model.DisplayName == "X2.1" && model.DefaultCameraFormat == new RealtimeVideoFormat(1920, 1080), "X2.1 defaults to 1920×1080 capture");
        Check(model.SupportedVideoFormats.SequenceEqual(new[] { new RealtimeVideoFormat(1920,1080), new RealtimeVideoFormat(1080,1920),
            new RealtimeVideoFormat(1408,1408), new RealtimeVideoFormat(1152,1536), new RealtimeVideoFormat(1536,1152) }), "five standard formats");
        await ThrowsAsync<ArgumentOutOfRangeException>(() =>
        {
            XmaxClient.GetModelInfo((RealtimeModel)999);
            return Task.CompletedTask;
        });
        using (var owner = new XmaxClient())
        {
            await using var selected = owner.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2 });
            await selected.CreateExternalVideoStreamAsync(new ExternalTestSource());
        }
        var client = new XmaxClient();
        Check(client.GetCapabilities().HasFlag(XmaxCapabilities.Storage), "storage capability");
        var realtime = client.CreateRealtimeManager();
        client.Dispose();
        await using (realtime)
        {
            await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
            Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "independent child");
        }
    });
    await Test("local file video derives format and supports optional looping and audio", async () =>
    {
        var parameters = typeof(IXmaxRealtimeManaging).GetMethod("CreateLocalVideoStreamAsync")!.GetParameters();
        Check(parameters.Select(p => p.Name).SequenceEqual(["file", "loop", "includeAudio"]), "file stream signature");
        Check(!parameters[0].IsOptional && parameters[1].DefaultValue is true && parameters[2].DefaultValue is true,
            "file stream defaults");
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await ThrowsAsync<ArgumentException>(() => realtime.CreateLocalVideoStreamAsync(" "));
        await ThrowsAsync<ArgumentException>(() => realtime.CreateLocalVideoStreamAsync("file\0.mp4"));
        await ThrowsAsync<XmaxException>(() => realtime.CreateLocalVideoStreamAsync("not-a-file.mp4"));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle, "bad file releases media");
        if (Environment.GetEnvironmentVariable("XMAX_TEST_VIDEO_FILE") is not { Length: > 0 } file) return;
        foreach (bool defaults in new[] { true, false })
        {
            var stream = defaults ? await realtime.CreateLocalVideoStreamAsync(file)
                : await realtime.CreateLocalVideoStreamAsync(file, loop: false, includeAudio: false);
            Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "file is ready");
            using var frame = stream.VideoTrack.TryAcquireFrame() ?? throw new Exception("Missing file preview");
            Check(frame.Width > 0 && frame.Height > 0 && !frame.Mirrored, "file dimensions and orientation");
            Check(frame.CopyBgra().Length == frame.Width * frame.Height * 4, "decoded preview pixels");
            var elapsed = Stopwatch.StartNew();
            while (true)
            {
                await Task.Delay(20);
                using var next = stream.VideoTrack.TryAcquireFrame();
                if (next is not null && next.TimestampMicroseconds > frame.TimestampMicroseconds) break;
                Check(elapsed.Elapsed < TimeSpan.FromSeconds(5), "preview advances before connecting");
            }
            await ThrowsAsync<XmaxException>(() => realtime.CreateLocalVideoStreamAsync(file));
            await realtime.CloseAsync();
        }
    });
    await Test("camera creation options retain playback and reject invalid inputs without replacing media", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await realtime.SetRemoteVolumeAsync(.65f);
        var source = new ExternalTestSource();
        var stream = await realtime.CreateExternalVideoStreamAsync(source);
        Check(await realtime.GetRemoteVolumeAsync() == .65f, "creating local media retains a preconfigured playback volume");
        Func<Task<RealtimeMediaStream>>[] invalid = [
            () => realtime.CreateLocalCameraStreamAsync(rotation: (CameraRotation)45),
            () => realtime.CreateLocalCameraStreamAsync(warmupMs: -1),
            () => realtime.CreateLocalCameraStreamAsync(warmupMs: double.NaN),
            () => realtime.CreateLocalCameraStreamAsync((RealtimeCameraRatio)0),
            () => realtime.CreateLocalCameraStreamAsync((RealtimeCameraRatio)6)
        ];
        foreach (var create in invalid) await ThrowsAsync<ArgumentOutOfRangeException>(async () => { await create(); });
        Check(typeof(XmaxClient).Assembly.GetExportedTypes().All(type => type.Name is not
            ("CreateLocalCameraStreamOptions" or "CameraCaptureFormat" or "VideoFormat" or "RealtimeCameraPreset" or "EncodingPreference")), "camera API uses Web core type names without aliases or an options wrapper");
        await ThrowsAsync<ArgumentOutOfRangeException>(() => {
            RealtimeCamera.Position(CameraPosition.Unspecified); return Task.CompletedTask;
        });
        await ThrowsAsync<XmaxException>(() => realtime.CreateLocalCameraStreamAsync(
            videoFormat: new RealtimeVideoFormat(1280, 720),
            camera: RealtimeCamera.Position(CameraPosition.Front), mirror: null, warmupMs: 200));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready && source.Sink!.IsRequestingFrames,
            "camera creation cannot replace active external media");
        Check(await realtime.GetRemoteVolumeAsync() == .65f, "rejected creation retains playback volume");
        foreach (var type in new[] { typeof(IXmaxRealtimeManaging), realtime.GetType() })
        {
            var connect = type.GetMethods().Single(method => method.Name == "ConnectAsync");
            var parameters = connect.GetParameters();
            Check(connect.ReturnType == typeof(Task) && parameters.Length == 1 &&
                parameters[0].ParameterType == typeof(CancellationToken) && parameters[0].IsOptional,
                "room entry requires no stream and returns no remote track");
            var starts = type.GetMethods().Where(method => method.Name == "StartGenerationAsync")
                .Select(method => method.GetParameters()).ToArray();
            Check(starts.Length == 2 && starts.Any(p => p.Length == 4) &&
                starts.Any(p => p.Length == 5 && p[0].Name == "localStream" && !p[0].IsOptional) &&
                starts.All(p => p[^4].Name == "context" && p[^3].Name == "faceRestoration" &&
                    p[^2].Name == "safetyCheck" && p[^2].ParameterType == typeof(bool?) &&
                    p[^2].HasDefaultValue && p[^2].DefaultValue is null &&
                    p[^1].ParameterType == typeof(CancellationToken) && p[^1].IsOptional),
                "generation accepts nullable safetyCheck after faceRestoration and before cancellation");
            var methods = type.GetMethods().Where(method => method.Name == "CreateLocalCameraStreamAsync").ToArray();
            Check(methods.Length == 2 &&
                methods.Any(m => m.GetParameters()[0].ParameterType == typeof(RealtimeCameraRatio) && !m.GetParameters()[0].IsOptional) &&
                methods.Any(m => m.GetParameters()[0].ParameterType == typeof(RealtimeVideoFormat) && m.GetParameters()[0].IsOptional) &&
                methods.All(method => method.GetParameters().Length == 6 &&
                method.GetParameters().Select(parameter => parameter.Name).SequenceEqual(new[] {
                    "videoFormat", "camera", "microphone", "rotation", "mirror", "warmupMs" })),
                "camera creation exposes only the custom-format and ratio six-parameter methods without a cancellation token");
        }
        await using var flash = client.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2Flash });
        await ThrowsAsync<ArgumentOutOfRangeException>(() => flash.CreateLocalCameraStreamAsync(
            videoFormat: (RealtimeCameraRatio)99));
    });
    await Test("Flash model uses its own camera and generation formats", async () =>
    {
        var model = XmaxClient.GetModelInfo(RealtimeModel.X2_2Flash);
        Check(model.Identifier == "x2.2-flash" && model.DisplayName == "X2.2-Flash", "Flash model identity");
        Check(model.DefaultCameraFormat == new RealtimeVideoFormat(1280, 704, 30), "Flash defaults to 1280×704 at 30 fps");
        Check(model.SupportedVideoFormats.SequenceEqual(new[] { new RealtimeVideoFormat(704, 1280), new RealtimeVideoFormat(1280, 704),
            new RealtimeVideoFormat(960, 960), new RealtimeVideoFormat(1024, 768), new RealtimeVideoFormat(768, 1024) }), "five Flash formats");
        Check(model.MinimumInputPixels == 200000 && model.MaximumInputPixels == 960 * 960, "Flash pixel limits");

        using var client = new XmaxClient();
        var media = client.CreateMediaService(RealtimeModel.X2_2Flash);
        Check(media.ResolveMediaSize(new(640, 352), RealtimeMediaSource.Image) == new MediaSize(640, 352),
            "Flash preserves external input above its 200,000-pixel minimum");
        Check(media.ResolveGenerationSize(new(1920, 1080)) == new MediaSize(1280, 704), "Flash landscape canvas");
        await using var manager = client.CreateRealtimeManager(new() { Model = RealtimeModel.X2_2Flash });
        Check(await manager.GetCurrentCameraFormatAsync() is null, "no camera format before creation");
        await ThrowsAsync<ArgumentOutOfRangeException>(() => manager.UpdateCameraFormatAsync((RealtimeCameraRatio)99));
        var stream = await manager.CreateExternalVideoStreamAsync(new ExternalTestSource(format: new(1920, 1080)));
        Check(stream.VideoTrack.VideoFormat is { } format && format.Width * format.Height <= model.MaximumInputPixels,
            "Flash external stream respects the pixel limit");
    });
    await Test("beauty configuration uses the public SDK and validates before native changes", async () =>
    {
        Check(new RealtimeVideoBeautyOptions() == new RealtimeVideoBeautyOptions(0, 0, 0, 0), "All default beauty strengths are zero");
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await realtime.SetRemoteVideoBeautyErrorListenerAsync(_ => throw new Exception("Configuration errors must not use the frame-error listener"));
        await realtime.SetRemoteVideoBeautyAsync(null);
        foreach (float invalid in new[] { -.1f, 1.1f, float.NaN, float.PositiveInfinity })
            await ThrowsAsync<XmaxException>(() => realtime.SetRemoteVideoBeautyAsync(new(Smoothness: invalid)));
        string runtime = Environment.GetEnvironmentVariable("XMAX_NATIVE_DIR") ?? AppContext.BaseDirectory;
        if (OperatingSystem.IsWindows() && File.Exists(Path.Combine(runtime, "Xmax.VideoBeautyWorker.exe"))) {
            await realtime.SetRemoteVideoBeautyAsync(new());
            await realtime.SetRemoteVideoBeautyAsync(new(Smoothness: .4f, Lightening: .3f));
            await realtime.SetRemoteVideoBeautyAsync(null);
        }
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle, "Beauty does not create a session or capture input");
        await realtime.CloseAsync();
        await realtime.SetRemoteVideoBeautyErrorListenerAsync(null);
    });
    await Test("typed credit queries fail explicitly and honor cancellation without starting a session", async () =>
    {
        using var client = new XmaxClient(new() { ApiKey = " \t \n " });
        try { await client.GetCreditBalanceAsync(); throw new Exception("Invalid key became a balance"); }
        catch (XmaxException error) { Check(error.Code == XmaxErrorCode.InvalidApiKey, "Expected missing API-key error"); }
        using var cancellation = new CancellationTokenSource();
        // Exercise a live cancellation callback across the managed/native ABI without a network request.
        await ThrowsAsync<XmaxException>(() => client.GetCreditBalanceAsync(cancellation.Token));
        cancellation.Cancel();
        await ThrowsAsync<OperationCanceledException>(() => client.GetCreditBalanceAsync(cancellation.Token));
        var disposed = new XmaxClient(); disposed.Dispose();
        await ThrowsAsync<ObjectDisposedException>(() => disposed.GetCreditBalanceAsync());
    });
    await Test("UTF-8 errors and async thread-local diagnostics", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        try { await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource(format: new(3, 5))); throw new Exception("Expected invalid argument"); }
        catch (XmaxException error) { Check(error.Code == XmaxErrorCode.InvalidConfiguration && error.Message.Length > 0, "structured error"); }
        var stream = await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
        await ThrowsAsync<XmaxException>(() => realtime.StartGenerationAsync(stream, new("中文提示词 👋")));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "failed generation retains input");
    });
    await Test("strided BGRA ownership and retained frames", async () =>
    {
        using var client = new XmaxClient();
        var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(format: new(640, 320));
        var stream = await realtime.CreateExternalVideoStreamAsync(source);
        var sink = source.Sink!;
        const int stride = 640 * 4 + 16;
        byte[] pixels = Enumerable.Repeat((byte)127, stride * 320).ToArray();
        sink.PushBgra(pixels, stride, 1000);
        using var frame = stream.VideoTrack.TryAcquireFrame() ?? throw new Exception("No local frame");
        Array.Fill(pixels, (byte)0);
        Check(frame.Width == 640 && frame.Height == 320 && !frame.Mirrored, "frame metadata");
        Check(frame.CopyBgra()[0] == 127, "push must copy pixels");
        await realtime.DisposeAsync();
        Check(frame.CopyBgra()[0] == 127, "frame outlives realtime");
        Check(!sink.IsRequestingFrames, "source becomes inert after destruction");
        sink.PushBgra(pixels, stride, 2000);
    });
    await Test("local preview coalesces notifications and isolates replacement streams", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(format: new(640, 320));
        var track = (await realtime.CreateExternalVideoStreamAsync(source)).VideoTrack;
        var pixels = new byte[640 * 320 * 4];
        using var stop = new CancellationTokenSource();
        using var signal = track.SubscribeToPreview(stop.Token) ?? throw new Exception("Missing preview signal");
        await signal.WaitAsync().WaitAsync(TimeSpan.FromSeconds(2));
        var pending = signal.WaitAsync();
        Check(!pending.IsCompleted, "an idle view waits for a notification");
        source.Sink!.PushBgra(pixels, 640 * 4, 1000);
        await pending.WaitAsync(TimeSpan.FromSeconds(2));

        using (var overlapping = track.SubscribeToPreview(stop.Token)!)
        {
            await overlapping.WaitAsync().WaitAsync(TimeSpan.FromSeconds(2));
            var next = overlapping.WaitAsync();
            source.Sink.PushBgra(pixels, 640 * 4, 2000);
            await next.WaitAsync(TimeSpan.FromSeconds(2));
        }
        pixels[0] = 127;
        source.Sink.PushBgra(pixels, 640 * 4, 3000);
        await signal.WaitAsync().WaitAsync(TimeSpan.FromSeconds(2));
        using var latest = track.TryAcquireFrame() ?? throw new Exception("Missing latest frame");
        Check(latest.TimestampMicroseconds == 3000 && latest.CopyBgra()[0] == 127, "latest pixels win");
        var idle = signal.WaitAsync();
        Check(!idle.IsCompleted, "a burst leaves no queued notifications");
        source.Sink.PushBgra(pixels, 640 * 4, 4000);
        await idle.WaitAsync(TimeSpan.FromSeconds(2));

        await realtime.StopExternalVideoStreamAsync();
        var stale = signal.WaitAsync();
        var replacement = new ExternalTestSource(format: new(640, 320));
        var current = (await realtime.CreateExternalVideoStreamAsync(replacement)).VideoTrack;
        replacement.Sink!.PushBgra(pixels, 640 * 4, 1000);
        Check(!stale.IsCompleted, "old track did not receive a replacement notification");
        stop.Cancel();
        await ThrowsAsync<OperationCanceledException>(() => stale.WaitAsync(TimeSpan.FromSeconds(2)));
        using var live = current.SubscribeToPreview(CancellationToken.None)!;
        await live.WaitAsync().WaitAsync(TimeSpan.FromSeconds(2));
        var waiting = live.WaitAsync();
        await realtime.DisposeAsync();
        await ThrowsAsync<OperationCanceledException>(() => waiting.WaitAsync(TimeSpan.FromSeconds(2)));
    });
    await Test("preview pump handles frames before attachment and after an idle interval", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(format: new(640, 320));
        var stream = await realtime.CreateExternalVideoStreamAsync(source);
        var sink = source.Sink!;
        var pixels = new byte[640 * 320 * 4];
        new Random(14).NextBytes(pixels);
        sink.PushBgra(pixels, 640 * 4, 1000);
        var failure = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
        var pump = new VideoFramePump(stream.VideoTrack, error => failure.TrySetResult(error));
        try
        {
            for (int i = 1; i <= 3; ++i)
            {
                if (i > 1)
                {
                    pixels[0]++;
                    sink.PushBgra(pixels, 640 * 4, i * 1000);
                }
                using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(3));
                XmaxVideoFrame? frame;
                while ((frame = pump.Frames.Take(out _)) is null)
                {
                    if (failure.Task.IsCompleted)
                        throw await failure.Task;
                    await Task.Delay(5, timeout.Token);
                }
                using (frame)
                {
                    Check(frame.TimestampMicroseconds == i * 1000, "frame order");
                    Check(frame.CopyBgra().SequenceEqual(pixels), "preserve all preview bytes");
                }
            }
        }
        finally
        {
            await pump.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(3));
        }
        sink.PushBgra(pixels, 640 * 4, 4000);
        using var retained = stream.VideoTrack.TryAcquireFrame();
        Check(retained?.TimestampMicroseconds == 4000 && !failure.Task.IsCompleted, "stopped view detached");
    });
    await Test("external stream starts without a frame and resizes original source pixels", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(framesPerSecond: 90);
        var stream = await realtime.CreateExternalVideoStreamAsync(source, new(640, 480, 24));
        var sink = source.Sink ?? throw new Exception("Source did not receive a sink");
        Check(sink.Format == new RealtimeVideoFormat(16, 8, 90) && sink.VideoFormat == new RealtimeVideoFormat(640, 480, 24),
            "capture and processing formats");
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "external stream is ready without a frame");
        Check(stream.VideoTrack.TryAcquireFrame() is null, "no frame before the source pushes one");
        await ThrowsAsync<XmaxException>(() => realtime.CreateExternalVideoStreamAsync(new ExternalTestSource()));

        sink.PushBgra(Enumerable.Repeat((byte)127, 64 * 8).ToArray(), 64, 1000);
        using (var frame = stream.VideoTrack.TryAcquireFrame() ?? throw new Exception("No resized preview"))
            Check(frame.Width == 640 && frame.Height == 480 && frame.CopyBgra()[0] == 127, "resized BGRA");
        sink.PushNv12(new byte[16 * 8], 16, Enumerable.Repeat((byte)45, 16 * 4).ToArray(), 16, 2000);
        using (var frame = stream.VideoTrack.TryAcquireFrame() ?? throw new Exception("No resized NV12 preview"))
            frame.ReadPlane(1, (pointer, stride, _) =>
                Check(Marshal.ReadByte(pointer) == 45 && stride == 640, "resized NV12 chroma"));
        sink.PushI420(new byte[16 * 8], 16, new byte[8 * 4], 8, Enumerable.Repeat((byte)67, 8 * 4).ToArray(), 8, 3000);
        using (var frame = stream.VideoTrack.TryAcquireFrame() ?? throw new Exception("No normalized preview"))
        {
            Check(frame.PixelFormat == VideoPixelFormat.Nv12, "typed source normalizes I420 to NV12");
            frame.ReadPlane(1, (pointer, stride, _) =>
                Check(Marshal.ReadByte(pointer) == 0 && Marshal.ReadByte(pointer, 1) == 67 && stride == 640, "interleaved chroma"));
        }

        await realtime.DisconnectAsync();
        Check(sink.IsRequestingFrames && source.StopCount == 0, "disconnect retains preview");
        await realtime.StopExternalVideoStreamAsync();
        Check(source.StopCount == 1 && stream.VideoTrack.TryAcquireFrame() is null, "stop detaches preview");
        var replacement = new ExternalTestSource();
        var next = await realtime.CreateExternalVideoStreamAsync(replacement);
        replacement.Sink!.PushBgra(new byte[64 * 8], 64, 1000);
        Check(stream.VideoTrack.TryAcquireFrame() is null, "old track does not consume replacement frames");
        using var current = next.VideoTrack.TryAcquireFrame();
        Check(current is not null && current.Width % 4 == 0 && current.Height % 4 == 0 &&
            current.Width * current.Height >= XmaxClient.GetModelInfo().MinimumInputPixels, "normalized default format");
        await realtime.CloseAsync();
        Check(replacement.StopCount == 1, "close stops the replacement source");
    });
    await Test("closing cancels source startup and allows a clean retry", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(blockStartup: true);
        var creating = realtime.CreateExternalVideoStreamAsync(source);
        await source.Entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Preparing,
            "ready is published only after the source has installed delivery");
        await realtime.DisconnectAsync();
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Preparing,
            "disconnect does not publish ready during source startup");
        await realtime.CloseAsync().WaitAsync(TimeSpan.FromSeconds(5));
        await ThrowsAsync<OperationCanceledException>(() => creating);
        Check(source.StopCount == 1 && (await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle,
            "cancelled startup released its attachment");
        var replacement = new ExternalTestSource();
        var stream = await realtime.CreateExternalVideoStreamAsync(replacement);
        replacement.Sink!.ReportError(new InvalidOperationException("external capture failed"));
        await replacement.Stopped.Task.WaitAsync(TimeSpan.FromSeconds(5));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle &&
            stream.VideoTrack.TryAcquireFrame() is null, "source failure releases media");
        var finalSource = new ExternalTestSource();
        await realtime.CreateExternalVideoStreamAsync(finalSource);
        await realtime.DisposeAsync();
        Check(finalSource.StopCount == 1, "disposal stops source delivery");
    });
    await Test("generation timing maps all eight stages and replays the latest snapshot", async () =>
    {
        var native = new xmax_event_info
        {
            struct_size = (uint)Marshal.SizeOf<xmax_event_info>(),
            @event = new()
            {
                type = (int)RealtimeEventType.Timing, session_ms = 120, rtc_join_ms = 350,
                publish_ms = 25, first_frame_ms = 400, total_ms = 1180
            },
            timing = new()
            {
                session_ms = 120, rtc_join_ms = 350, publish_ms = 25, first_frame_ms = 400,
                rtc_initialization_ms = 70, local_stream_preparation_ms = 75,
                start_signal_submission_ms = 40, remote_stream_wait_ms = 100, total_ms = 1180,
                remote_publication_wait_ms = 95, remote_subscription_request_ms = 5,
                first_decoded_frame_ms = 350, task_first_frame_confirmation_ms = 50,
                remote_subscription_reused = 0
            }
        };
        var stages = new RealtimeLaunchTiming(120, 350, 25, 400, 1180)
        {
            RtcInitializationMilliseconds = 70, LocalStreamPreparationMilliseconds = 75,
            StartSignalSubmissionMilliseconds = 40, RemoteStreamWaitMilliseconds = 100
        };
        var detailed = stages with
        {
            RemotePublicationWaitMilliseconds = 95, RemoteSubscriptionRequestMilliseconds = 5,
            FirstDecodedFrameMilliseconds = 350, TaskFirstFrameConfirmationMilliseconds = 50,
            IsRemoteSubscriptionReused = false
        };
        Check(RealtimeEvent.From(native).Timing == detailed, "all native timing fields reach the typed snapshot");
        native.timing.remote_subscription_request_ms = -1;
        native.timing.remote_subscription_reused = 1;
        native.timing.first_decoded_frame_ms = 0;
        native.timing.task_first_frame_confirmation_ms = -1;
        Check(RealtimeEvent.From(native).Timing == detailed with
        {
            RemoteSubscriptionRequestMilliseconds = null, IsRemoteSubscriptionReused = true,
            FirstDecodedFrameMilliseconds = 0, TaskFirstFrameConfirmationMilliseconds = null
        }, "a reused subscription, an immediate decode and missing task confirmation remain distinct");
        native.struct_size = (uint)(Marshal.OffsetOf<xmax_event_info>("timing").ToInt32() +
            Marshal.OffsetOf<xmax_realtime_timing>("remote_publication_wait_ms").ToInt32());
        Check(RealtimeEvent.From(native).Timing == stages, "eight-stage runtimes omit only remote video details");
        native.struct_size = (uint)Marshal.OffsetOf<xmax_event_info>("timing").ToInt32();
        Check(RealtimeEvent.From(native).Timing == new RealtimeLaunchTiming(120, 350, 25, 400, 1180),
            "older runtimes leave new fields unavailable");

        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var stream = await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
        var final = new TaskCompletionSource<RealtimeLaunchTiming>(TaskCreationOptions.RunContinuationsAsynchronously);
        int reports = 0;
        await realtime.SetLaunchTimingListenerAsync(snapshot =>
        {
            Interlocked.Increment(ref reports);
            if (snapshot.TotalMilliseconds.HasValue)
                final.TrySetResult(snapshot);
        });
        Check(reports == 1 && !final.Task.IsCompleted, "registration replays the empty snapshot");
        await ThrowsAsync<XmaxException>(() => realtime.ConnectAsync());
        await ThrowsAsync<XmaxException>(() => realtime.StartGenerationAsync(stream, new("offline test")));
        var failed = await final.Task.WaitAsync(TimeSpan.FromSeconds(3));
        Check(reports == 3 && failed.LocalStreamPreparationMilliseconds >= 0 && failed.SessionMilliseconds is null,
            "only generation reports a fresh snapshot and the failed preparation interval");
        Check(failed.RemotePublicationWaitMilliseconds is null && failed.RemoteSubscriptionRequestMilliseconds is null &&
            failed.IsRemoteSubscriptionReused is null && failed.FirstDecodedFrameMilliseconds is null &&
            failed.TaskFirstFrameConfirmationMilliseconds is null, "preparation failure leaves remote timings unavailable");
        RealtimeLaunchTiming? replay = null;
        await realtime.SetLaunchTimingListenerAsync(value => replay = value);
        Check(replay == failed, "replacement replays the latest snapshot");
        await realtime.SetLaunchTimingListenerAsync(null);
    });
    await Test("stream ownership, downlink sizing and typed listener registration", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await using var other = client.CreateRealtimeManager();
        var media = client.CreateMediaService();
        Check(media.ResolveTargetSize(new(1920, 1080), new(1920, 1080)) == new MediaSize(1920, 1080),
            "downlink preserves dimensions within tier limits");
        Check(media.ResolveTargetSize(new(641, 481), new(320.5, 240.5)) == new MediaSize(320, 240),
            "fractional bounds and odd pixel dimensions are independent of capture format");
        Check(media.ResolveMediaSize(new(641, 481), RealtimeMediaSource.Image) == new MediaSize(640, 480),
            "odd image dimensions align within the model limits");
        Check(media.ResolveGenerationSize(new(0.75, 1)) == new MediaSize(1152, 1536),
            "generation uses aspect ratio independently of frame rate");
        Check(media.ResolveMediaSize(new(1152, 1536), RealtimeMediaSource.Camera) == new MediaSize(1152, 1536),
            "camera dimensions are validated separately from device frame rate");
        _ = await MediaDevices.ListCameraDevicesAsync();
        _ = await MediaDevices.ListMicrophoneDevicesAsync();
        _ = await realtime.ListMicrophoneDevicesAsync();
        Check(!await realtime.GetMicrophoneEnabledAsync(), "no camera microphone is active");

        int heartbeatSends = 0;
        await realtime.SetHeartbeatListenerAsync(_ => Interlocked.Increment(ref heartbeatSends));
        await realtime.SetHeartbeatListenerAsync(null);
        Check(heartbeatSends == 0, "registering a heartbeat listener before generation must not send or replay");
        var initialLevel = new TaskCompletionSource<float?>(TaskCreationOptions.RunContinuationsAsynchronously);
        await realtime.SetMicrophoneLevelListenerAsync(level => initialLevel.TrySetResult(level));
        Check(initialLevel.Task.IsCompletedSuccessfully && initialLevel.Task.Result is null, "registration awaits the initial microphone reading");
        await realtime.SetMicrophoneLevelListenerAsync(null);
        var state = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        await realtime.SetStateListenerAsync(item =>
        {
            if (item.ConnectionState == RealtimeConnectionState.Ready)
                state.TrySetResult();
        });
        var encoding = new RealtimeVideoFormat(1280, 720, 30, 0, 2500, RealtimeVideoEncoderPreference.MaintainQuality);
        var original = await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource(), encoding);
        var trackFormat = original.VideoTrack.VideoFormat;
        Check(original.VideoTrack.Id == original.Id && original.VideoTrack.Device is null &&
            trackFormat?.MinimumBitrate == 0 && trackFormat?.MaximumBitrate == 2500 &&
            trackFormat?.EncoderPreference == RealtimeVideoEncoderPreference.MaintainQuality, "track carries applied external encoding");
        await state.Task.WaitAsync(TimeSpan.FromSeconds(3));
        await ThrowsAsync<ArgumentException>(() => other.StartGenerationAsync(original));
        await ThrowsAsync<XmaxException>(() => realtime.ConnectAsync());
        try
        {
            await realtime.StartGenerationAsync(new GenerationContext("prompt"));
            throw new Exception("Context-only generation connected unexpectedly");
        }
        catch (XmaxException error) when (error.Code == XmaxErrorCode.InvalidState) { }
        await realtime.StopLocalCameraStreamAsync();
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "camera stop preserves external input");
        var disconnected = await realtime.GetStateAsync();
        Check(disconnected.Reason is RealtimeReason.Failure { Error.Code: XmaxErrorCode.InvalidApiKey }, "connection failure is published");
        await realtime.DisconnectAsync(RealtimeReason.OrientationChanged);
        await realtime.DisconnectAsync(new RealtimeReason.Failure(new XmaxException(XmaxErrorCode.ApiError, "调用方断开", 42, 403)));
        var repeated = await realtime.GetStateAsync();
        Check(repeated.ConnectionState == RealtimeConnectionState.Ready && repeated.SessionId == disconnected.SessionId &&
            repeated.Reason is RealtimeReason.Failure { Error.Code: XmaxErrorCode.InvalidApiKey }, "disconnect on ready preserves the native state and reason");
        await realtime.StopExternalVideoStreamAsync();
        var replacement = await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
        Check(replacement.Id != original.Id, "replacement receives a new stream identity");
        await ThrowsAsync<XmaxException>(() => realtime.StartGenerationAsync(original, new("prompt")));
        using var storageClient = new XmaxClient(new() { ApiKey = "offline-test" });
        await using var storage = storageClient.CreateStorageManager();
        var uploads = typeof(IXmaxStorageManaging).GetMethods().Where(m => m.Name == "UploadImageAsync").ToArray();
        Check(uploads.Length == 2, "path and memory image uploads");
        foreach (var upload in uploads)
        {
            var parameters = upload.GetParameters();
            Check(parameters.Length == 5 && parameters[0].Name is "path" or "data",
                  "image uploads require only a path or image bytes");
            Check(parameters[^4].Name == "safetyCheck" && parameters[^4].DefaultValue is false &&
                  parameters[^3].Name == "compression" && parameters[^3].DefaultValue is true,
                  "image uploads default to JPEG compression without safety checks");
        }
        await ThrowsAsync<XmaxException>(() => storage.UploadImageAsync(new byte[] { 1 }));
        await ThrowsAsync<XmaxException>(() => storage.UploadImageAsync(new byte[] { 1 }, compression: false));
        var videos = typeof(IXmaxStorageManaging).GetMethods().Where(m => m.Name == "UploadVideoAsync").ToArray();
        Check(videos.Length == 2 && videos.All(m => m.GetParameters() is
            [{ Name: "data" or "path", IsOptional: false }, { Name: "progress", IsOptional: true },
             { Name: "cancellationToken", IsOptional: true }]), "video uploads infer metadata");
        await ThrowsAsync<XmaxException>(() => storage.UploadVideoAsync(new byte[] { 1 }));
        await ThrowsAsync<OperationCanceledException>(() => storage.UploadVideoAsync("test.mp4", null, new(true)));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Ready, "stale generation does not disturb the current input");
    });
    await Test("typed state carries failure details to the chosen callback context", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var initial = await realtime.GetStateAsync();
        Check(initial == new RealtimeState(RealtimeConnectionState.Idle), "initial identifiers and reason are absent");
        var context = new TestCallbackContext();
        var delivered = new TaskCompletionSource<RealtimeState>(TaskCreationOptions.RunContinuationsAsynchronously);
        await realtime.SetStateListenerAsync(state =>
        {
            if (state.Reason is RealtimeReason.Failure && SynchronizationContext.Current == context)
                delivered.TrySetResult(state);
        }, context);
        var source = new ExternalTestSource();
        await realtime.CreateExternalVideoStreamAsync(source);
        source.Sink!.ReportError(new InvalidOperationException("External capture lost"));
        var failure = await delivered.Task.WaitAsync(TimeSpan.FromSeconds(5));
        Check(failure.ConnectionState == RealtimeConnectionState.Idle &&
            failure.Reason is RealtimeReason.Failure { Error.Code: XmaxErrorCode.MediaError, Error.Message: "External capture lost" },
            "state callback includes the original failure");
        Check((await realtime.GetStateAsync()).Reason is RealtimeReason.Failure { Error.Message: "External capture lost" },
            "state query includes the original failure");
        var replay = new TaskCompletionSource<RealtimeState>(TaskCreationOptions.RunContinuationsAsynchronously);
        using var finishReplay = new ManualResetEventSlim();
        var registration = realtime.SetStateListenerAsync(state =>
        {
            replay.TrySetResult(state);
            finishReplay.Wait(TimeSpan.FromSeconds(5));
        }, context);
        Check((await replay.Task.WaitAsync(TimeSpan.FromSeconds(5))).Reason is
            RealtimeReason.Failure { Error.Message: "External capture lost" }, "registration replays the current state");
        Check(!registration.IsCompleted, "registration waits for the replay callback to return");
        finishReplay.Set();
        await registration.WaitAsync(TimeSpan.FromSeconds(5));
        Check(new GenerationContext("  prompt  ", " \u200B\u3000").ReferencePath is null &&
            new GenerationContext("\u200B提示词\u2029", "  ref ").Prompt == "提示词", "generation context normalization");
    });
    await Test("typed observations and external source lifecycle use the controller context", async () =>
    {
        using var client = new XmaxClient();
        var context = new TestCallbackContext();
        await using var realtime = client.CreateRealtimeManager(null, context);
        await realtime.SetUplinkVideoStatisticsListenerAsync(_ => { });
        await realtime.SetDownlinkVideoStatisticsListenerAsync(_ => { });
        Check(context.PostCount == 0, "registering video statistics must not replay a snapshot");

        SynchronizationContext? microphoneContext = null;
        await realtime.SetMicrophoneLevelListenerAsync(_ => microphoneContext = SynchronizationContext.Current);
        Check(ReferenceEquals(microphoneContext, context), "microphone replay uses the controller context");

        var source = new ExternalTestSource();
        await realtime.CreateExternalVideoStreamAsync(source);
        Check(ReferenceEquals(source.StartContext, context), "source startup uses the controller context");
        await realtime.StopExternalVideoStreamAsync();
        Check(ReferenceEquals(source.StopContext, context), "source stop uses the same context");
    });
    await Test("source replacement discards stale frames", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var firstSource = new ExternalTestSource();
        await realtime.CreateExternalVideoStreamAsync(firstSource);
        var old = firstSource.Sink!;
        await realtime.StopExternalVideoStreamAsync();
        var nextSource = new ExternalTestSource();
        var stream = await realtime.CreateExternalVideoStreamAsync(nextSource);
        var current = nextSource.Sink!;
        byte[] pixels = new byte[64 * 8];
        Check(!old.IsRequestingFrames, "stale binding has stopped");
        old.PushBgra(pixels, 64, 1000);
        Check(stream.VideoTrack.TryAcquireFrame() is null, "stale binding ignored");
        current.PushBgra(pixels, 64, 2000);
        using var frame = stream.VideoTrack.TryAcquireFrame();
        Check(frame?.TimestampMicroseconds == 2000, "current binding accepted");
    });
    await Test("strided NV12 and I420 preserve chroma through external stream processing", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        var source = new ExternalTestSource(format: new(640, 320));
        var stream = await realtime.CreateExternalVideoStreamAsync(source);
        var sink = source.Sink!;
        sink.PushNv12(new byte[644 * 320], 644, Enumerable.Repeat((byte)45, 644 * 160).ToArray(), 644, 1000);
        using (var frame = stream.VideoTrack.TryAcquireFrame()!)
        {
            Check(frame.PixelFormat == VideoPixelFormat.Nv12, "NV12 format");
            frame.ReadPlane(1, (pointer, stride, size) => Check(Marshal.ReadByte(pointer) == 45 && stride >= 640 && size >= 640 * 160, "NV12 chroma plane"));
        }
        sink.PushI420(new byte[644 * 320], 644, new byte[324 * 160], 324,
            Enumerable.Repeat((byte)67, 324 * 160).ToArray(), 324, 2000);
        using (var frame = stream.VideoTrack.TryAcquireFrame()!)
        {
            Check(frame.PixelFormat == VideoPixelFormat.Nv12, "I420 is normalized to NV12");
            frame.ReadPlane(1, (pointer, stride, size) =>
                Check(Marshal.ReadByte(pointer) == 0 && Marshal.ReadByte(pointer, 1) == 67 &&
                    stride >= 640 && size >= 640 * 160, "I420 chroma is interleaved as UV"));
        }
    });
    await Test("event callback failures are isolated", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await realtime.SetStateListenerAsync(_ => throw new InvalidOperationException("Application callback failure"));
        var ready = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        await realtime.SetStateListenerAsync(state =>
        {
            if (state.ConnectionState == RealtimeConnectionState.Ready)
                ready.TrySetResult();
        });
        await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
        await ready.Task.WaitAsync(TimeSpan.FromSeconds(5));
    });
    await Test("cancelled admission and repeated asynchronous disposal", async () =>
    {
        using var client = new XmaxClient();
        var realtime = client.CreateRealtimeManager();
        using var stop = new CancellationTokenSource(); stop.Cancel();
        await ThrowsAsync<OperationCanceledException>(() => realtime.ConnectAsync(stop.Token));
        Check((await realtime.GetStateAsync()).ConnectionState == RealtimeConnectionState.Idle, "cancelled room entry stays idle");
        await realtime.CreateExternalVideoStreamAsync(new ExternalTestSource());
        await Task.WhenAll(realtime.DisposeAsync().AsTask(), realtime.DisposeAsync().AsTask());
        await ThrowsAsync<ObjectDisposedException>(() => realtime.CreateExternalVideoStreamAsync(new ExternalTestSource()));
    });
    await Test("cancellation can interrupt blocking native work without an admission deadlock", async () =>
    {
        using var stop = new CancellationTokenSource();
        using var started = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        var task = Task.Run(() => NativeCancellation.Run(stop.Token, () =>
        { started.Set(); Check(release.Wait(5000), "cancel did not run concurrently"); return 1; }, () => release.Set()));
        Check(started.Wait(5000), "operation did not begin");
        await stop.CancelAsync();
        await ThrowsAsync<OperationCanceledException>(async () => await task);
    });
    await Test("cancellation also reaches an operation admitted after its first cancel request", async () =>
    {
        using var stop = new CancellationTokenSource();
        using var entered = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        int ready = 0;
        var task = Task.Run(() => NativeCancellation.Run(stop.Token, () =>
        {
            entered.Set(); Thread.Sleep(60); Volatile.Write(ref ready, 1);
            Check(release.Wait(3000), "early cancellation missed late native admission");
            return 1;
        }, () => { if (Volatile.Read(ref ready) == 1) release.Set(); }));
        Check(entered.Wait(3000), "operation did not enter");
        await stop.CancelAsync();
        await ThrowsAsync<OperationCanceledException>(async () => await task);
    });
    await Test("storage cancellation, error propagation and disposal", async () =>
    {
        foreach (string key in new[] { "", "\u200B\u3000" })
        {
            using var missingKey = new XmaxClient(new() { ApiKey = key });
            try { await using var unexpected = missingKey.CreateStorageManager(); throw new Exception("Expected an empty API key error"); }
            catch (XmaxException error) { Check(error.Code == XmaxErrorCode.InvalidApiKey, "storage validates the API key at creation"); }
        }
        using var client = new XmaxClient(new() { ApiKey = "offline-test" });
        await using var storage = client.CreateStorageManager();
        await ThrowsAsync<XmaxException>(() => storage.UploadImageAsync("missing-中文.png"));
        await ThrowsAsync<OperationCanceledException>(() =>
            storage.UploadImageAsync("missing-中文.png", cancellationToken: new CancellationToken(canceled: true)));
    });
    await Test("typed storage downloads follow a loopback HTTP redirect", async () =>
    {
        using var client = new XmaxClient(new() { ApiKey = "offline-test" });
        await using var storage = client.CreateStorageManager();
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        async Task ServeAsync()
        {
            foreach (var path in new[] { "/redirect", "/image" })
            {
                using var connection = await listener.AcceptTcpClientAsync(timeout.Token);
                using var network = connection.GetStream();
                using var reader = new StreamReader(network, leaveOpen: true);
                var request = await reader.ReadLineAsync(timeout.Token);
                Check(request?.StartsWith($"GET {path} ", StringComparison.Ordinal) == true, "expected redirect request");
                while (await reader.ReadLineAsync(timeout.Token) is { Length: > 0 }) { }
                string response = path == "/redirect"
                    ? "HTTP/1.1 302 Found\r\nLocation: /image\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                    : "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndata";
                await network.WriteAsync(Encoding.ASCII.GetBytes(response), timeout.Token);
            }
        }

        string destination = Path.Combine(Path.GetTempPath(), $"xmax-redirect-{Guid.NewGuid():N}.png");
        try
        {
            var serving = ServeAsync();
            var downloading = storage.DownloadImageAsync($"http://127.0.0.1:{port}/redirect", destination,
                cancellationToken: timeout.Token);
            await Task.WhenAll(serving, downloading);
            Check(File.ReadAllText(destination) == "data", "only the redirected file body was published");
        }
        finally { File.Delete(destination); }
    });
    await Test("disposal cancels late admission and retains the native handle until completion", async () =>
    {
        using var handle = CreateNativeClient();
        var operations = new OperationTracker(handle);
        using var entered = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        int ready = 0;
        var task = operations.Run(value =>
        {
            entered.Set(); Thread.Sleep(60); Volatile.Write(ref ready, 1);
            Check(release.Wait(3000), "close missed late admission");
            Check(!handle.IsClosed, "native handle released while in use");
            return 0;
        });
        Check(entered.Wait(3000), "operation did not start");
        await operations.DisposeAsync(_ => { if (Volatile.Read(ref ready) == 1) release.Set(); }).WaitAsync(TimeSpan.FromSeconds(5));
        await task;
        Check(handle.IsClosed, "native handle was not released");
    });
    await Test("managed media IDs are nullable and outlive the borrowed view", () =>
    {
        unsafe
        {
            using var task = new Utf8("task-sample?os=windows");
            long id = 0;
            var view = new xmax_media_frame_view { task_id = task.Pointer, frame_id = &id };
            using var frame = new RealtimeVideoFrame(new NativeHandle(0, HandleKind.MediaFrame), view);
            id = 19;
            task.Pointer[0] = 0;
            Check(frame.TaskId == "task-sample?os=windows" && frame.FrameId == 0, "metadata was not copied");
            using var empty = new RealtimeVideoFrame(new NativeHandle(0, HandleKind.MediaFrame), default);
            Check(empty.TaskId is null && empty.FrameId is null, "missing frame ID must not become zero");
        }
        return Task.CompletedTask;
    });
    await Test("local, immediate and playback listeners coexist and preserve monitor volume", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await realtime.SetRemoteVolumeAsync(.37f);
        await realtime.SetLocalMediaFrameListenerAsync(frame => frame.Dispose());
        await realtime.SetRemoteMediaFrameListenerAsync(frame => frame.Dispose());
        await realtime.SetRemoteMediaFrameListenerAsync(RealtimeMediaFrameDelivery.Playback, frame => frame.Dispose());
        await realtime.SetRemotePlaybackOffsetAsync(int.MinValue);
        await realtime.SetRemotePlaybackOffsetAsync(int.MaxValue);
        await ThrowsAsync<XmaxException>(() => realtime.SetRemoteMediaFrameListenerAsync((RealtimeMediaFrameDelivery)99, null));
        await realtime.SetLocalMediaFrameListenerAsync(null);
        await realtime.SetRemoteMediaFrameListenerAsync(null);
        await realtime.SetRemoteMediaFrameListenerAsync(RealtimeMediaFrameDelivery.Playback, null);
        Check(await realtime.GetRemoteVolumeAsync() == .37f, "local volume changed");
        await realtime.CloseAsync();
    });
    await Test("remote callback registration survives GC and supports replacement", async () =>
    {
        using var client = new XmaxClient();
        await using var realtime = client.CreateRealtimeManager();
        await realtime.SetRemoteMediaFrameListenerAsync(packet => packet.Dispose());
        GC.Collect(); GC.WaitForPendingFinalizers();
        await realtime.SetRemoteMediaFrameListenerAsync(packet => packet.Dispose());
        await realtime.SetRemoteMediaFrameListenerAsync(null);
    });
    Console.WriteLine($"{passed} managed SDK tests passed");
    return 0;
}
catch (Exception error) { Console.Error.WriteLine(error); return 1; }


sealed class ExternalTestSource(bool blockStartup = false, uint framesPerSecond = 30, RealtimeVideoFormat? format = null) : IRealtimeExternalVideoSource
{
    public RealtimeVideoFormat VideoFormat => format ?? new(16, 8, framesPerSecond);
    public IRealtimeExternalFrameSink? Sink { get; private set; }
    public int StopCount { get; private set; }
    public SynchronizationContext? StartContext { get; private set; }
    public SynchronizationContext? StopContext { get; private set; }
    public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
    public TaskCompletionSource Stopped { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

    public Task StartAsync(
        IRealtimeExternalFrameSink sink,
        CancellationToken cancellationToken
    )
    {
        StartContext = SynchronizationContext.Current;
        Sink = sink;
        Entered.TrySetResult();
        return blockStartup ? Task.Delay(Timeout.Infinite, cancellationToken) : Task.CompletedTask;
    }

    public Task StopAsync()
    {
        StopContext = SynchronizationContext.Current;
        ++StopCount;
        Sink = null;
        Stopped.TrySetResult();
        return Task.CompletedTask;
    }
}


sealed class TestCallbackContext : SynchronizationContext
{
    private int postCount;
    public int PostCount => Volatile.Read(ref postCount);
    public override void Post(SendOrPostCallback callback, object? state)
    {
        Interlocked.Increment(ref postCount);
        ThreadPool.QueueUserWorkItem(_ =>
        {
            var previous = Current;
            SetSynchronizationContext(this);
            try { callback(state); }
            finally { SetSynchronizationContext(previous); }
        });
    }
}
