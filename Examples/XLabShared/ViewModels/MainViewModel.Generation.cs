//
//  MainViewModel.Generation.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using Xmax.SDK;

namespace XLab.Shared.ViewModels;

internal sealed partial class MainViewModel
{
    /// <summary>
    /// Starts generation with the current input, prompt, and reference.
    /// </summary>
    /// <returns>A task that tracks preparation and the generation request.</returns>
    public async Task GenerateAsync()
    {
        if (string.IsNullOrWhiteSpace(ApiKey))
            throw new InvalidOperationException("实时生成需要 Xmax API Key；摄像头预览可以单独使用。");
        if (string.IsNullOrWhiteSpace(Prompt))
            throw new InvalidOperationException("请输入生成提示词。");
        await EnsureSessionAsync();
        var currentSession = session ?? throw new OperationCanceledException();
        int current = revision;
        operationCancellation = new();
        try
        {
            await GenerateOnStreamAsync(
                currentSession,
                new(
                    Prompt,
                    ReferenceImage
                ),
                FaceRestoration,
                current,
                operationCancellation.Token
            );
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
    /// Submits generation conditions and binds the result if the session is still current.
    /// </summary>
    /// <param name="target">The realtime manager that owns the local stream.</param>
    /// <param name="context">The prompt and optional reference image.</param>
    /// <param name="faceRestoration">Whether to restore facial detail.</param>
    /// <param name="current">The session revision at submission.</param>
    /// <param name="cancellationToken">A token that can cancel the request.</param>
    /// <returns>A task that completes after the generation request and track update.</returns>
    /// <remarks>
    /// A result from a previous session must never replace the track shown for the current session.
    /// </remarks>
    private async Task GenerateOnStreamAsync(
        IXmaxRealtimeManaging target,
        GenerationContext context,
        bool faceRestoration,
        int current,
        CancellationToken cancellationToken = default
    )
    {
        var stream = localStream ?? throw new OperationCanceledException();
        var result = await target.StartGenerationAsync(
            stream,
            context,
            faceRestoration,
            cancellationToken: cancellationToken
        );
        if (current == revision)
            RemoteVideo = result.VideoTrack;
    }
}
