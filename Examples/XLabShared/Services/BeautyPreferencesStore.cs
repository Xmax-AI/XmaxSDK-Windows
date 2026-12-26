//
//  BeautyPreferencesStore.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.IO;
using System.Text.Json;
using Xmax.SDK;

namespace XLab.Shared.Services;

/// <summary>
/// Captures the beauty toggle and its saved effect settings.
/// </summary>
/// <param name="Enabled">Whether the effect is enabled.</param>
/// <param name="Options">The effect parameters restored with the toggle.</param>
internal sealed record BeautyPreferences(
    bool Enabled,
    RealtimeVideoBeautyOptions Options
)
{
    /// <summary>
    /// Gets the initial settings used when no valid preferences are available.
    /// </summary>
    internal static BeautyPreferences Default => new(
        true,
        new()
    );
}

/// <summary>
/// Persists the beauty controls for the current application.
/// </summary>
/// <param name="path">An optional settings file path that overrides the per-app location.</param>
internal sealed class BeautyPreferencesStore(
    string? path = null
)
{
    private readonly string path = path ?? Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "XMAX.AI",
        System.Reflection.Assembly.GetEntryAssembly()?.GetName().Name ?? "XLab",
        "beauty.json"
    );

    /// <summary>
    /// Reads and validates the saved beauty settings.
    /// </summary>
    /// <returns>The restored settings, or the defaults if the file is missing or invalid.</returns>
    internal BeautyPreferences Load()
    {
        try
        {
            var value = JsonSerializer.Deserialize<BeautyPreferences>(File.ReadAllText(path));
            if (value?.Options is null)
                return BeautyPreferences.Default;
            value.Options.Validate();
            return value;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException or XmaxException)
        {
            return BeautyPreferences.Default;
        }
    }

    /// <summary>
    /// Replaces the preferences file using a temporary file in the same directory.
    /// </summary>
    /// <param name="value">The beauty toggle and effect settings to persist.</param>
    internal void Save(
        BeautyPreferences value
    )
    {
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(
                temporary,
                JsonSerializer.Serialize(value)
            );
            File.Move(
                temporary,
                path,
                true
            );
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
        finally
        {
            try
            {
                if (File.Exists(temporary))
                    File.Delete(temporary);
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            {
            }
        }
    }
}
