// SPDX-License-Identifier: MIT
// Altar classes' Uncounted and Hidden parts (since 0.2.0-dev.32.16) and the sweep that drops a class with its altar.
// Uncounted: kiln.rules.base_count (native/services/rules/base_count.cpp, kiln_base_count.h) takes the named altars back
// off the game's own altar count, at most `room` = the game's base structures (16) - the altar limit at the world's Flame
// level, so a world never holds more than those 16; a class that would pass the room is refused. Hidden: Kiln.Network's
// NetEntityHolds holds the altar (and its child entities: its no-build zone) back from every player's game except the
// host's and the exempt players'. Entity ids are reused: a class goes when kiln.saves no longer finds its altar (it checks
// the kept altar's template and spawn every second), or, for a class kept for the session only, when the id no longer
// names a Flame Altar. docs/kiln/services/rule-zones.md "Altar classes"; the game's side in docs/re/build.md section 14.
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>kiln.rules.base_count now: the part of KilnBaseCountState the rules read.</summary>
/// <param name="State">KILN_BASE_COUNT_*: <see cref="Off"/>, <see cref="Idle"/>, <see cref="Pending"/>, <see cref="Active"/>,
/// <see cref="Stopped"/>.</param>
/// <param name="Limit">The game's altar limit at the world's Flame level; -1 when it cannot be read.</param>
/// <param name="Hard">The game's base structures (16); -1 when unknown.</param>
/// <param name="Room">Altars that may be left out: max(0, Hard - Limit); 0 when either is unknown.</param>
/// <param name="Detail">Why it does not work, in words; empty when it does.</param>
/// <param name="LeftOut">Altars the stage took off the count in its last step (0 before one).</param>
internal sealed record AltarBaseCount(uint State, int Limit, int Hard, int Room, string Detail, int LeftOut = 0)
{
    internal const uint Off = 0, Idle = 1, Pending = 2, Active = 3, Stopped = 4;  // KILN_BASE_COUNT_*. kiln-game-value: not a game value: Kiln's own C ABI states (kiln_base_count.h)

    /// <summary>It leaves named altars out (now, or from the server world's next Pre).</summary>
    internal bool Works => State is Idle or Pending or Active;
}

internal static partial class AltarClassRows
{
    /// <summary>The sigdb feature of the game's altar count (kiln.rules.base_count).</summary>
    internal const string BaseCountFeature = "rules.base_count";

    /// <summary>rules.altar_classes.uncounted rests on these rows (and kiln.rules.base_count's state).</summary>
    internal static readonly string[] UncountedInputs = [AltarClasses.Capability, BaseCountFeature];

    /// <summary>rules.altar_classes.hidden rests on these rows.</summary>
    internal static readonly string[] HiddenInputs = [AltarClasses.Capability, NetEntityHolds.Capability];

    internal static RuleZoneRow Uncounted(RuleZoneRow classes, Func<string, Capability> row, AltarBaseCount? native)
    {
        if (classes.State != CapabilityState.Available) return Needs(classes);
        if (RuleZoneRows.Off([BaseCountFeature], row) is { } off) return off;
        if (native is null)
            return new(CapabilityState.Unavailable, CapabilityReason.ServiceOlder,
                "kiln-rules has no kiln.rules.base_count here (a Kiln older than 0.2.0-dev.32.16)");
        if (native.Works) return new(CapabilityState.Available, CapabilityReason.None, "");
        var text = native.Detail.Length > 0 ? native.Detail : "kiln.rules.base_count cannot leave an altar out of the count here";
        return new(CapabilityState.Unavailable, native.State == AltarBaseCount.Stopped ? CapabilityReason.Faulted : CapabilityReason.SymbolMissing, text);
    }

    internal static RuleZoneRow Hidden(RuleZoneRow classes, Func<string, Capability> row) =>
        classes.State != CapabilityState.Available ? Needs(classes)
        : RuleZoneRows.Off([NetEntityHolds.Capability], row) ?? new(CapabilityState.Available, CapabilityReason.None, "");

    // A part on top of the classes' row: off with them.
    private static RuleZoneRow Needs(RuleZoneRow classes) => classes with { Text = $"needs {AltarClasses.Capability}: {classes.Text}" };
}

internal partial interface IAltarClassGame
{
    /// <summary>kiln.rules.base_count now; null when its table is not here.</summary>
    AltarBaseCount? BaseCount();

    /// <summary>The live altars kiln.saves keeps a class with (it drops one once its altar is destroyed or its id names
    /// another spawn); null when kiln.saves cannot tell now.</summary>
    IReadOnlyCollection<EntityId>? KeptAltars();
}

internal sealed partial class AltarClassCore
{
    /// <summary>Why <paramref name="altar"/> cannot be left out of the count now (no room under the game's base
    /// structures), or null.</summary>
    private string? NoRoom(EntityId altar) => RoomFor(altar) is { Room: <= 0 } r ? r.Reason : null;

    /// <summary>AltarClasses.Room: how many more altars may be marked Uncounted now, or why none may (the part's row
    /// first, as <see cref="Set"/> checks it).</summary>
    public AltarRoom Room() => Off(AltarClasses.UncountedCapability) is { } off ? AltarRoom.Unavailable(off) : RoomFor(EntityId.None);

    // The room under the game's base structures, the place of `except` (an altar being set again) left to it.
    private AltarRoom RoomFor(EntityId except)
    {
        if (game.BaseCount() is not { } n) return AltarRoom.Unavailable("kiln.rules.base_count is not here");
        var used = _altars.Count(a => a.Key != except && a.Value.Class.Uncounted && Loaded(a.Value.Owner));
        var leftOut = Math.Max(0, n.LeftOut);
        if (n.Limit < 0 || n.Hard <= 0)
            return AltarRoom.Unavailable("the game's altar limit cannot be read now") with { Limit = n.Limit, Hard = n.Hard, Used = used, LeftOut = leftOut };
        var room = Math.Max(0, n.Room - used);
        var reason = room > 0 ? null
            : n.Room <= 0 ? $"the altar limit ({n.Limit}) at the world's Flame level already reaches the game's {n.Hard} base structures: " +
                            "an altar left out of the count could let the world pass them"
            : $"{used} altars are left out already: at the altar limit {n.Limit}, the game's {n.Hard} base structures leave room for {n.Room}";
        return new AltarRoom
        {
            Available = true, Room = room, Total = Math.Max(0, n.Room), Used = used, LeftOut = leftOut, Limit = n.Limit, Hard = n.Hard,
            Reason = reason,
        };
    }

    /// <summary>The altars to leave out of the count: Uncounted classes whose mod is loaded, in id order.</summary>
    public IReadOnlyList<EntityId> UncountedAltars() =>
        _altars.Where(a => a.Value.Class.Uncounted && Loaded(a.Value.Owner)).Select(a => a.Key).OrderBy(e => e.Value).ToList();

    /// <summary>The altars to hold back, each with the players who see it: Hidden classes whose mod is loaded; the players
    /// of <paramref name="players"/> the class exempts (the host's own game is never held from).</summary>
    public IReadOnlyDictionary<EntityId, EntityId[]> HiddenAltars(IReadOnlyList<RulePlayer> players)
    {
        var holds = new SortedDictionary<EntityId, EntityId[]>(Comparer<EntityId>.Create((a, b) => a.Value.CompareTo(b.Value)));
        foreach (var (altar, a) in _altars)
        {
            if (!a.Class.Hidden || !Loaded(a.Owner)) continue;
            var x = a.Class.Exempt;
            var named = x.Groups.Count > 0 || x.Permission is not null || x.Admins;
            holds[altar] = players
                .Where(p => !p.Host && ((p.SteamId != 0 && x.SteamIds.Contains(p.SteamId)) || (named && game.Exempt(p, x))))
                .Select(p => p.Entity).OrderBy(e => e.Value).ToArray();
        }
        return holds;
    }

    /// <summary>Drops the classes whose altar is gone (entity ids are reused): any class once its id names no Flame Altar,
    /// a kept class also once kiln.saves no longer finds its altar (a new Flame Altar with the old id). kiln.saves' own data
    /// is left to it. Returns the altars dropped.</summary>
    public IReadOnlyList<EntityId> Sweep()
    {
        if (_altars.Count == 0) return [];
        var live = game.KeptAltars();
        List<EntityId>? gone = null;
        foreach (var (altar, a) in _altars)
        {
            // an id that names no Flame Altar now is gone for any class (kiln.saves' own check may come a second later)
            var dropped = game.IsAltar(altar) == false || (a.Kept && live is not null && !live.Contains(altar));
            if (dropped) (gone ??= []).Add(altar);
        }
        if (gone is null) return [];
        foreach (var altar in gone) _altars.Remove(altar);
        return gone;
    }
}

/// <summary>The parts in the game: the rows' inputs, the sweep, and what kiln.rules.base_count and NetEntityHolds are
/// told (about once a second, on the tick thread of a server world).</summary>
internal static unsafe class AltarClassParts
{
    private const int Every = 24;  // service steps: about once a second
    private static IDisposable? _tick;
    private static AltarBaseCount? _baseCount;  // last read on the tick thread (its state() reads the game)
    private static EntityId[] _uncounted = [];
    private static readonly Dictionary<EntityId, EntityId[]> Held = new();
    private static readonly HashSet<string> Said = new(StringComparer.Ordinal);
    private static bool _hooked;

    /// <summary>The two part rows from the classes' row (AltarClassRuntime.Report); lowers rules.base_count where its
    /// service cannot serve it.</summary>
    internal static (RuleZoneRow Uncounted, RuleZoneRow Hidden) Rows(RuleZoneRow classes)
    {
        var count = BaseCount();
        if (BaseCountNative.T == null) ServiceCaps.LowerFeatures(BaseCountNative.Service, AltarClassRows.BaseCountFeature);
        else if (count is { State: AltarBaseCount.Off })
            ServiceCaps.LowerOff(AltarClassRows.BaseCountFeature, CapabilityReason.SymbolMissing, count.Detail);
        _ = NetEntityHolds.Available;  // Kiln.Network's row net.entity_hold reported
        return (AltarClassRows.Uncounted(classes, Capabilities.Get, count), AltarClassRows.Hidden(classes, Capabilities.Get));
    }

    /// <summary>kiln.rules.base_count now: read on the tick thread, else as last read there. Before the first read its
    /// table alone says it works (its state is read within a second of the first service step).</summary>
    internal static AltarBaseCount? BaseCount()
    {
        var t = BaseCountNative.T;
        if (t == null) return null;
        if (!Game.IsTickThread) return Volatile.Read(ref _baseCount) ?? new AltarBaseCount(AltarBaseCount.Idle, -1, -1, 0, "");
        var s = new BaseCountNative.State { Size = (uint)sizeof(BaseCountNative.State) };
        if (t->StateFn(&s) != 0) return Volatile.Read(ref _baseCount) ?? new AltarBaseCount(AltarBaseCount.Idle, -1, -1, 0, "");
        var read = new AltarBaseCount(s.Status, s.Limit, s.Hard, s.Room, Marshal.PtrToStringUTF8((nint)s.Detail) ?? "", s.LeftOut);
        Volatile.Write(ref _baseCount, read);
        return read;
    }

    /// <summary>AltarClassRuntime.Boot: the step that sweeps and tells the services.</summary>
    internal static void Start() =>
        _tick ??= ServiceTick.Add("kiln altar class parts", static (in TickInfo t) =>
        {
            if (t.Step % Every == 7) Step();
        });

    /// <summary>AltarClasses.Set: a Hidden or Uncounted class takes at once, not at the next second's step (a player
    /// near a new altar would get it before the hold).</summary>
    internal static void Now() => Step();

    private static void Step()
    {
        if (AltarClassRuntime.Core is not { } core || RuleZoneRuntime.Side() != RuleZoneSide.Server) return;
        try
        {
            Hook();
            foreach (var altar in core.Sweep())
                RulesRuntime.Log(LogLevel.Info, $"altar classes: altar {altar} is gone: its class is dropped");
            PushUncounted(core.UncountedAltars());
            if (core.HiddenAltars([]).Count > 0 || Held.Count > 0) PushHidden(core.HiddenAltars(RuleZoneRuntime.PlayersNow()));
        }
        catch (Exception e)
        {
            Say("step", $"altar classes: {e.GetType().Name}: {e.Message}");
        }
    }

    private static void Hook()
    {
        if (_hooked) return;
        _hooked = true;
        // the world's ids mean nothing in the next one; kiln.rules.base_count and kiln.net let theirs go at the stop
        RuleZoneRuntime.Neutral(() => Events.On<ServerStoppingEvent>(static _ =>
        {
            _uncounted = [];
            Held.Clear();
        }, EventPriority.Monitor));
    }

    private static void PushUncounted(IReadOnlyList<EntityId> want)
    {
        var t = BaseCountNative.T;
        if (t == null || want.SequenceEqual(_uncounted)) return;
        var n = Math.Min(want.Count, BaseCountNative.Max);
        var ids = stackalloc uint[Math.Max(1, n)];
        for (var i = 0; i < n; i++) ids[i] = want[i].Value;
        var rc = t->SetFn(ids, (uint)n);
        if (rc != 0)
        {
            Say("set", $"altar classes: kiln.rules.base_count refused the uncounted altars ({rc}): they count as before");
            return;
        }
        _uncounted = [.. want];
        Said.Remove("set");
    }

    private static void PushHidden(IReadOnlyDictionary<EntityId, EntityId[]> want)
    {
        if (!NetEntityHolds.Available)
        {
            Held.Clear();
            return;
        }
        RuleZoneRuntime.Neutral(() =>
        {
            foreach (var altar in Held.Keys.Where(a => !want.ContainsKey(a)).ToList())
            {
                NetEntityHolds.Release(altar);
                Held.Remove(altar);
            }
            foreach (var (altar, seen) in want)
            {
                if (Held.TryGetValue(altar, out var had) && had.SequenceEqual(seen)) continue;
                var r = NetEntityHolds.Hold(altar, seen);
                if (!r.Ok)
                {
                    Say("hold " + altar, $"altar classes: altar {altar} is not hidden: {r.Reason}");
                    continue;
                }
                Held[altar] = seen;
                Said.Remove("hold " + altar);
            }
        });
    }

    private static void Say(string key, string text)
    {
        if (Said.Add(key)) RulesRuntime.Log(LogLevel.Warn, text);
    }
}

/// <summary>kiln.rules.base_count (native/core/abi/services/kiln_base_count.h).</summary>
internal static unsafe class BaseCountNative
{
    public const string Service = "kiln.rules.base_count";
    public const int Max = 64;  // KILN_BASE_COUNT_MAX. kiln-game-value: not a game value: Kiln's own C ABI bound

    [StructLayout(LayoutKind.Sequential)]
    internal struct State  // KilnBaseCountState, 208 bytes
    {
        public uint Size, Status;
        public int Limit, Hard, Room, Counted, LeftOut;
        public uint Named;
        public ulong Steps, Skipped;
        public fixed byte Detail[160];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<uint*, uint, int> SetFn;
        public delegate* unmanaged[Cdecl]<State*, int> StateFn;
    }

    private static Table* _t;

    internal static Table* T => _t != null ? _t : (_t = Services.Get<Table>(Service, 1));
}
