//
//  MainWindow.Verification.Recording.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Reflection;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using XLab.Shared.Recording;
using XLab.Shared.ViewModels;
using Xmax.SDK;

namespace XLabWinUI;

public sealed partial class MainWindow
{
    /// <summary>
    /// Verifies the recording workflow with synthetic media.
    /// </summary>
    /// <returns>A task that tracks the recording checks.</returns>
    private async Task VerifyRecordingAsync()
    {
        Check(
            !recordButton.IsEnabled && !Model.CanRecord,
            "UI preview must not enable live recording."
        );
        // Exercise a full layout with the finishing indicator visible, even when
        // the synthetic encoder finishes before the next UI frame.
        recordButton.IsLoading = true;
        recordButton.Refresh();
        await Task.Delay(250);
        await SaveScreenshotAsync(
            "recording-finishing",
            header
        );
        recordButton.IsLoading = false;
        recordButton.Refresh();
        // Use an idle native handle and synthetic packets: no camera, API key, RTC join, or cloud task.
        // Disconnect automatic picker presentation so save-failure/retry can be exercised deterministically.
        Model.PropertyChanged -= ModelChanged;
        using var client = new XmaxClient();
        var native = client.CreateRealtimeManager();
        typeof(MainViewModel).GetField(
            "session",
            BindingFlags.NonPublic | BindingFlags.Instance
        )!.SetValue(
            Model,
            native
        );
        typeof(MainViewModel).GetProperty(nameof(Model.IsPreview))!.SetValue(
            Model,
            false
        );
        typeof(MainViewModel).GetProperty(nameof(Model.State))!.SetValue(
            Model,
            RealtimeConnectionState.Generating
        );
        RefreshUi();
        string? path = null;
        try
        {
            Check(
                recordButton.IsEnabled && Model.CanRecord,
                "A ready session cannot start recording."
            );
            var peer = FrameworkElementAutomationPeer.CreatePeerForElement(recordButton)!;
            ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
            await UntilAsync(() => Model.IsRecording);
            var registration = (Task)typeof(MainViewModel).GetField(
                "recordingRegistration",
                BindingFlags.NonPublic | BindingFlags.Instance
            )!.GetValue(Model)!;
            await registration;
            RefreshUi();
            Check(
                recordButton.Text == "Stop Recording" &&
                recordButton.Glyph == "record" &&
                recordButton.Accent &&
                recordButton.IsEnabled,
                "Active recording button state is incorrect."
            );
            await SaveScreenshotAsync(
                "recording-active",
                header
            );
            var recorder = (RemoteMediaRecorder)typeof(MainViewModel).GetField(
                "recorder",
                BindingFlags.NonPublic | BindingFlags.Instance
            )!.GetValue(Model)!;
            recorder.Append(new RecordingVideoFixture(0));
            recorder.Append(new RecordingVideoFixture(1_000_000));
            var finishing = Model.StopRecordingAsync();
            RefreshUi();
            Check(
                Model.IsFinishingRecording && recordButton.IsLoading && !recordButton.IsEnabled,
                "Finishing state permits a second recording."
            );
            await finishing;
            RefreshUi();
            Check(
                Model.HasRecordingToSave && recordButton.Text == "Saving…" && !Model.CanRecord && !recordButton.IsEnabled,
                "Finalized clip was not retained for saving."
            );
            path = (string)typeof(MainViewModel).GetField(
                "recordingPath",
                BindingFlags.NonPublic | BindingFlags.Instance
            )!.GetValue(Model)!;
            string output = Environment.GetEnvironmentVariable("XMAX_SMOKE_OUTPUT")!;
            try
            {
                await Model.SaveRecordingAsync(Path.Combine(
                    output,
                    Guid.NewGuid().ToString("N"),
                    "missing",
                    "clip.mp4"
                ));
                throw new Exception("Expected save failure.");
            }
            catch (DirectoryNotFoundException)
            {
            }
            Check(
                Model.HasRecordingToSave && File.Exists(path),
                "Save failure discarded the clip."
            );
            string destination = Path.Combine(
                output,
                "winui-recording.mp4"
            );
            await Model.SaveRecordingAsync(destination);
            RefreshUi();
            Check(
                !Model.HasRecordingToSave && !File.Exists(path) && File.Exists(destination) && Model.CanRecord,
                "Save retry did not restore recording availability."
            );
            // Stop while callback registration is still pending; all accepted frames must be finalized once.
            var starting = Model.StartRecordingAsync();
            recorder = (RemoteMediaRecorder)typeof(MainViewModel).GetField(
                "recorder",
                BindingFlags.NonPublic | BindingFlags.Instance
            )!.GetValue(Model)!;
            recorder.Append(new RecordingVideoFixture(0));
            await Model.StopAsync();
            await starting;
            Check(
                Model.HasRecordingToSave && !Model.IsRecording && !Model.IsFinishingRecording && Model.Session is null,
                "Session shutdown did not finish the active recording."
            );
            path = (string)typeof(MainViewModel).GetField(
                "recordingPath",
                BindingFlags.NonPublic | BindingFlags.Instance
            )!.GetValue(Model)!;
            await Model.DiscardRecordingAsync();
            RefreshUi();
            Check(
                !Model.HasRecordingToSave && !File.Exists(path),
                "Explicit discard leaked its temporary MP4."
            );
            Check(
                !Model.CanRecord && !recordButton.IsEnabled,
                "Closed session can still record."
            );
            await SaveScreenshotAsync(
                "recording-stopped",
                header
            );
        }
        finally
        {
            await Model.StopAsync();
            await Model.DiscardRecordingAsync();
            Model.PropertyChanged += ModelChanged;
        }
    }

    /// <summary>
    /// A synthetic video packet for exercising the MP4 recorder.
    /// </summary>
    /// <param name="microseconds">The presentation time in microseconds.</param>
    private sealed class RecordingVideoFixture(
        long microseconds
    ) : IRecordingPacket
    {
        private readonly byte[] pixels = Enumerable.Repeat(
            (byte)127,
            96 * 64 * 4
        ).ToArray();

        /// <summary>
        /// Gets the video media type used by the test packet.
        /// </summary>
        public MediaType Type => MediaType.Video;

        /// <summary>
        /// Gets the fixed stream identifier for the test.
        /// </summary>
        public ulong StreamId => 1;

        /// <summary>
        /// Gets the presentation time on the test timeline.
        /// </summary>
        public MediaTime Time => new(
            microseconds,
            1_000_000
        );

        /// <summary>
        /// Gets the duration reported by the test packet.
        /// </summary>
        public MediaTime Duration => new(1, 30);

        /// <summary>
        /// Gets the test frame width in pixels.
        /// </summary>
        public int Width => 96;

        /// <summary>
        /// Gets the test frame height in pixels.
        /// </summary>
        public int Height => 64;

        /// <summary>
        /// Gets zero because the test packet contains no audio.
        /// </summary>
        public int SampleRate => 0;

        /// <summary>
        /// Gets zero audio channels for the video packet.
        /// </summary>
        public int Channels => 0;

        /// <summary>
        /// Gets zero audio samples for the video packet.
        /// </summary>
        public int Samples => 0;

        /// <summary>
        /// Gets the size of the synthetic pixel buffer in bytes.
        /// </summary>
        public int ByteCount => pixels.Length;

        /// <summary>
        /// Pins the test pixels for the duration of the reader callback.
        /// </summary>
        /// <param name="read">The callback that receives the borrowed pixel buffer.</param>
        /// <remarks>
        /// The pixel pointer is valid only until the callback returns.
        /// </remarks>
        public unsafe void ReadVideo(
            Action<nint, int, int> read
        )
        {
            fixed (byte* data = pixels)
                read(
                    (nint)data,
                    Width * 4,
                    pixels.Length
                );
        }

        /// <summary>
        /// Rejects audio reads on the video packet.
        /// </summary>
        /// <param name="read">The audio callback, which is never invoked.</param>
        public void ReadAudio(
            Action<nint, int> read
        ) => throw new InvalidOperationException();

        /// <summary>
        /// Completes the packet lifetime without releasing any native resources.
        /// </summary>
        public void Dispose()
        {
        }
    }
}
