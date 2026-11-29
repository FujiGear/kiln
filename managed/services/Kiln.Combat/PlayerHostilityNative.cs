// SPDX-License-Identifier: MIT
// The native kiln.combat.hostility table (native/core/abi/services/kiln_combat_hostility.h). Field order and types must match.
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class HostilityNative
{
    public const string Name = "kiln.combat.hostility";
    public const uint Version = 1;
    public const int Ok = 0, ErrInvalidArgument = 1, ErrUnavailable = 3, ErrWrongThread = 4, ErrBufferTooSmall = 5;
    public const int NativeCount = 5;

    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size;
        public byte Natives, Masks, AreaQueries, Attached;
        public uint HostilePairs, Grouped, Owners, Reserved;
        public ulong HitsMade, Calls;
        public fixed uint AttachState[NativeCount];
        public uint EnemyMask;
        public fixed byte Reason[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct CensusRow
    {
        public uint Native, Program, Site, Calls, Players, Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<ulong, uint, uint, int> SetGroup;
        public delegate* unmanaged[Cdecl]<ulong, uint, uint, byte, int> SetHostile;
        public delegate* unmanaged[Cdecl]<ulong, int> ClearOwner;
        public delegate* unmanaged[Cdecl]<uint, uint, byte> IsHostile;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
        public delegate* unmanaged[Cdecl]<ulong, uint, uint> GroupOf;
        public delegate* unmanaged[Cdecl]<uint, int> Census;
        public delegate* unmanaged[Cdecl]<CensusRow*, uint, uint*, int> CensusRows;
    }

    static HostilityNative()
    {
        if (sizeof(Status) != 320) throw new InvalidOperationException($"Kiln.Combat: hostility status is {sizeof(Status)} bytes, expected 320");
        if (sizeof(CensusRow) != 24) throw new InvalidOperationException("Kiln.Combat: hostility census row is not 24 bytes");
    }

    private static Table* _t;

    /// <summary>The table, or null when kiln.combat.hostility is not there (an older kiln-combat.dll, or none).</summary>
    public static Table* T => _t != null ? _t : _t = Services.Get<Table>(Name, Version);

    public static Status? Read()
    {
        var t = T;
        if (t == null || t->GetStatus == null) return null;
        var s = new Status { Size = (uint)sizeof(Status) };
        return t->GetStatus(&s) == Ok ? s : null;
    }

    public static string Reason(Status s)
    {
        var p = s.Reason;
        var n = 0;
        while (n < 256 && p[n] != 0) n++;
        return System.Text.Encoding.UTF8.GetString(p, n);
    }
}
