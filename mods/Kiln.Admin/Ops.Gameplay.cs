// SPDX-License-Identifier: MIT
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
/// (<c>kinds</c>), and follow a base's box (<c>base</c>: an altar id; Ops.Bases.cs moves it when the base changes).</summary>
internal static partial class Ops
{
    /// <summary>A zone as zones.json keeps it. X/Y/Z/Radius are the zone's centre and reach now: for a base zone the
    /// centre of the base's box and the half diagonal of its floor, updated when the base changes, so B3's raids
    /// (<see cref="RaidTargetOf"/>) always aim at where the base is.</summary>
    private sealed record SavedZone(string Name, double X, double Y, double Z, double Radius, string[] Deny, ulong[] Owners,
        bool AllowAdmins)
    {
        /// <summary>The hosts the interact, loot and transfer denies cover; null = all.</summary>
        public string[]? Kinds { get; init; }
        /// <summary>"safe" (no PvP inside), "arena" (PvP inside in arena mode), or null.</summary>
        public string? Pvp { get; init; }
        /// <summary>The altar id of the base whose box this zone follows, or null for a sphere.</summary>
        public string? Base { get; init; }
        /// <summary>A base zone's box as last seen ([x, y, z]); null for a sphere.</summary>
        public double[]? Min { get; init; }
        public double[]? Max { get; init; }
    }

    private static readonly Dictionary<string, (SavedZone Saved, IAdminZone Handle)> AdminZones = new(StringComparer.OrdinalIgnoreCase);
    private static string ZonesFile => Path.Combine(DataDirectory, "zones.json");

    /// <summary>Makes a zone in the game (tests replace it).</summary>
    internal static Func<ProtectionZone, IAdminZone> ZoneFactory { get; set; } = z => new GameZone(Gameplay.Protect(z));

    /// <summary>The box of the base that holds this altar id now, or null (set by Ops.Bases.cs once Kiln.Bases is up).</summary>
    internal static Func<string, (WorldPosition Min, WorldPosition Max)?> BaseBoxOfAltar { get; set; } = _ => null;

    /// <summary>The zone actions an admin can name (GameplayActions' names: the numbers and "All" are not accepted).</summary>
    internal static readonly string[] ZoneActionNames = ["build", "break", "terraform", "interact", "loot", "craft", "spawn", "transfer", "altar"];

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
        bridge.Register("gameplay_status", _ => GameplayState());
        bridge.Register("zones_list", _ => ZonesJson());
        // {name, x, y, z, radius, deny?: [build, break, terraform, interact, loot, craft, spawn, transfer, altar], owners?: [steamId],
        //  allowAdmins?, kinds?: [container, door, ...], pvp?: "safe" | "arena" | null, base?: altar id (x/y/z/radius then optional)}
        bridge.Register("zones_add", req => ZonesAdd(req, log));
        bridge.Register("zones_remove", req => ZonesRemove(req, log));
    }

    internal static JsonArray ZonesAdd(JsonObject req, Logger log)
    {
        var name = req["name"]?.GetValue<string>()?.Trim();
        if (string.IsNullOrEmpty(name) || name.Length > 64) throw new AdminError("name required (up to 64 characters)");
        var deny = req["deny"] is JsonArray d ? d.Select(n => n?.GetValue<string>() ?? "").ToArray()
            : ["build", "break", "terraform", "interact", "loot"];
        var owners = req["owners"] is JsonArray o ? o.Select(n => ParseSteamId(n)).ToArray() : [];
        if (owners.Length > 64) throw new AdminError("at most 64 owners");
        string[]? kinds = req["kinds"] switch
        {
            null => null,
            JsonArray k => [.. k.Select(n => n is JsonValue v && v.TryGetValue<string>(out var s) ? s.Trim().ToLowerInvariant() : "")],
            _ => throw new AdminError("kinds must be a list"),
        };
        var pvp = req["pvp"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<string>(out var s) && s is "safe" or "arena" => s,
            JsonValue v when v.TryGetValue<string>(out var s) && s.Length == 0 => null,
            _ => throw new AdminError("pvp must be \"safe\", \"arena\" or null"),
        };
        var altar = req["base"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<string>(out var s) && s.Length == 0 => null,
            JsonValue v when v.TryGetValue<string>(out var s) && Guid.TryParse(s, out var g) && g != Guid.Empty => g.ToString(),
            _ => throw new AdminError("base must be a Flame Altar's id (a GUID)"),
        };
        SavedZone saved;
        if (altar is not null)
        {
            var box = BaseBoxOfAltar(altar) ?? throw new AdminError($"no base has the Flame Altar {altar} now");
            saved = WithBox(new SavedZone(name, 0, 0, 0, 1, deny, owners, req["allowAdmins"]?.GetValue<bool>() ?? true), box.Min, box.Max)
                with { Kinds = kinds, Pvp = pvp, Base = altar };
        }
        else
        {
            var radius = Number(req, "radius");
            if (radius is < 1 or > 2000) throw new AdminError("radius must be 1 to 2000 metres");
            saved = new SavedZone(name, Number(req, "x"), Number(req, "y"), Number(req, "z"), radius, deny, owners,
                req["allowAdmins"]?.GetValue<bool>() ?? true) { Kinds = kinds, Pvp = pvp };
        }
        if (deny.Length == 0 && pvp is null) throw new AdminError("a zone refuses at least one action, or is a safe or arena zone");
        Put(saved);
        SaveZones();
        PvpDirty = true;
        var where = altar is not null ? $"on the base of altar {altar}" : $"radius {saved.Radius} m at ({saved.X:F0}, {saved.Y:F0}, {saved.Z:F0})";
        log.Info($"zone '{name}' set: {where}, deny {string.Join(",", deny)}, {owners.Length} owner(s)" +
            (kinds is null ? "" : $", kinds {string.Join(",", kinds)}") + (pvp is null ? "" : $", pvp {pvp}"));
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

    /// <summary>Adds or replaces a zone. A zone that refuses nothing (a safe or arena zone with no denies) has no zone in
    /// Kiln.Gameplay, only its PvP meaning here.</summary>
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

    private static bool Inside(SavedZone s, WorldPosition p) => s.Min is { Length: 3 } mn && s.Max is { Length: 3 } mx
        ? p.X >= mn[0] && p.Y >= mn[1] && p.Z >= mn[2] && p.X < mx[0] && p.Y < mx[1] && p.Z < mx[2]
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

    private static void LoadZones(Logger log)
    {
        if (!File.Exists(ZonesFile)) return;
        try
        {
            foreach (var s in JsonSerializer.Deserialize<SavedZone[]>(File.ReadAllText(ZonesFile)) ?? [])
                Put(s);
            log.Info($"{AdminZones.Count} protection zone(s) restored from {ZonesFile}");
        }
        catch (Exception e)
        {
            log.Error(e, $"could not restore zones from {ZonesFile}");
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
    })]);

    private static JsonObject GameplayState()
    {
        var s = Gameplay.Status;
        return s is null ? new JsonObject { ["available"] = false } : new JsonObject
        {
            ["available"] = true, ["intercept"] = s.Intercept, ["craftHook"] = s.CraftHook, ["buildHooks"] = s.BuildHooks,
            ["terraformHook"] = s.TerraformHook, ["spawnHook"] = s.SpawnHook, ["zones"] = s.Zones, ["denied"] = s.Denied,
            ["canceled"] = s.Canceled, ["hookGroups"] = GameplayHookRows.Snapshot(),
        };
    }
}
