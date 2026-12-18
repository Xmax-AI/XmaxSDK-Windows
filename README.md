<p align="center">
  <img src="./Materials/images/brand/xmax-sdk.png" alt="XmaxSDK — Realtime Interactive Video Generation" width="880">
</p>

<p align="center">
  <a href="https://learn.microsoft.com/windows/"><img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-007AFF" alt="Windows 10 / 11 x64"></a>
  <a href="https://isocpp.org/"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C" alt="C++17"></a>
  <a href="https://dotnet.microsoft.com/"><img src="https://img.shields.io/badge/.NET-10-512BD4" alt=".NET 10"></a>
  <a href="https://platform.xmaxai.com/"><img src="https://img.shields.io/badge/Realtime-AI-FF9500" alt="Realtime AI"></a>
  <a href="./LICENSE"><img src="https://img.shields.io/badge/License-MIT-4C9A2A" alt="MIT License"></a>
</p>

We introduce XmaxSDK, a Windows SDK designed for real-time interactive video generation via Xmax models. XmaxSDK implements an end-to-end pipeline covering media acquisition, video streaming, frame-by-frame generation, and on-device rendering, enabling developers to seamlessly integrate low-latency, high-fidelity video transformations into creative applications at a much lower cost than alternative solutions.

<p align="center"><img src="./Materials/images/xlab/generation-demo.gif" alt="X-Lab realtime generation demo" width="33%" /><img src="./Materials/images/xlab/index-demo.gif" alt="X-Lab index demo" width="33%" /><img src="./Materials/images/xlab/storage-demo.gif" alt="X-Lab storage demo" width="33%" /></p>

<br>

## What you can build with XmaxSDK

<table>
  <tr>
    <th width="24%" align="left">Realtime Use Case</th>
    <th width="60%" align="left">Description</th>
    <th width="16%" align="center">Demo</th>
  </tr>
  <tr>
    <td rowspan="2" width="24%" valign="middle">
      <strong>Character Swapping</strong>
    </td>
    <td width="60%" valign="middle">
      Replace anyone in your live feed with a designated avatar in real-time.
    </td>
    <td rowspan="2" width="16%" align="center" valign="middle">
      <a href="./Materials/videos/use-cases/character-swapping.mp4">
        <img src="./Materials/images/use-cases/character-swapping-poster.png" alt="Play the Character Swapping demo" width="120">
        <br>
        <sub>▶ Play demo</sub>
      </a>
    </td>
  </tr>
  <tr>
    <td width="60%" valign="middle">
      <strong>Prompt:</strong> <code>视频中角色替换成参考图中角色</code>
      <br><br>
      <strong>Reference image:</strong> Select a clear image of the desired character with a clean background.
    </td>
  </tr>
  <tr>
    <td rowspan="2" width="24%" valign="middle">
      <strong>Virtual Try-On</strong>
    </td>
    <td width="60%" valign="middle">
      Seamlessly change outfits, preserving exact body shape, natural motion, and an
      authentic fit.
    </td>
    <td rowspan="2" width="16%" align="center" valign="middle">
      <a href="./Materials/videos/use-cases/virtual-try-on.mp4">
        <img src="./Materials/images/use-cases/virtual-try-on-poster.png" alt="Play the Virtual Try-On demo" width="120">
        <br>
        <sub>▶ Play demo</sub>
      </a>
    </td>
  </tr>
  <tr>
    <td width="60%" valign="middle">
      <strong>Prompt:</strong> <code>视频中人物衣服替换成参考图中衣服</code>
      <br><br>
      <strong>Reference image:</strong> Select a clear image of the target outfit with a clean background.
    </td>
  </tr>
  <tr>
    <td rowspan="2" width="24%" valign="middle">
      <strong>Video Restyling</strong>
    </td>
    <td width="60%" valign="middle">
      Reimagine your world in any style with an immersive visual experience.
    </td>
    <td rowspan="2" width="16%" align="center" valign="middle">
      <a href="./Materials/videos/use-cases/video-restyling.mp4">
        <img src="./Materials/images/use-cases/video-restyling-poster.png" alt="Play the Video Restyling demo" width="120">
        <br>
        <sub>▶ Play demo</sub>
      </a>
    </td>
  </tr>
  <tr>
    <td width="60%" valign="middle">
      <strong>Prompt:</strong> <code>视频风格变为参考图指定的风格</code>
      <br><br>
      <strong>Reference image:</strong> Select an image that captures the artistic style you want to apply.
    </td>
  </tr>
  <tr>
    <td rowspan="2" width="24%" valign="middle">
      <strong>AI Companions</strong>
    </td>
    <td width="60%" valign="middle">
      Summon virtual characters into your live camera feed and interact with them
      through gestures.
    </td>
    <td rowspan="2" width="16%" align="center" valign="middle">
      <a href="./Materials/videos/use-cases/ai-companions.mp4">
        <img src="./Materials/images/use-cases/ai-companions-poster.png" alt="Play the AI Companions demo" width="120">
        <br>
        <sub>▶ Play demo</sub>
      </a>
    </td>
  </tr>
  <tr>
    <td width="60%" valign="middle">
      <strong>Prompt:</strong> <code>指定角色在场景中互动</code>
      <br><br>
      <strong>Reference image:</strong> Select a clear image of the virtual character you want to summon with a clean background.
    </td>
  </tr>
</table>

<br>

## Why XmaxSDK?

<table>
  <thead>
    <tr>
      <th height="104" align="center" valign="middle">
        <img src="./Materials/images/why/low-latency.svg" alt="Low latency" width="36" height="36"><br>Low latency
      </th>
      <th height="104" align="center" valign="middle">
        <img src="./Materials/images/why/low-cost.svg" alt="Cost efficiency" width="36" height="36"><br>Cost efficiency
      </th>
      <th height="104" align="center" valign="middle">
        <img src="./Materials/images/why/high-fidelity.svg" alt="High fidelity" width="36" height="36"><br>High fidelity
      </th>
    </tr>
  </thead>
  <tbody>
    <tr>
      <td>End-to-end latency is measured in <img src="./Materials/images/why/latency-highlight.svg" alt="hundreds of milliseconds" width="192" height="20" align="absmiddle">, ensuring that updates to generation conditions and interaction controls are reflected instantly.</td>
      <td>Run on a <img src="./Materials/images/why/gpu-highlight.svg" alt="single RTX 5090" width="126" height="20" align="absmiddle">, reducing inference costs by orders of magnitude versus datacenter GPUs like H100.</td>
      <td>Our models support real-time generation at up to <img src="./Materials/images/why/resolution-highlight.svg" alt="1080p" width="48" height="20" align="absmiddle">, delivering production-ready, high-quality video output.</td>
    </tr>
  </tbody>
</table>

<br>

## Prerequisites

- Windows 10 version 2004 (19041) or later, or Windows 11; x64 applications
- A C++17 compiler, Visual Studio 2022 C++ desktop tools and CMake 3.24 or later for native source builds
- .NET 10 SDK for C# applications; Windows App SDK for WinUI 3 applications
- An Xmax API key

> [!WARNING]
> Never commit your Xmax API key to version control. Pass it securely at
> runtime or use short-lived temporary keys issued by the Xmax API. For step-by-step
> instructions, see [Authentication](https://platform.xmaxai.com/docs/authentication).

<br>

## Installation

### NuGet

Use your local package folder as the NuGet source. For the WinUI quick start:

```powershell
dotnet add package Xmax.SDK.WinUI --source C:/path/to/packages
```

Use `Xmax.SDK.Wpf` for WPF, or `Xmax.SDK` without UI controls. Target x64.

### CMake

Download and extract the SDK from [GitHub Releases](https://github.com/Xmax-AI/XmaxSDK-Windows/releases).
Set `CMAKE_PREFIX_PATH` to the extracted folder, then link your target:

```cmake
find_package(XmaxSDK CONFIG REQUIRED)
target_link_libraries(YourApp PRIVATE Xmax::SDK)
```

<br>

## Quick Start

Use your front camera to turn yourself into a character from a reference image in real time.

```csharp
using Xmax.SDK;
using Xmax.SDK.WinUI;

// Initialize the client
using var client = new XmaxClient(new XmaxConfiguration
{
    ApiKey = "<YOUR_XMAX_API_KEY>",
    Environment = XmaxEnvironment.Global
});

// Initialize the realtime manager
await using var realtime = client.CreateRealtimeManager(new RealtimeConfiguration
{
    Model = RealtimeModel.X2_2
});

// Create the video view
var videoView = new XmaxRealtimeDualVideoView();
videoContainer.Children.Add(videoView);

var cameraStream = await realtime.CreateLocalCameraStreamAsync(
    microphone: RealtimeMicrophone.Disabled
);
videoView.LocalTrack = cameraStream.VideoTrack;

var resultStream = await realtime.StartGenerationAsync(
    cameraStream,
    new GenerationContext(
        prompt: "视频中角色替换成参考图中角色",
        referencePath: "https://cdn.xmax.ai/images/playground/charx/charx_image1.png?v=26&presetVersion=20261022"
    )
);
videoView.RemoteTrack = resultStream.VideoTrack;

// Run the following when generation is no longer needed
await realtime.CloseAsync();
```

### Synchronized playback on Windows

The realtime controller owns local audio playback. Attach the result video track to your view as usual. Call `await realtime.SetRemoteVolumeAsync(1f)` to enable local monitoring. It starts muted. The video view can be detached without stopping audio.

For a second destination, choose a **playback** endpoint from `await MediaDevices.ListAudioOutputDevicesAsync()`. Pass the selected endpoint ID and your video callback to the following helper. Keep the returned handle alive for as long as that output is needed.

```csharp
static async Task<RealtimeMediaOutput> OpenMeetingOutputAsync(
    IXmaxRealtimeManaging realtime, string endpointId, Action<RealtimeVideoFrame> publish)
{
    return await realtime.CreateMediaOutputAsync(new MediaOutputOptions
    {
        Audio = AudioTarget.Device(endpointId),
        Volume = 1f,
        SyncOffsetMilliseconds = 0,
        OnVideoFrame = frame =>
        {
            using (frame) publish(frame);
        }
    });
}
```

Use `await using` for the handle. The callback runs on a worker and receives the latest due frame. Copy any pixels needed after the callback returns. Keep the callback short. Use `SetRemoteMediaFrameListenerAsync` separately if you need the decoded media for analysis or recording.

- Each output has independent gain and buffering. Pass a new options record to `UpdateAsync` to change settings. Positive offsets delay audio, negative offsets delay video, up to 5000 ms in either direction.
- `AudioTarget.None` selects video only. `AudioTarget.SystemDefault` follows system changes. An explicitly selected device never falls back to the speakers. Initial device errors fail creation. During playback, monitor `StatusChanged` for `AudioUnavailable`.
- `GetStatistics()` distinguishes measured device position from estimates. Its sync error measures video delivery against the output clock, excluding downstream rendering and network latency.
- Disconnecting clears buffered data. The output can follow a new result stream until disposed or the controller is closed. After `CloseAsync`, create new outputs.
- Native consumers can use `xmax::realtime::create_media_output` and poll `acquire_video()`. Custom audio engines can pull PCM with `render_audio()` or implement `IAudioPlaybackSink` in .NET.

<br>

## Dependencies

- <ins><strong>Agora RTC SDK</strong></ins> enables low-latency, real-time audio and video communication.
- <ins><strong>Tencent Cloud COS integration</strong></ins> handles media upload and download via object storage, using SDK-managed HTTPS requests and HMAC signing through WinHTTP and BCrypt.

<br>

## Contact us

For bug reports and feature requests, please open a
[GitHub Issue](https://github.com/Xmax-AI/XmaxSDK-Windows/issues). For integration
assistance and technical support, contact us at [sdk@xmax.ai](mailto:sdk@xmax.ai).

<br>

## Responsible Use

Use XmaxSDK in compliance with applicable laws and respect the rights of others.
Obtain any required permissions and consents before submitting or using another
person’s likeness, voice, or other protected material. Do not use the SDK to
facilitate fraud, unlawful impersonation, or other illegal activity.

XmaxSDK is licensed under the MIT License. Access to Xmax-hosted services is
governed by the applicable Xmax service terms.

<br>

## License

XmaxSDK is available under the terms of the [MIT License](LICENSE).
