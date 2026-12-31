# Embeds a Windows .ico file into a PE executable as RT_GROUP_ICON #1 (IDI_APPLICATION).
param(
    [Parameter(Mandatory = $true)]
    [string]$Exe,
    [Parameter(Mandatory = $true)]
    [string]$Icon
)

$ErrorActionPreference = 'Stop'

$exePath = (Resolve-Path -LiteralPath $Exe).Path
$iconPath = (Resolve-Path -LiteralPath $Icon).Path

$code = @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;

public static class Win32IconEmbedder {
    private static readonly IntPtr RT_ICON = new IntPtr(3);
    private static readonly IntPtr RT_GROUP_ICON = new IntPtr(14);
    private const ushort LANG_EN_US = 0x0409;

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr BeginUpdateResourceW(string pFileName, [MarshalAs(UnmanagedType.Bool)] bool bDeleteExistingResources);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool UpdateResourceW(IntPtr hUpdate, IntPtr lpType, IntPtr lpName, ushort wLanguage, byte[] lpData, uint cb);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EndUpdateResourceW(IntPtr hUpdate, [MarshalAs(UnmanagedType.Bool)] bool fDiscard);

    private static bool IsTransientLock(int err) {
        return err == 5 || err == 32 || err == 110;
    }

    public static void Embed(string exePath, string iconPath) {
        byte[] ico = File.ReadAllBytes(iconPath);
        if (ico.Length < 6) {
            throw new InvalidDataException("Icon file is too small.");
        }
        ushort reserved = BitConverter.ToUInt16(ico, 0);
        ushort type = BitConverter.ToUInt16(ico, 2);
        ushort count = BitConverter.ToUInt16(ico, 4);
        if (reserved != 0 || type != 1 || count == 0) {
            throw new InvalidDataException("Not a valid Windows .ico file.");
        }
        if (ico.Length < 6 + count * 16) {
            throw new InvalidDataException("Truncated .ico directory.");
        }

        byte[][] blobs = new byte[count][];
        byte[] group = new byte[6 + count * 14];
        group[0] = 0; group[1] = 0;
        group[2] = 1; group[3] = 0;
        group[4] = (byte)(count & 0xFF);
        group[5] = (byte)((count >> 8) & 0xFF);

        for (int i = 0; i < count; i++) {
            int entryOff = 6 + i * 16;
            byte width = ico[entryOff + 0];
            byte height = ico[entryOff + 1];
            byte colorCount = ico[entryOff + 2];
            ushort planes = BitConverter.ToUInt16(ico, entryOff + 4);
            ushort bitCount = BitConverter.ToUInt16(ico, entryOff + 6);
            uint bytesInRes = BitConverter.ToUInt32(ico, entryOff + 8);
            uint imageOffset = BitConverter.ToUInt32(ico, entryOff + 12);

            if (bytesInRes == 0 || (long)imageOffset + (long)bytesInRes > ico.Length) {
                throw new InvalidDataException("Invalid icon image bounds at entry " + i);
            }

            blobs[i] = new byte[bytesInRes];
            Buffer.BlockCopy(ico, (int)imageOffset, blobs[i], 0, (int)bytesInRes);

            ushort iconId = (ushort)(i + 1);
            int grpOff = 6 + i * 14;
            ushort safePlanes = planes == 0 ? (ushort)1 : planes;
            ushort safeBpp = bitCount == 0 ? (ushort)32 : bitCount;
            group[grpOff + 0] = width;
            group[grpOff + 1] = height;
            group[grpOff + 2] = colorCount;
            group[grpOff + 3] = 0;
            group[grpOff + 4] = (byte)(safePlanes & 0xFF);
            group[grpOff + 5] = (byte)((safePlanes >> 8) & 0xFF);
            group[grpOff + 6] = (byte)(safeBpp & 0xFF);
            group[grpOff + 7] = (byte)((safeBpp >> 8) & 0xFF);
            byte[] sizeBytes = BitConverter.GetBytes(bytesInRes);
            Buffer.BlockCopy(sizeBytes, 0, group, grpOff + 8, 4);
            group[grpOff + 12] = (byte)(iconId & 0xFF);
            group[grpOff + 13] = (byte)((iconId >> 8) & 0xFF);
        }

        // Retry briefly on transient Defender/Explorer file locks (ERROR_ACCESS_DENIED / SHARING_VIOLATION).
        const int maxAttempts = 8;
        for (int attempt = 1; attempt <= maxAttempts; attempt++) {
            IntPtr hUpdate = BeginUpdateResourceW(exePath, false);
            if (hUpdate == IntPtr.Zero) {
                int err = Marshal.GetLastWin32Error();
                if (attempt < maxAttempts && IsTransientLock(err)) {
                    Thread.Sleep(250 * attempt);
                    continue;
                }
                throw new InvalidOperationException("BeginUpdateResourceW failed with Win32 error " + err);
            }

            bool discard = true;
            try {
                for (int i = 0; i < count; i++) {
                    ushort iconId = (ushort)(i + 1);
                    if (!UpdateResourceW(hUpdate, RT_ICON, new IntPtr(iconId), LANG_EN_US, blobs[i], (uint)blobs[i].Length)) {
                        throw new InvalidOperationException("UpdateResourceW(RT_ICON) failed with Win32 error " + Marshal.GetLastWin32Error());
                    }
                }
                if (!UpdateResourceW(hUpdate, RT_GROUP_ICON, new IntPtr(1), LANG_EN_US, group, (uint)group.Length)) {
                    throw new InvalidOperationException("UpdateResourceW(RT_GROUP_ICON) failed with Win32 error " + Marshal.GetLastWin32Error());
                }
                discard = false;
            } finally {
                if (!EndUpdateResourceW(hUpdate, discard) && !discard) {
                    int err = Marshal.GetLastWin32Error();
                    if (attempt < maxAttempts && IsTransientLock(err)) {
                        hUpdate = IntPtr.Zero;
                    } else {
                        throw new InvalidOperationException("EndUpdateResourceW failed with Win32 error " + err);
                    }
                }
            }
            if (hUpdate != IntPtr.Zero) {
                return;
            }
            Thread.Sleep(250 * attempt);
        }
    }
}
'@

if (-not ('Win32IconEmbedder' -as [type])) {
    Add-Type -TypeDefinition $code -Language CSharp
}

[Win32IconEmbedder]::Embed($exePath, $iconPath)
Write-Host "Embedded icon $iconPath into $exePath"
