// SPDX-License-Identifier: MIT
// The blittable mirror of kiln.items.received v1 (native/core/abi/services/kiln_items_received.h, served by kiln-items.dll;
// 0.2.0-dev.32.11): x64 32 bytes, the header at 0, listen at 8, end at 16, status at 24; rows of 72 bytes, the status 216.
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class ReceivedNative
{
    public const string Service = "kiln.items.received";
    public const uint Version = 1;
    public const uint KindUnknown = 0, KindInventory = 1, KindWorld = 2, KindCreated = 3;
    // kiln-game-value: not a game value: Kiln's own ABI flags KILN_RECEIVED_* (kiln_items_received.h)
    public const uint FlagPickup = 0x1, FlagByKiln = 0x2, FlagGear = 0x4, FlagLevel = 0x8;

    [StructLayout(LayoutKind.Sequential)]
    public struct Row
    {
        public uint Player, Item, Count, Kind;
        public ulong Slot;
        public uint Pide, Stamp, Source, Flags;
        public ushort Level;
        public byte Rarity, Reserved0;
        public uint Reserved1;
        public ulong Owner, Ticket, Step;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size;
        public byte Available, Hooked;
        public ushort Reserved;
        public uint Listeners, Reserved2;
        public ulong Commits, Rows, Dropped, Truncated, Faults;
        public fixed byte Detail[160];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<ulong, delegate* unmanaged[Cdecl]<Row*, uint, void*, void>, void*, ulong*, int> Listen;
        public delegate* unmanaged[Cdecl]<ulong, int> End;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
    }

    private static Table* _table;
    private static Table* _forTests;
    private static bool _testSeam;
    private static readonly object Lock = new();

    /// <summary>The table, or null when kiln-items.dll does not serve it (an older one, the test kit). Looked up until found;
    /// a table smaller than v1's is no table.</summary>
    public static Table* T
    {
        get
        {
            if (_testSeam) return _forTests;
            if (_table != null) return _table;
            lock (Lock)
            {
                if (_table != null) return _table;
                var t = Services.Get<Table>(Service, Version);
                return _table = t != null && t->Header.Size >= (uint)sizeof(Table) && t->Listen != null && t->End != null &&
                                t->GetStatus != null ? t : null;
            }
        }
    }

    /// <summary>kiln.items.received's status (null: no table, or it refused).</summary>
    public static (bool Available, string Detail)? StatusOf()
    {
        var t = T;
        if (t == null) return null;
        Status s = default;
        s.Size = (uint)sizeof(Status);
        if (t->GetStatus(&s) != ItemsNative.Ok) return null;
        return (s.Available != 0, ItemsNative.Text(s.Detail, 160));
    }

    /// <summary>Tests: answer <paramref name="table"/> instead of the backend's (null: none).</summary>
    internal static void UseForTests(Table* table)
    {
        lock (Lock)
        {
            _forTests = table;
            _testSeam = true;
            _table = null;
        }
    }

    internal static void ResetForTests()
    {
        lock (Lock)
        {
            _forTests = null;
            _testSeam = false;
            _table = null;
        }
    }
}
