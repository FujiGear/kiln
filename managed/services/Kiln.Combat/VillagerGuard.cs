// SPDX-License-Identifier: MIT
// The native kiln.combat.villagers table (native/core/abi/services/kiln_villager_guard.h, since 0.2.0-dev.31.34): the death guard
// of villagers with a combat body. Kiln's own: villager combat (Kiln.Creatures) sets the owning mods' orders through it and reads
// the downings; mods use VillagerCombat. Field order and types must match the header.
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>kiln.combat's villager guard: a villager with a combat body never dies (a lethal hit leaves 1 health and downs him),
/// is not hit while a civilian (the default) or downed, and never hits the players' side. Internal: VillagerCombat's.</summary>
internal static unsafe class VillagerGuard
{
    public const string Name = "kiln.combat.villagers";
    public const uint Version = 1;
    public const uint Civilian = 0, Fighting = 1, Downed = 2;  // KILN_VILLAGER_*
    public const uint Targetable = 1;                         // KILN_VILLAGER_TARGETABLE
    public const int Ok = 0, ErrInvalidArgument = 1, ErrNotFound = 2, ErrUnavailable = 3, ErrWrongThread = 4, ErrBufferTooSmall = 5;

    /// <summary>KilnVillagerDowned (32 bytes).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct Downing
    {
        public uint Entity, Attacker;
        public int HealthBefore, Damage, HealthAfter;
        public uint Reserved;
        public ulong Step;
    }

    /// <summary>KilnVillagerGuardStatus (264 bytes).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size, On, Armed, Backstop, Records, Reserved;
        public ulong DroppedOn, DroppedBy, Clamped, Floors, Backstops, DownedLost;
        public fixed byte Detail[192];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<uint, uint, uint, int> SetMode;
        public delegate* unmanaged[Cdecl]<uint, uint*, uint> Mode;
        public delegate* unmanaged[Cdecl]<Downing*, uint, uint> ReadDowned;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
    }

    private static Table* _t;

    /// <summary>The table, or null without it (an older kiln-combat.dll, or none).</summary>
    public static Table* T => _t != null ? _t : _t = Services.Get<Table>(Name, Version);

    /// <summary>The native status, or null without the table.</summary>
    public static Status? Read()
    {
        var t = T;
        if (t == null || t->GetStatus == null) return null;
        var s = new Status { Size = (uint)sizeof(Status) };
        return t->GetStatus(&s) == Ok ? s : null;
    }

    /// <summary>The guard runs in this start: its hooks are in and kiln.content made villager combat bodies.</summary>
    public static bool Armed => Read() is { On: not 0, Armed: not 0 };

    /// <summary>Why the guard does not run here; empty when it does.</summary>
    public static string Why()
    {
        if (T == null) return "kiln.combat.villagers is not loaded (an older kiln-combat.dll, or none)";
        if (Read() is not { } s) return "kiln.combat.villagers gave no status";
        if (s.On == 0) return "the villager death guard is off: " + Detail(s);
        return s.Armed == 0 ? "no villager combat bodies in this start" : "";
    }

    public static string Detail(Status s)
    {
        var p = s.Detail;
        var n = 0;
        while (n < 192 && p[n] != 0) n++;
        return System.Text.Encoding.UTF8.GetString(p, n);
    }

    /// <summary>His mode and flags, the owning mod's order (tick thread). The native result (<see cref="Ok"/> or an error).</summary>
    public static int SetMode(EntityId villager, uint mode, bool targetable)
    {
        var t = T;
        if (t == null || t->SetMode == null) return ErrUnavailable;
        return t->SetMode(villager.Value, mode, targetable ? Targetable : 0);
    }

    /// <summary>His mode now (<see cref="Civilian"/> without a record) and whether he is targetable.</summary>
    public static (uint Mode, bool Targetable) ModeOf(EntityId villager)
    {
        var t = T;
        if (t == null || t->Mode == null) return (Civilian, false);
        uint flags = 0;
        var m = t->Mode(villager.Value, &flags);
        return (m, (flags & Targetable) != 0);
    }

    /// <summary>The downings since the last read, oldest first (tick thread).</summary>
    public static IReadOnlyList<Downing> ReadDowned()
    {
        var t = T;
        if (t == null || t->ReadDowned == null) return [];
        var list = new List<Downing>();
        var buf = stackalloc Downing[64];
        uint n;
        do
        {
            n = t->ReadDowned(buf, 64);
            for (var i = 0; i < n; i++) list.Add(buf[i]);
        } while (n == 64);
        return list;
    }
}
