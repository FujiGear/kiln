// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>One of Kiln.Admin's protection zones in the game (a Kiln.Gameplay <see cref="ZoneHandle"/>; tests use a
/// fake).</summary>
internal interface IAdminZone : IDisposable
{
    uint Id { get; }
    bool Active { get; }
    void Update(ProtectionZone zone);
}

/// <summary>Protection zones from the dashboard (kiln.gameplay). Zones are kept in kiln/data/kiln-admin/zones.json and
/// re-added when Kiln.Admin loads, so they survive restarts and reloads. Since 0.2.0-dev.31.33 a zone may also say what
/// it means for PvP (<c>pvp: "safe" | "arena"</c>, Ops.Pvp.cs), which hosts its interact/loot/transfer denies cover
/// (<c>kinds</c>), and follow a base's box (<c>base</c>: an altar id; Ops.Bases.cs moves it when the base changes). Since
/// 0.2.0-dev.32.3 a zone of its own is a sphere (<c>shape: "sphere"</c>, centre and radius) or a box (<c>shape: "box"</c>,
/// centre and <c>size</c>: the full length of each side), axis-aligned like a base's box.</summary>
internal static partial class Ops
{
    /// <summary>A zone as zones.json keeps it. X/Y/Z/Radius are the zone's centre and reach now: for a base zone the
    /// centre of the base's box and the half diagonal of its floor, updated when the base changes, so B3's raids
    /// (<see cref="RaidTargetOf"/>) always aim at where the base is; for a box of its own (<see cref="Size"/>) its centre
    /// and the half diagonal of its floor.</summary>
    private sealed record SavedZone(string Name, double X, double Y, double Z, double Radius, string[] Deny, ulong[] Owners,
        bool AllowAdmins)
    {
        /// <summary>The hosts the interact, loot and transfer denies cover; null = all.</summary>
        public string[]? Kinds { get; init; }
        /// <summary>"safe" (no PvP inside), "arena" (PvP inside in arena mode), or null.</summary>
        public string? Pvp { get; init; }
        /// <summary>The altar id of the base whose box this zone follows, or null for a sphere.</summary>
        public string? Base { get; init; }
        /// <summary>A base zone's box as last seen ([x, y, z]); for a box of its own, its corners (centre ± Size / 2,
        /// written so that an older Kiln.Admin keeps the zone on the same box); null for a sphere.</summary>
        public double[]? Min { get; init; }
        public double[]? Max { get; init; }
        /// <summary>A box of its own: the full length of each side in metres ([x, y, z], each 1 to 4000) around X/Y/Z;
        /// null for a sphere and a base zone (since 0.2.0-dev.32.3; written only for boxes, so a file without boxes is
        /// written as an older Kiln.Admin writes it, and an older Kiln.Admin skips the field).</summary>
        public double[]? Size { get; init; }
        /// <summary>Heals players inside by this percent of their maximum health every 2 s (1-25), or null (since
        /// 0.2.0-dev.32.1, Ops.ZoneEffects.cs; an older Kiln.Admin skips the field).</summary>
        public double? Heal { get; init; }
        /// <summary>Enemies leave players inside alone (Combat.Shelter; Ops.ZoneEffects.cs).</summary>
        public bool Calm { get; init; }
    }

    private static readonly Dictionary<string, (SavedZone Saved, IAdminZone Handle)> AdminZones = new(StringComparer.OrdinalIgnoreCase);
    private static string ZonesFile => Path.Combine(DataDirectory, "zones.json");

    /// <summary>Makes a zone in the game (tests replace it).</summary>
    internal static Func<ProtectionZone, IAdminZone> ZoneFactory { get; set; } = z => new GameZone(Gameplay.Protect(z));

    /// <summary>The box of the base that holds this altar id now, or null (set by Ops.Bases.cs once Kiln.Bases is up).</summary>
    internal static Func<string, (WorldPosition Min, WorldPosition Max)?> BaseBoxOfAltar { get; set; } = _ => null;

    /// <summary>The zone actions an admin can name (GameplayActions' names: the numbers and "All" are not accepted).</summary>
    internal static readonly string[] ZoneActionNames = ["build", "break", "terraform", "interact", "loot", "craft", "spawn", "transfer", "altar", "station"];

    /// <summary>The zone shapes zones_add takes (gameplay_status <c>zoneShapes</c>; since 0.2.0-dev.32.3).</summary>
    internal static readonly string[] ZoneShapeNames = ["sphere", "box"];

    /// <summary>The length of a box zone's side, in metres (a sphere's radius is 1 to 2000).</summary>
    internal const double ZoneSideMin = 1, ZoneSideMax = 4000;

    /// <summary>The host kinds an admin can name (InteractionKinds).</summary>
    internal static readonly string[] ZoneKindNames = ["container", "door", "station", "altar", "bed", "switch", "portal", "npc", "creature", "other"];

    private sealed class GameZone(ZoneHandle h) : IAdminZone
    {
        public uint Id => h.Id;
        public bool Active => h.Active;
        public void Update(ProtectionZone zone) => h.Update(zone);
        public void Dispose() => h.Dispose();
    }

    static partial void RegisterGameplay(Bridge bridge, Logger log)
    {
        if (!Gameplay.Available) return;
        LoadZones(log);
        StartZoneEffects();
        bridge.Register("gameplay_status", _ => GameplayState());
        bridge.Register("zones_list", _ => ZonesJson());
        // {name, x, y, z, radius, deny?: [build, break, terraform, interact, loot, craft, spawn, transfer, altar, station], owners?: [steamId],
        //  allowAdmins?, kinds?: [container, door, ...], pvp?: "safe" | "arena" | null, base?: altar id (x/y/z/radius then optional),
        //  heal?: 1-25 | null, calm?: bool, shape?: "sphere" | "box" | null, size?: {x, y, z} (a box: each side 1-4000 m)}
        bridge.Register("zones_add", req => ZonesAdd(req, log));
        bridge.Register("zones_remove", req => ZonesRemove(req, log));
    }

    internal static JsonArray ZonesAdd(JsonObject req, Logger log)
    {
        var name = req["name"]?.GetValue<string>()?.Trim();
        if (string.IsNullOrEmpty(name) || name.Length > 64) throw new AdminError("name required (up to 64 characters)");
        // On a zone that is there already, EVERY key the request leaves out keeps what the zone had (null clears): the
        // Kiln Launcher's Zones page and the map's radius edit send only the older fields, and a Kilnwarden preset's
        // switch may send only that switch; none of them may change the rest of the zone (turn a safe zone into a plain
        // one, a base's zone into a sphere, or drop its deny list, owners or admins switch). Before 0.2.0-dev.32.1
        // deny went back to the five defaults, owners to none and allowAdmins to true, and x, y, z and radius had
        // to be sent again.
        var had = AdminZones.TryGetValue(name, out var existing) ? existing.Saved : null;
        bool Kept(string key) => had is not null && !req.ContainsKey(key);
        // deny left out: the zone's own list; a new zone, or null, gets the defaults
        string[] deny = req["deny"] is JsonArray d ? [.. d.Select(n => n?.GetValue<string>() ?? "")]
            : Kept("deny") ? had!.Deny
            : ["build", "break", "terraform", "interact", "loot"];
        var owners = Kept("owners") ? had!.Owners ?? [] : req["owners"] switch
        {
            null => [],
            JsonArray o => [.. o.Select(n => ParseSteamId(n))],
            _ => throw new AdminError("owners must be a list of SteamID64s"),
        };
        if (owners.Length > 64) throw new AdminError("at most 64 owners");
        var allowAdmins = Kept("allowAdmins") ? had!.AllowAdmins : req["allowAdmins"] switch
        {
            null => true,
            JsonValue v when v.TryGetValue<bool>(out var b) => b,
            _ => throw new AdminError("allowAdmins must be true or false"),
        };
        string[]? kinds = Kept("kinds") ? had!.Kinds : req["kinds"] switch
        {
            null => null,
            JsonArray k => [.. k.Select(n => n is JsonValue v && v.TryGetValue<string>(out var s) ? s.Trim().ToLowerInvariant() : "")],
            _ => throw new AdminError("kinds must be a list"),
        };
        var pvp = Kept("pvp") ? had!.Pvp : req["pvp"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<string>(out var s) && s is "safe" or "arena" => s,
            JsonValue v when v.TryGetValue<string>(out var s) && s.Length == 0 => null,
            _ => throw new AdminError("pvp must be \"safe\", \"arena\" or null"),
        };
        var heal = ZoneHealArg(req, had?.Heal, had is not null);
        var calm = ZoneCalmArg(req, had?.Calm ?? false, had is not null);
        // shape left out (or null): the zone keeps its own (a new zone is a sphere); an older client never sends it, so a
        // box stays a box when it saves the zone with the older fields
        var shape = req["shape"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<string>(out var s) && s is "sphere" or "box" => s,
            _ => throw new AdminError("shape must be \"sphere\", \"box\" or null"),
        };
        var keptBase = !req.ContainsKey("base") && had?.Base is not null;
        var altar = keptBase ? had!.Base : req["base"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<string>(out var s) && s.Length == 0 => null,
            JsonValue v when v.TryGetValue<string>(out var s) && Guid.TryParse(s, out var g) && g != Guid.Empty => g.ToString(),
            _ => throw new AdminError("base must be a Flame Altar's id (a GUID)"),
        };
        SavedZone saved;
        if (altar is not null && (shape == "sphere" || req["size"] is not null))
            throw new AdminError($"zone '{name}' follows a base: its shape and size are the base's box (send base: null to give it a shape of its own)");
        if (altar is null && (shape ?? (had?.Size is not null ? "box" : "sphere")) == "box")
            saved = BoxZone(name, req, had, deny, owners, allowAdmins) with { Kinds = kinds, Pvp = pvp, Heal = heal, Calm = calm };
        else if (altar is not null)
        {
            // a kept base that is not there now (not read yet, or its altar gone): the zone stays on its last box
            var box = BaseBoxOfAltar(altar) ?? (keptBase && had!.Min is { Length: 3 } mn && had.Max is { Length: 3 } mx
                ? (new WorldPosition(mn[0], mn[1], mn[2]), new WorldPosition(mx[0], mx[1], mx[2]))
                : throw new AdminError($"no base has the Flame Altar {altar} now"));
            saved = WithBox(new SavedZone(name, 0, 0, 0, 1, deny, owners, allowAdmins), box.Min, box.Max)
                with { Kinds = kinds, Pvp = pvp, Base = altar, Heal = heal, Calm = calm };
        }
        else
        {
            // a centre or radius left out: the zone's (for a base zone or a box turned into a sphere: its box's centre
            // and reach, as zones_list showed them)
            if (req["size"] is not null) throw new AdminError("size is for a box zone (shape \"box\")");
            var radius = Kept("radius") ? had!.Radius : Number(req, "radius");
            if (radius is < 1 or > 2000) throw new AdminError("radius must be 1 to 2000 metres");
            saved = new SavedZone(name, Kept("x") ? had!.X : Number(req, "x"), Kept("y") ? had!.Y : Number(req, "y"),
                Kept("z") ? had!.Z : Number(req, "z"), radius, deny, owners, allowAdmins) { Kinds = kinds, Pvp = pvp, Heal = heal, Calm = calm };
        }
        if (deny.Length == 0 && pvp is null && heal is null && !calm)
            throw new AdminError("a zone refuses at least one action, is a safe or arena zone, heals or is calm");
        Put(saved);
        SaveZones();
        PvpDirty = true;
        var where = altar is not null ? $"on the base of altar {altar}"
            : saved.Size is { } sz ? $"box {Sides(sz)} m at ({saved.X:F0}, {saved.Y:F0}, {saved.Z:F0})"
            : $"radius {saved.Radius} m at ({saved.X:F0}, {saved.Y:F0}, {saved.Z:F0})";
        log.Info($"zone '{name}' set: {where}, deny {string.Join(",", deny)}, {owners.Length} owner(s)" +
            (kinds is null ? "" : $", kinds {string.Join(",", kinds)}") + (pvp is null ? "" : $", pvp {pvp}") +
            (heal is null ? "" : $", heals {heal}% every 2 s") + (calm ? ", calm" : ""));
        return ZonesJson();
    }

    internal static JsonArray ZonesRemove(JsonObject req, Logger log)
    {
        var name = req["name"]?.GetValue<string>() ?? throw new AdminError("name required");
        if (!AdminZones.Remove(name, out var z)) throw new AdminError($"no zone named '{name}'");
        z.Handle.Dispose();
        SaveZones();
        PvpDirty = true;
        log.Info($"zone '{name}' removed");
        return ZonesJson();
    }

    /// <summary>The zone with a base's box: centre, half diagonal of the floor (the raids' reach), the box.</summary>
    private static SavedZone WithBox(SavedZone s, WorldPosition min, WorldPosition max)
    {
        var cx = (min.X + max.X) / 2;
        var cz = (min.Z + max.Z) / 2;
        var r = Math.Max(1, Math.Sqrt((max.X - min.X) * (max.X - min.X) + (max.Z - min.Z) * (max.Z - min.Z)) / 2);
        return s with { X = cx, Y = (min.Y + max.Y) / 2, Z = cz, Radius = r, Min = [min.X, min.Y, min.Z], Max = [max.X, max.Y, max.Z] };
    }

    /// <summary>zones_add for a box of its own (a new box, a box changed, or a sphere or base zone turned into a box).
    /// The centre and the size are sent or kept: a sphere's centre, a box's centre and size, or, for a base zone that
    /// leaves its base (<c>base: null</c>), where its base's box is. A radius is for a sphere: a client that knows only
    /// radius (an older Kilnwarden, the Kiln Launcher) sends the box's own (zones_list's) back untouched, which passes;
    /// any other radius is refused, so the box never quietly becomes a sphere or stays when its admin asked for a size.</summary>
    private static SavedZone BoxZone(string name, JsonObject req, SavedZone? had, string[] deny, ulong[] owners, bool allowAdmins)
    {
        var own = had?.Size is { Length: 3 } ? had : null;
        if (req["radius"] is { } r)
        {
            if (own is null) throw new AdminError("a box has a size per side, not a radius: send size {x, y, z} and leave radius out");
            // zones_list and the JSON request both carry doubles: an untouched value round-trips exactly. A tolerance
            // would accept a real radius edit and silently ignore it while applying the request's other changes.
            if (!(r is JsonValue rv && rv.TryGetValue<double>(out var rd) && rd == own.Radius))
                throw new AdminError($"zone '{name}' is a box ({Sides(own.Size!)} m): its size is set per side (size {{x, y, z}}, in a newer Kilnwarden), not with radius");
        }
        var size = req["size"] is { } n ? ZoneSizeArg(n)
            : own is not null ? own.Size!
            : had?.Min is { Length: 3 } mn && had.Max is { Length: 3 } mx ? [mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]]
            : throw new AdminError("a box zone needs size {x, y, z} (the full length of each side, 1 to 4000 metres)");
        // A base's box has no per-side limit; a box of its own must also be readable on the next load.
        if (!size.All(ValidSide))
            throw new AdminError($"size must be {{x, y, z}}, each {ZoneSideMin} to {ZoneSideMax} metres (send an explicit size when leaving this base)");
        bool Kept(string key) => had is not null && !req.ContainsKey(key);
        return WithSize(new SavedZone(name, Kept("x") ? had!.X : Number(req, "x"), Kept("y") ? had!.Y : Number(req, "y"),
            Kept("z") ? had!.Z : Number(req, "z"), 1, deny, owners, allowAdmins), size);
    }

    /// <summary>zones_add's <c>size</c>: {x, y, z}, each side 1 to 4000 metres.</summary>
    private static double[] ZoneSizeArg(JsonNode n) =>
        n is JsonObject o && Side(o, "x") is { } x && Side(o, "y") is { } y && Side(o, "z") is { } z ? [x, y, z]
            : throw new AdminError($"size must be {{x, y, z}}, each {ZoneSideMin} to {ZoneSideMax} metres (the full length of each side)");

    private static double? Side(JsonObject o, string key) =>
        o[key] is JsonValue v && v.TryGetValue<double>(out var d) && ValidSide(d) ? d : null;

    private static bool ValidSide(double d) => double.IsFinite(d) && d >= ZoneSideMin && d <= ZoneSideMax;

    /// <summary>A box of its own around the zone's X/Y/Z: its size, its corners, and the half diagonal of its floor (the
    /// raids' reach and the circle an older client draws), as <see cref="WithBox"/> gives a base zone.</summary>
    private static SavedZone WithSize(SavedZone s, double[] size)
    {
        var (hx, hy, hz) = (size[0] / 2, size[1] / 2, size[2] / 2);
        return s with
        {
            Size = [size[0], size[1], size[2]], Base = null,
            Radius = Math.Max(1, Math.Sqrt(size[0] * size[0] + size[2] * size[2]) / 2),
            Min = [s.X - hx, s.Y - hy, s.Z - hz], Max = [s.X + hx, s.Y + hy, s.Z + hz],
        };
    }

    private static string Sides(double[] size) => string.Join(" x ", size.Select(d => d.ToString("0.##", CultureInfo.InvariantCulture)));

    /// <summary>Adds or replaces a zone. A zone that refuses nothing (a safe, arena, heal or calm zone with no denies) has
    /// no zone in Kiln.Gameplay, only its meaning here.</summary>
    private static void Put(SavedZone saved)
    {
        var zone = ToZone(saved);
        var none = zone.Deny == GameplayActions.None;
        if (AdminZones.TryGetValue(saved.Name, out var existing))
        {
            if (none != existing.Handle is NoZone)
            {
                existing.Handle.Dispose();
                AdminZones[saved.Name] = (saved, none ? new NoZone() : ZoneFactory(zone));
                return;
            }
            if (!none) existing.Handle.Update(zone);
            AdminZones[saved.Name] = (saved, existing.Handle);
        }
        else AdminZones[saved.Name] = (saved, none ? new NoZone() : ZoneFactory(zone));
    }

    /// <summary>A PvP-only zone: nothing in Kiln.Gameplay.</summary>
    private sealed class NoZone : IAdminZone
    {
        public uint Id => 0;
        public bool Active => true;
        public void Update(ProtectionZone zone) { }
        public void Dispose() { }
    }

    /// <summary>Moves every base zone onto its base's box now (Ops.Bases.cs calls it after the bases change and on its
    /// regular check). A zone whose base is not there keeps the box it had. Returns how many zones moved.</summary>
    internal static int SyncBaseZones(Logger log)
    {
        var moved = 0;
        foreach (var (name, (saved, handle)) in AdminZones.ToList())
        {
            if (saved.Base is null || BaseBoxOfAltar(saved.Base) is not { } box) continue;
            if (saved.Min is { } mn && saved.Max is { } mx && Same(mn, box.Min) && Same(mx, box.Max)) continue;
            Put(WithBox(saved, box.Min, box.Max));
            moved++;
            log.Info($"kiln-admin: zone '{name}' follows its base: now ({box.Min.X:F0}, {box.Min.Y:F0}, {box.Min.Z:F0}) to ({box.Max.X:F0}, {box.Max.Y:F0}, {box.Max.Z:F0})");
        }
        if (moved > 0)
        {
            SaveZones();
            PvpDirty = true;
        }
        return moved;

        static bool Same(double[] a, WorldPosition p) =>
            a.Length == 3 && Math.Abs(a[0] - p.X) < 0.01 && Math.Abs(a[1] - p.Y) < 0.01 && Math.Abs(a[2] - p.Z) < 0.01;
    }

    /// <summary>Whether a position lies in a safe zone, and in an arena zone (Ops.Pvp.cs).</summary>
    internal static (bool Safe, bool Arena) PvpZonesAt(WorldPosition p)
    {
        bool safe = false, arena = false;
        foreach (var (saved, _) in AdminZones.Values)
        {
            if (saved.Pvp is null || !Inside(saved, p)) continue;
            if (saved.Pvp == "safe") safe = true;
            else arena = true;
        }
        return (safe, arena);
    }

    /// <summary>Whether a position lies in a zone (PvP, heal and calm). Every box uses the same closed Min/Max bounds
    /// sent to Kiln.Gameplay: subtracting the centre again can round a decimal-sized box's face outside.</summary>
    private static bool Inside(SavedZone s, WorldPosition p) => s.Min is { Length: 3 } mn && s.Max is { Length: 3 } mx
        ? p.X >= mn[0] && p.Y >= mn[1] && p.Z >= mn[2] && p.X <= mx[0] && p.Y <= mx[1] && p.Z <= mx[2]
        : p.DistanceTo(new WorldPosition(s.X, s.Y, s.Z)) <= s.Radius;

    private static ProtectionZone ToZone(SavedZone s)
    {
        var deny = GameplayActions.None;
        foreach (var a in s.Deny) deny |= ZoneAction(a);
        var kinds = InteractionKinds.All;
        if (s.Kinds is { } list)
        {
            kinds = InteractionKinds.None;
            foreach (var k in list) kinds |= ZoneKind(k);
        }
        var zone = new ProtectionZone
        {
            Name = s.Name, Center = new WorldPosition(s.X, s.Y, s.Z), Radius = s.Radius, Shape = ZoneShape.Sphere,
            Deny = deny, AllowedSteamIds = s.Owners, AllowAdmins = s.AllowAdmins, Kinds = kinds,
        };
        return s.Min is { Length: 3 } mn && s.Max is { Length: 3 } mx
            ? zone with { Shape = ZoneShape.Box, Min = new WorldPosition(mn[0], mn[1], mn[2]), Max = new WorldPosition(mx[0], mx[1], mx[2]) }
            : zone;
    }

    internal static GameplayActions ZoneAction(string a) => a.Trim().ToLowerInvariant() switch
    {
        "build" => GameplayActions.Build, "break" => GameplayActions.Break, "terraform" => GameplayActions.Terraform,
        "interact" => GameplayActions.Interact, "loot" => GameplayActions.Loot, "craft" => GameplayActions.Craft,
        "spawn" => GameplayActions.Spawn, "transfer" => GameplayActions.Transfer, "altar" => GameplayActions.Altar,
        "station" => GameplayActions.Station,
        _ => throw new AdminError($"unknown action '{a}' ({string.Join(", ", ZoneActionNames)})"),
    };

    internal static InteractionKinds ZoneKind(string k) => k.Trim().ToLowerInvariant() switch
    {
        "container" => InteractionKinds.Container, "door" => InteractionKinds.Door, "station" => InteractionKinds.Station,
        "altar" => InteractionKinds.Altar, "bed" => InteractionKinds.Bed, "switch" => InteractionKinds.Switch,
        "portal" => InteractionKinds.Portal, "npc" => InteractionKinds.Npc, "creature" => InteractionKinds.Creature,
        "other" => InteractionKinds.Other,
        _ => throw new AdminError($"unknown kind '{k}' ({string.Join(", ", ZoneKindNames)})"),
    };

    internal static ulong ParseSteamId(JsonNode? n)
    {
        if (n is JsonValue v && (v.TryGetValue<ulong>(out var u) || (v.TryGetValue<string>(out var s) && ulong.TryParse(s, out u))) &&
            u > 76561197960265728UL)
            return u;
        throw new AdminError("owners must be SteamID64s");
    }

    /// <summary>The actions of mod API 0.2.29 and before, in GameplayActions' bit order: what an older zones.json's "All"
    /// and numbers meant.</summary>
    private static readonly (string Name, GameplayActions Bit)[] ActionsBefore3133 =
    [
        ("build", GameplayActions.Build), ("break", GameplayActions.Break), ("terraform", GameplayActions.Terraform),
        ("interact", GameplayActions.Interact), ("loot", GameplayActions.Loot), ("craft", GameplayActions.Craft),
        ("spawn", GameplayActions.Spawn),
    ];

    /// <summary>Restores zones.json. Each zone on its own: one this Kiln.Admin cannot read is skipped, and the file as it
    /// was is copied aside first (a file that is not JSON is moved aside), so the next change, which rewrites zones.json,
    /// loses nothing an admin may still want.</summary>
    private static void LoadZones(Logger log)
    {
        if (!File.Exists(ZonesFile)) return;
        SavedZone?[] list;
        try
        {
            list = JsonSerializer.Deserialize<SavedZone?[]>(File.ReadAllText(ZonesFile)) ?? [];
        }
        catch (Exception e) when (e is JsonException or IOException or UnauthorizedAccessException or NotSupportedException)
        {
            KeepZonesAside(log, $"{e.Message}; starting without its zones", move: true);
            return;
        }
        var skipped = 0;
        foreach (var s in list)
        {
            try
            {
                if (s is null || string.IsNullOrWhiteSpace(s.Name)) throw new AdminError("a zone without a name");
                Put(Shaped(OlderDeny(s, log)));
            }
            catch (Exception e)
            {
                skipped++;
                log.Warn($"{ZonesFile}: zone '{s?.Name}' skipped ({e.Message})");
            }
        }
        if (skipped > 0) KeepZonesAside(log, $"{skipped} zone(s) could not be read", move: false);
        log.Info($"{AdminZones.Count} protection zone(s) restored from {ZonesFile}");
    }

    /// <summary>A zone's deny list as zones.json may hold it from Kiln.Admin before 0.2.0-dev.31.33, which took any
    /// spelling its enum parser did: any case, "All", a number, "Build, Loot". Read as the action names they meant ("All"
    /// and numbers: the seven actions of then, never transfer or altar), so an older file loads whole; the next save writes
    /// the names.</summary>
    private static SavedZone OlderDeny(SavedZone s, Logger log)
    {
        var bits = GameplayActions.None;
        var names = new List<string>();
        var older = false;
        foreach (var raw in s.Deny ?? [])
            foreach (var part in (raw ?? "").Split(',', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries))
            {
                var a = part.ToLowerInvariant();
                if (ZoneActionNames.Contains(a))
                {
                    bits |= ZoneAction(a);
                    older |= a != raw;
                    continue;
                }
                older = true;
                var n = a == "all" ? (uint)GameplayActions.All
                    : uint.TryParse(a, NumberStyles.None, CultureInfo.InvariantCulture, out var v) ? v
                    : throw new AdminError($"unknown action '{part}' ({string.Join(", ", ZoneActionNames)})");
                var known = (GameplayActions)n & GameplayActions.All;
                if (known == GameplayActions.None) throw new AdminError($"action '{part}' names none of {string.Join(", ", ActionsBefore3133.Select(x => x.Name))}");
                bits |= known;
            }
        if (!older) return s;
        foreach (var name in ZoneActionNames)
            if ((bits & ZoneAction(name)) != 0) names.Add(name);
        log.Info($"zone '{s.Name}': deny {string.Join(",", s.Deny ?? [])} (an older zones.json) read as {string.Join(",", names)}");
        return s with { Deny = [.. names] };
    }

    /// <summary>A zone's shape as zones.json holds it. A box of its own (Size) must have three sides of 1 to 4000 m; its
    /// corners and reach are worked out again from its centre and size. A Min/Max box without a base and without Size (a
    /// file an older Kiln.Admin wrote again after this one made a box) is that same box, now a box of its own; any
    /// other zone is as it was.</summary>
    private static SavedZone Shaped(SavedZone s)
    {
        if (s.Size is not null)
        {
            if (s.Size is not { Length: 3 } sz || !sz.All(ValidSide))
                throw new AdminError($"a box's Size must be three sides of {ZoneSideMin} to {ZoneSideMax} metres");
            return WithSize(s, sz);
        }
        if (s.Base is null && s.Min is { Length: 3 } mn && s.Max is { Length: 3 } mx)
        {
            double[] size = [mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]];
            if (size.All(ValidSide))
                return WithSize(s with { X = (mn[0] + mx[0]) / 2, Y = (mn[1] + mx[1]) / 2, Z = (mn[2] + mx[2]) / 2 }, size);
        }
        return s;
    }

    /// <summary>Keeps zones.json as it is now beside it (<c>zones.json.unreadable-&lt;UTC time&gt;</c>, as the creature
    /// files do): moved when nothing in it could be read, copied when only some zones could not.</summary>
    private static void KeepZonesAside(Logger log, string why, bool move)
    {
        var stamp = ZonesFile + ".unreadable-" + DateTime.UtcNow.ToString("yyyyMMdd'T'HHmmss.fff'Z'", CultureInfo.InvariantCulture);
        var aside = stamp;
        for (var i = 2; File.Exists(aside); i++) aside = $"{stamp}-{i}";
        try
        {
            if (move) File.Move(ZonesFile, aside);
            else File.Copy(ZonesFile, aside);
            log.Warn($"{ZonesFile}: {why} (the file as it was is kept as {Path.GetFileName(aside)})");
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            log.Warn($"{ZonesFile}: {why}, and it could not be kept aside ({e.Message}): the next change overwrites it");
        }
    }

    /// <summary>Tests: the zones file read again into an empty table.</summary>
    internal static void ReloadZonesForTests(Logger log)
    {
        foreach (var (_, h) in AdminZones.Values) h.Dispose();
        AdminZones.Clear();
        LoadZones(log);
    }

    private static void SaveZones()
    {
        Directory.CreateDirectory(DataDirectory);
        var tmp = ZonesFile + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(AdminZones.Values.Select(z => z.Saved).ToArray(),
            new JsonSerializerOptions { WriteIndented = true, DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull }));
        File.Move(tmp, ZonesFile, overwrite: true);
    }

    internal static JsonArray ZonesJson() => new([.. AdminZones.Values.Select(z => (JsonNode)new JsonObject
    {
        ["name"] = z.Saved.Name, ["id"] = z.Handle.Id, ["active"] = z.Handle.Active,
        ["pos"] = Pos(new WorldPosition(z.Saved.X, z.Saved.Y, z.Saved.Z)), ["radius"] = z.Saved.Radius,
        ["deny"] = new JsonArray([.. z.Saved.Deny.Select(a => (JsonNode)a)]),
        ["owners"] = new JsonArray([.. z.Saved.Owners.Select(o => (JsonNode)o.ToString())]), ["allowAdmins"] = z.Saved.AllowAdmins,
        ["kinds"] = z.Saved.Kinds is { } k ? new JsonArray([.. k.Select(x => (JsonNode)x)]) : null,
        ["pvp"] = z.Saved.Pvp,
        ["base"] = z.Saved.Base,
        ["baseFound"] = z.Saved.Base is { } b ? BaseBoxOfAltar(b) is not null : null,
        ["shape"] = z.Saved.Min is not null ? "box" : "sphere",
        ["min"] = z.Saved.Min is { Length: 3 } mn ? Pos(new WorldPosition(mn[0], mn[1], mn[2])) : null,
        ["max"] = z.Saved.Max is { Length: 3 } mx ? Pos(new WorldPosition(mx[0], mx[1], mx[2])) : null,
        // the full length of each side of any box (a base zone's: its box's); null for a sphere (since 0.2.0-dev.32.3)
        ["size"] = z.Saved.Size is { Length: 3 } sz ? Pos(new WorldPosition(sz[0], sz[1], sz[2]))
            : z.Saved.Min is { Length: 3 } bmn && z.Saved.Max is { Length: 3 } bmx
            ? Pos(new WorldPosition(bmx[0] - bmn[0], bmx[1] - bmn[1], bmx[2] - bmn[2])) : null,
        ["heal"] = z.Saved.Heal,
        ["calm"] = z.Saved.Calm,
        ["calmActive"] = CalmState(z.Saved.Calm).Active,
        ["calmReason"] = CalmState(z.Saved.Calm).Reason,
    })]);

    private static JsonObject GameplayState() => GameplayStateJson(Gameplay.Status);

    /// <summary>gameplay_status: Kiln.Gameplay's counters, plus the zone effects this Kiln.Admin has (<c>zoneEffects</c>),
    /// the zone shapes zones_add takes (<c>zoneShapes</c>, since 0.2.0-dev.32.3: a client offers a box only where "box" is
    /// listed) and whether calm works here (<c>calmActive</c>, <c>calmReason</c>).</summary>
    internal static JsonObject GameplayStateJson(GameplayStatus? s)
    {
        var o = s is null ? new JsonObject { ["available"] = false } : new JsonObject
        {
            ["available"] = true, ["intercept"] = s.Intercept, ["craftHook"] = s.CraftHook, ["buildHooks"] = s.BuildHooks,
            ["terraformHook"] = s.TerraformHook, ["spawnHook"] = s.SpawnHook, ["zones"] = s.Zones, ["denied"] = s.Denied,
            ["canceled"] = s.Canceled, ["hookGroups"] = GameplayHookRows.Snapshot(),
        };
        o["zoneEffects"] = new JsonArray([.. ZoneEffectNames.Select(n => (JsonNode)n)]);
        o["zoneShapes"] = new JsonArray([.. ZoneShapeNames.Select(n => (JsonNode)n)]);
        var (active, reason) = CalmState(true);
        o["calmActive"] = active;
        o["calmReason"] = reason;
        return o;
    }
}
