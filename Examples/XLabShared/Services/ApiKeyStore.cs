//
//  ApiKeyStore.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace XLab.Shared.Services;

/// <summary>
/// Persists the signed-in user's API key across launches in Windows Credential Manager.
/// </summary>
/// <param name="target">The generic credential target used by this store.</param>
internal sealed class ApiKeyStore(
    string target = "XMAX.AI/XLabWpf/ApiKey"
)
{
    private const uint Generic = 1, LocalMachine = 2;
    private const int NotFound = 1168;

    /// <summary>
    /// Reads the saved API key.
    /// </summary>
    /// <returns>The stored key, or an empty string if the credential does not exist.</returns>
    internal string Load()
    {
        if (!CredRead(
            target,
            Generic,
            0,
            out var pointer
        ))
        {
            int error = Marshal.GetLastWin32Error();
            if (error == NotFound)
                return "";
            throw new Win32Exception(
                error,
                "Could not restore the saved API Key."
            );
        }
        try
        {
            var credential = Marshal.PtrToStructure<Credential>(pointer);
            return Marshal.PtrToStringUni(
                credential.Blob,
                checked((int)credential.BlobSize / 2)
            ) ?? "";
        }
        finally
        {
            CredFree(pointer);
        }
    }

    /// <summary>
    /// Saves an API key or removes the credential for blank input.
    /// </summary>
    /// <param name="key">The key entered in the application.</param>
    internal unsafe void Save(
        string key
    )
    {
        if (string.IsNullOrWhiteSpace(key))
        {
            if (!CredDelete(
                target,
                Generic,
                0
            ))
            {
                int error = Marshal.GetLastWin32Error();
                if (error != NotFound)
                    throw new Win32Exception(
                        error,
                        "Could not remove the saved API Key."
                    );
            }
            return;
        }
        byte[] bytes = Encoding.Unicode.GetBytes(key);
        try
        {
            fixed (byte* blob = bytes)
            {
                var credential = new Credential
                {
                    Type = Generic,
                    TargetName = target,
                    Persist = LocalMachine,
                    UserName = "API Key",
                    BlobSize = checked((uint)bytes.Length),
                    Blob = (IntPtr)blob
                };
                if (!CredWrite(
                    ref credential,
                    0
                ))
                    throw new Win32Exception(
                        Marshal.GetLastWin32Error(),
                        "Could not remember the API Key. Please enter it again next time."
                    );
            }
        }
        finally
        {
            CryptographicOperations.ZeroMemory(bytes);
        }
    }

    /// <summary>
    /// Mirrors the native Windows credential layout for Unicode credential operations.
    /// </summary>
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct Credential
    {
        /// <summary>
        /// The credential flags and type.
        /// </summary>
        internal uint Flags, Type;

        /// <summary>
        /// The credential target and optional comment.
        /// </summary>
        internal string? TargetName, Comment;

        /// <summary>
        /// The native last-write timestamp.
        /// </summary>
        internal System.Runtime.InteropServices.ComTypes.FILETIME LastWritten;

        /// <summary>
        /// The credential payload size in bytes.
        /// </summary>
        internal uint BlobSize;

        /// <summary>
        /// The address of the credential payload.
        /// </summary>
        internal IntPtr Blob;

        /// <summary>
        /// The persistence mode and number of additional attributes.
        /// </summary>
        internal uint Persist, AttributeCount;

        /// <summary>
        /// The pointer to the credential attributes.
        /// </summary>
        internal IntPtr Attributes;

        /// <summary>
        /// The optional alias and account name.
        /// </summary>
        internal string? TargetAlias, UserName;
    }

    /// <summary>
    /// Reads a stored Windows credential.
    /// </summary>
    /// <param name="target">The credential target.</param>
    /// <param name="type">The credential type.</param>
    /// <param name="flags">The reserved flags.</param>
    /// <param name="credential">The returned credential to release with CredFree.</param>
    /// <returns>True if the credential was read.</returns>
    [DllImport(
        "advapi32.dll",
        EntryPoint = "CredReadW",
        CharSet = CharSet.Unicode,
        ExactSpelling = true,
        SetLastError = true
    )]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredRead(
        string target,
        uint type,
        uint flags,
        out IntPtr credential
    );

    /// <summary>
    /// Writes a Windows credential.
    /// </summary>
    /// <param name="credential">The native credential to store.</param>
    /// <param name="flags">The write flags.</param>
    /// <returns>True if the credential was stored.</returns>
    [DllImport(
        "advapi32.dll",
        EntryPoint = "CredWriteW",
        CharSet = CharSet.Unicode,
        ExactSpelling = true,
        SetLastError = true
    )]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredWrite(
        ref Credential credential,
        uint flags
    );

    /// <summary>
    /// Removes a stored Windows credential.
    /// </summary>
    /// <param name="target">The credential target.</param>
    /// <param name="type">The credential type.</param>
    /// <param name="flags">The reserved flags.</param>
    /// <returns>True if the credential was deleted.</returns>
    [DllImport(
        "advapi32.dll",
        EntryPoint = "CredDeleteW",
        CharSet = CharSet.Unicode,
        ExactSpelling = true,
        SetLastError = true
    )]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredDelete(
        string target,
        uint type,
        uint flags
    );

    /// <summary>
    /// Releases the credential buffer returned by CredRead.
    /// </summary>
    /// <param name="credential">The credential pointer to release.</param>
    [DllImport("advapi32.dll", ExactSpelling = true)]
    private static extern void CredFree(
        IntPtr credential
    );
}
