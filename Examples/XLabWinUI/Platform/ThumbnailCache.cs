//
//  ThumbnailCache.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.IO;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Storage.Streams;
using XLab.Shared.Platform;

namespace XLabWinUI.Platform;

/// <summary>
/// Adapts the WinUI thumbnail cache to the shared image loader.
/// </summary>
internal sealed class WinUiThumbnailLoader : IThumbnailLoader
{
    /// <inheritdoc/>
    public async Task<object> LoadAsync(
        string source
    ) => await ThumbnailCache.LoadAsync(source);
}

/// <summary>
/// Loads local thumbnails and caches downloaded reference images.
/// </summary>
internal static class ThumbnailCache
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(20) };
    private static readonly SemaphoreSlim Slots = new(6);

    /// <summary>
    /// Loads a local or remote image for a WinUI tile.
    /// </summary>
    /// <param name="source">The local path or remote image URL.</param>
    /// <returns>A task that supplies the decoded bitmap.</returns>
    internal static async Task<BitmapImage> LoadAsync(
        string source
    )
    {
        await Slots.WaitAsync();
        try
        {
            byte[] bytes;
            if (File.Exists(source))
                bytes = await File.ReadAllBytesAsync(source);
            else
            {
                string url = source.Replace(
                    "/format/webp",
                    "/format/png",
                    StringComparison.Ordinal
                );
                if (new Uri(url).Scheme != "https")
                    throw new InvalidOperationException("Thumbnail URL must use HTTPS.");
                string directory = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                    "Xmax",
                    "XLabWpf",
                    "Thumbnails"
                );
                string file = Path.Combine(
                    directory,
                    Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))) + ".png"
                );
                if (File.Exists(file))
                {
                    try
                    {
                        return await DecodeAsync(await File.ReadAllBytesAsync(file));
                    }
                    catch (Exception)
                    {
                        try
                        {
                            File.Delete(file);
                        }
                        catch (IOException)
                        {
                        }
                    }
                }
                using var response = await Http.GetAsync(
                    url,
                    HttpCompletionOption.ResponseHeadersRead
                );
                response.EnsureSuccessStatusCode();
                if (response.Content.Headers.ContentLength > 8 * 1024 * 1024)
                    throw new InvalidOperationException("Thumbnail is too large.");
                using var content = await response.Content.ReadAsStreamAsync();
                using var memory = new MemoryStream();
                byte[] buffer = new byte[16384];
                int read;
                while ((read = await content.ReadAsync(buffer)) > 0)
                {
                    if (memory.Length + read > 8 * 1024 * 1024)
                        throw new InvalidOperationException("Thumbnail is too large.");
                    await memory.WriteAsync(buffer.AsMemory(
                        0,
                        read
                    ));
                }
                bytes = memory.ToArray();
                Directory.CreateDirectory(directory);
                string temporary = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
                try
                {
                    await File.WriteAllBytesAsync(
                        temporary,
                        bytes
                    );
                    File.Move(
                        temporary,
                        file,
                        true
                    );
                }
                catch (IOException)
                {
                    if (File.Exists(temporary))
                        File.Delete(temporary);
                }
            }
            return await DecodeAsync(bytes);
        }
        finally
        {
            Slots.Release();
        }
    }

    /// <summary>
    /// Decodes an image from an in-memory stream.
    /// </summary>
    /// <param name="bytes">The encoded image bytes.</param>
    /// <returns>A task that supplies the WinUI bitmap.</returns>
    private static async Task<BitmapImage> DecodeAsync(
        byte[] bytes
    )
    {
        using var stream = new InMemoryRandomAccessStream();
        using (var writer = new DataWriter(stream.GetOutputStreamAt(0)))
        {
            writer.WriteBytes(bytes);
            await writer.StoreAsync();
        }
        stream.Seek(0);
        var image = new BitmapImage { DecodePixelWidth = 160 };
        await image.SetSourceAsync(stream);
        return image;
    }
}
