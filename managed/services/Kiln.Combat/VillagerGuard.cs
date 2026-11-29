// SPDX-License-Identifier: MIT
// The native kiln.combat.villagers table (native/core/abi/services/kiln_villager_guard.h, since 0.2.0-dev.31.33): the death guard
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

    /// <summary>kiln.content's row of this start's villager combat bodies.</summary>
    public const string BodyRow = "villagers.combat.body";

    /// <summary>Why no villager can fight here; empty when one can (villagers.combat's first condition). Any thread.</summary>
    public static string Why() => Why(T != null, Read(), Capabilities.Get(BodyRow).State == CapabilityState.Available);

    /// <summary>The rule of <see cref="Why()"/>: <paramref name="table"/> the native table is here, <paramref name="status"/> its status,
    /// <paramref name="bodies"/> kiln.content made bodies in this start. Bodies made and the server world's first Pre not run yet: no
    /// reason (the guard arms there, before any hit). Armed without kiln.decisions' death guard (the backstop: one guard at a time, so
    /// another owner such as dev.32's pets may hold it, or a fault lowered it): no villager fights, because nothing else stops a game
    /// write of his health just before the death program.</summary>
    internal static string Why(bool table, Status? status, bool bodies)
    {
        if (!table) return "kiln.combat.villagers is not loaded (an older kiln-combat.dll, or none)";
        if (status is not { } s) return "kiln.combat.villagers gave no status";
        if (s.On == 0) return "the villager death guard is off: " + Detail(s);
        if (s.Armed == 0) return bodies ? "" : "no villager combat bodies in this start";
        if (s.Backstop != 0) return "";
        var detail = Detail(s);
        return detail.Length > 0 ? detail : "no death backstop (kiln.decisions' native death guard does not hold), so no villager fights";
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
