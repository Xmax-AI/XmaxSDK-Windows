//
//  CameraSelectionStore.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.IO;
using System.Security;
using Microsoft.Win32;

namespace XLab.Shared.Services;

/// <summary>
/// Remembers the current user's camera selection in the Windows registry.
/// </summary>
internal static class CameraSelectionStore
{
    private const string KeyPath = @"Software\XMAX.AI\XLabWpf";

    /// <summary>
    /// Reads the last selected camera identifier.
    /// </summary>
    /// <returns>The saved identifier, or null if the selection is unavailable.</returns>
    internal static string? Load()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(KeyPath);
            return key?.GetValue("CameraId") as string;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or SecurityException)
        {
            return null;
        }
    }

    /// <summary>
    /// Updates the saved camera selection when the registry is writable.
    /// </summary>
    /// <param name="id">The selected device identifier, or null to clear it.</param>
    internal static void Save(
        string? id
    )
    {
        try
        {
            using var key = Registry.CurrentUser.CreateSubKey(KeyPath);
            if (id is null)
                key.DeleteValue(
                    "CameraId",
                    false
                );
            else
                key.SetValue(
                    "CameraId",
                    id
                );
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or SecurityException)
        {
        }
    }
}
