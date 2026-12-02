// SPDX-License-Identifier: MIT
// Mirror of kiln.internal.saves.io v1 (native/services/saves/saves_io_internal.h; Kiln-internal, checked with layout_size),
// which kiln.saves hands Kiln.Saves (kiln_saves.h gate_table). saves-io (the patch after 0.2.0-dev.32.11): each job of the
// writer reports how it reached the disk, for the "saves" section of the server world's tick-stats.jsonl (io_stats.h).
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class SavesIoNative
{
    public const string Name = "kiln.internal.saves.io";
    public const uint Version = 1;
    public const uint Staging = 1, Confirmation = 2, Sidecar = 3;
    private const uint Inline = 1, Failed = 2;

    [StructLayout(LayoutKind.Sequential)]
    public struct Sample
    {
        public uint Size, Kind, Flags, Files, Forced, Through;
        public double QueuedMs, WorkMs, WorstMs;
        public fixed byte Worst[48];
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Api
    {
        public ServiceHeader Header;
        public uint LayoutSize, Reserved;
        public delegate* unmanaged[Cdecl]<Sample*, int> Report;
    }

    /// <summary>Looked up at each report (one per job of the writer, a name compare in kiln.saves): nothing to keep in step
    /// with kiln.saves' table.</summary>
    private static Api* Table()
    {
        if (SavesNative.T == null) return null;
        var a = (Api*)SavesNative.GateTable(Name, Version);
        return a != null && a->LayoutSize >= (uint)sizeof(Api) && a->Header.Size >= (uint)sizeof(Api) && a->Report != null ? a : null;
    }

    /// <summary>One job of the writer is done (any thread): nothing when kiln.saves has no such table (an older one, the
    /// test kit's).</summary>
    public static void Report(uint kind, in DiskTime disk, double queuedMs, double workMs, bool inline, bool failed)
    {
        var api = Table();
        if (api == null) return;
        var s = new Sample
        {
            Size = (uint)sizeof(Sample), Kind = kind, Flags = (inline ? Inline : 0) | (failed ? Failed : 0), Files = (uint)disk.Files,
            Forced = (uint)Math.Max(0, disk.Files - disk.Unforced - disk.Through), Through = (uint)disk.Through,
            QueuedMs = queuedMs, WorkMs = workMs, WorstMs = disk.WorstMs,
        };
        var what = disk.WorstWhat ?? "";
        var n = 0;
        for (; n < what.Length && n < 47; n++) s.Worst[n] = what[n] is >= ' ' and < (char)0x7F ? (byte)what[n] : (byte)'?';
        s.Worst[n] = 0;
        api->Report(&s);
    }
}
