// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>One object protection in the game (a Kiln.Gameplay <see cref="ObjectProtectionHandle"/>; tests use a fake).</summary>
internal interface IAdminObject : IDisposable
{
    uint Id { get; }
    bool Active { get; }
    void Update(ProtectedObject value);
}

/// <summary>The world's objects as the locks need them (Kiln.Spawn and Kiln.Gameplay in the game; tests use a fake).</summary>
internal interface IObjectWorld
{
    /// <summary>The entity's template, its name and where it stands; null when it does not exist.</summary>
    (Guid Template, string? Name, WorldPosition Position)? Inspect(EntityId entity);
    /// <summary>Entities of a template within <paramref name="radius"/> metres, nearest first.</summary>
    IReadOnlyList<EntityId> Find(Guid template, WorldPosition near, double radius);
    IAdminObject Protect(ProtectedObject value);
}

/// <summary>A locked object as objects.json keeps it: found again after a restart by its template and its position (a
/// prop comes back with a new entity id), protected for a team (its members now) or for players.</summary>
internal sealed class ObjectRecord
{
    public required string Id { get; init; }
    public required Guid Template { get; init; }
    public string? TemplateName { get; init; }
    public required WorldPosition Position { get; set; }
    public required string[] Deny { get; init; }
    public string? Team { get; init; }
    public ulong[] Players { get; init; } = [];
    public int[]? Slots { get; init; }
    public string Label { get; init; } = "";
    public bool AllowAdmins { get; init; } = true;

    // this run only
    public EntityId Entity;
    public IAdminObject? Handle;
    public long? MissingSince;
    /// <summary>The entity it was bound to before it went (a pick-up reported after the leave-level event).</summary>
    public EntityId LastEntity;
}

/// <summary>Protected single objects (spec 1.5: chest locks and any prop), kept in <c>kiln/data/kiln-admin/objects.json</c>
/// (KAP <c>objects_list</c>, <c>objects_protect</c>, <c>objects_remove</c>). Rebinding: an object is found again by its
/// template within <see cref="RebindMetres"/> of where it stood, at load and every few seconds while it is not bound
/// (the world may load after Kiln.Admin); when its entity leaves the level the protection is dropped at once (entity ids
/// are reused) and the record waits for the same template to stand at the same spot again. The save does not tell two
/// props of one template apart, so whatever prop of that template stands there then is locked: by design for a restart,
/// and the reason a pick-up ends the lock (<see cref="PickedUp"/>), so a chest someone else puts on the spot afterwards
/// is not locked for the old owners.</summary>
internal sealed class ObjectLocks(string file, IObjectWorld world, TeamStore teams, Func<long> unixMs, Logger log)
{
    public const int Max = 256;
    public const double RebindMetres = 0.5;
    /// <summary>objects_protect by template and position: the nearest such entity this close.</summary>
    public const double PickMetres = 2;
    public const int EverySteps = 125;
    /// <summary>A pick-up reported this long after the entity left the level still ends its lock.</summary>
    public const long PickUpMs = 10_000;
    public static readonly string[] DenyNames = ["interact", "loot", "transfer", "break", "altar", "craft", "station"];
    public static readonly string[] DefaultDeny = ["interact", "loot", "transfer", "break"];

    private readonly List<ObjectRecord> _records = [];

    public IReadOnlyList<ObjectRecord> All => _records;
    public ObjectRecord? Get(string? id) => _records.FirstOrDefault(r => string.Equals(r.Id, id, StringComparison.OrdinalIgnoreCase));
    public ObjectRecord? BoundTo(EntityId e) => e.IsNone ? null : _records.FirstOrDefault(r => r.Handle is not null && r.Entity == e);

    /// <summary>The entities bound now (the leave-level watch follows them).</summary>
    public IReadOnlyCollection<EntityId> Bound => [.. _records.Where(r => r.Handle is not null).Select(r => r.Entity)];

    /// <summary>Set when <see cref="Bound"/> changed.</summary>
    public bool BoundChanged { get; set; }

    public void Load()
    {
        foreach (var o in CreatureDataFile.Read(file, "objects", log))
        {
            try
            {
                if (_records.Count >= Max) break;
                var id = CreatureDataFile.OptString(o, "id") ?? NewId();
                var tmpl = CreatureDataFile.OptString(o, "template") is { } t && Guid.TryParse(t, out var g) ? g : throw new AdminError("template: a GUID");
                _records.Add(Make(o, id, tmpl, CreatureDataFile.OptString(o, "templateName"), CreatureDataFile.Position(o)));
            }
            catch (AdminError e)
            {
                log.Warn($"{file}: an object skipped ({e.Message})");
            }
        }
    }

    /// <summary><c>objects_protect</c>: <c>{id?, entity | template + x, y, z, deny?[], team? | players?[], slots?[],
    /// label?, allowAdmins?}</c>. With an id, or an entity a record is bound to, that record is replaced.</summary>
    public ObjectRecord Protect(JsonObject req)
    {
        EntityId entity;
        Guid tmpl;
        string? tname;
        WorldPosition pos;
        if (req["entity"] is not null)
        {
            entity = new EntityId(Ops.Entity(req));
            if (entity.IsPlayer) throw new AdminError("players cannot be locked");
            var info = world.Inspect(entity) ?? throw new AdminError($"no entity {entity.Value}");
            (tmpl, tname, pos) = info;
        }
        else
        {
            tmpl = CreatureDataFile.OptString(req, "template") is { } t && Guid.TryParse(t, out var g) ? g : throw new AdminError("entity, or template (a GUID) and x, y, z");
            var near = CreatureDataFile.Position(req);
            entity = world.Find(tmpl, near, PickMetres).FirstOrDefault();
            if (entity.IsNone) throw new AdminError($"no entity of template {tmpl} within {PickMetres} m of ({near.X:F1}, {near.Y:F1}, {near.Z:F1})");
            var info = world.Inspect(entity) ?? throw new AdminError($"no entity {entity.Value}");
            (_, tname, pos) = info;
        }
        var old = Get(CreatureDataFile.OptString(req, "id")) ?? BoundTo(entity);
        if (CreatureDataFile.OptString(req, "id") is { } wanted && old is null) throw new AdminError($"no protected object '{wanted}'");
        if (old is null && _records.Count >= Max) throw new AdminError($"at most {Max} protected objects");
        if (BoundTo(entity) is { } other && other != old) throw new AdminError($"entity {entity.Value} is protected already ({other.Id})");
        var rec = Make(req, old?.Id ?? NewId(), tmpl, tname, pos);
        Bind(rec, entity);
        if (rec.Handle is null) throw new AdminError($"entity {entity.Value} could not be protected (see kiln.log)");
        if (old is not null)
        {
            old.Handle?.Dispose();
            _records[_records.IndexOf(old)] = rec;
        }
        else _records.Add(rec);
        BoundChanged = true;
        Save();
        return rec;
    }

    public ObjectRecord Remove(string? id)
    {
        var r = Get(id) ?? throw new AdminError($"no protected object '{id}'");
        r.Handle?.Dispose();
        _records.Remove(r);
        BoundChanged = true;
        Save();
        return r;
    }

    /// <summary>Binds what is not bound (found again by template at the spot), drops what is gone. Every
    /// <see cref="EverySteps"/> steps.</summary>
    public int Rebind()
    {
        var bound = 0;
        foreach (var r in _records)
        {
            if (r.Handle is { } h)
            {
                bool active;
                try { active = h.Active; }
                catch (InvalidOperationException) { active = true; }
                if (active) continue;
                Lost(r, "is gone");
            }
            var taken = Bound;
            EntityId found;
            try
            {
                found = world.Find(r.Template, r.Position, RebindMetres).FirstOrDefault(e => !taken.Contains(e));
            }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException)
            {
                return bound;  // the world is not there (yet)
            }
            if (found.IsNone) continue;
            Bind(r, found);
            if (r.Handle is not null) bound++;
        }
        return bound;
    }

    /// <summary>The object's entity left the level (destroyed, picked up, the world ending): its protection goes now, as
    /// the id may soon be another entity's.</summary>
    public void Left(EntityId e)
    {
        if (BoundTo(e) is { } r) Lost(r, "left the world");
    }

    /// <summary>A player picked the entity up (BuildEvent PickUpProp, Done): a lock is on one object, so it ends with it.
    /// The record goes (logged): it no longer waits at the spot, where a chest someone else puts later would otherwise be
    /// locked for the old owners. The leave-level event may come first in the step: a record that lost this entity in the
    /// last <see cref="PickUpMs"/> counts too. True when a lock ended.</summary>
    public bool PickedUp(EntityId e, ulong by)
    {
        if (e.IsNone) return false;
        var now = unixMs();
        var r = BoundTo(e) ?? _records.FirstOrDefault(x => x.Handle is null && x.LastEntity == e && x.MissingSince is { } m && now - m <= PickUpMs);
        if (r is null) return false;
        r.Handle?.Dispose();
        r.Handle = null;
        _records.Remove(r);
        BoundChanged = true;
        Save();
        log.Info($"kiln-admin: protected object {r.Id} ({r.TemplateName ?? r.Template.ToString()}, entity {e.Value}) was picked up" +
            (by != 0 ? $" by {teams.NameOf(by)} ({by})" : "") + ": its lock ends with it");
        return true;
    }

    /// <summary>A team changed: every protection for a team gets its members now.</summary>
    public void Refresh()
    {
        foreach (var r in _records.Where(r => r.Handle is not null && r.Team is not null))
            try { r.Handle!.Update(ToObject(r, r.Entity)); }
            catch (Exception e) when (e is ArgumentException or ObjectDisposedException or KilnUnavailableException) { log.Warn($"kiln-admin: protected object {r.Id}: {e.Message}"); }
    }

    /// <summary>A team went: its locks fall back to admins only (the record keeps no team).</summary>
    public void TeamGone(string team)
    {
        var changed = new List<ObjectRecord>();
        for (var i = 0; i < _records.Count; i++)
        {
            var r = _records[i];
            if (!string.Equals(r.Team, team, StringComparison.OrdinalIgnoreCase)) continue;
            var n = new ObjectRecord
            {
                Id = r.Id, Template = r.Template, TemplateName = r.TemplateName, Position = r.Position, Deny = r.Deny, Team = null,
                Players = r.Players, Slots = r.Slots, Label = r.Label, AllowAdmins = r.AllowAdmins, Entity = r.Entity, Handle = r.Handle,
                MissingSince = r.MissingSince, LastEntity = r.LastEntity,
            };
            _records[i] = n;
            changed.Add(n);
        }
        if (changed.Count == 0) return;
        Save();
        foreach (var r in changed.Where(r => r.Handle is not null))
            try { r.Handle!.Update(ToObject(r, r.Entity)); }
            catch (Exception e) when (e is ArgumentException or ObjectDisposedException or KilnUnavailableException) { log.Warn($"kiln-admin: protected object {r.Id}: {e.Message}"); }
    }

    public void Dispose()
    {
        foreach (var r in _records)
        {
            r.Handle?.Dispose();
            r.Handle = null;
        }
    }

    private void Bind(ObjectRecord r, EntityId e)
    {
        try
        {
            r.Handle = world.Protect(ToObject(r, e));
            r.Entity = e;
            r.MissingSince = null;
            BoundChanged = true;
            if (world.Inspect(e) is { } info && info.Position.DistanceTo(r.Position) > 0.01) r.Position = info.Position;
            log.Info($"kiln-admin: protected object {r.Id} ({r.TemplateName ?? r.Template.ToString()}) is entity {e.Value}");
        }
        catch (Exception ex) when (ex is ArgumentException or KilnUnavailableException)
        {
            log.Warn($"kiln-admin: protected object {r.Id}: entity {e.Value} refused ({ex.Message})");
        }
    }

    private void Lost(ObjectRecord r, string why)
    {
        r.Handle?.Dispose();
        r.Handle = null;
        log.Info($"kiln-admin: protected object {r.Id} (entity {r.Entity.Value}) {why}; it is protected again when its template stands at ({r.Position.X:F1}, {r.Position.Y:F1}, {r.Position.Z:F1}) again");
        r.LastEntity = r.Entity;
        r.Entity = EntityId.None;
        r.MissingSince = unixMs();
        BoundChanged = true;
    }

    public ProtectedObject ToObject(ObjectRecord r, EntityId e)
    {
        var deny = GameplayActions.None;
        foreach (var d in r.Deny) deny |= Ops.ZoneAction(d);
        var allowed = (r.Team is { } t ? teams.MembersOf(t) : []).Concat(r.Players).Distinct().Order().ToArray();
        return new ProtectedObject
        {
            Entity = e, Deny = deny, AllowedSteamIds = allowed, AllowAdmins = r.AllowAdmins, Slots = r.Slots,
            Name = r.Label.Length > 0 ? r.Label : r.TemplateName ?? "protected object",
        };
    }

    private ObjectRecord Make(JsonObject o, string id, Guid tmpl, string? tname, WorldPosition pos)
    {
        var deny = o["deny"] switch
        {
            null => DefaultDeny,
            JsonArray a => a.Select(n => n is JsonValue v && v.TryGetValue<string>(out var s) ? s.Trim().ToLowerInvariant() : "").Distinct().ToArray(),
            _ => throw new AdminError("deny must be a list"),
        };
        if (deny.Length == 0) throw new AdminError($"deny: at least one of {string.Join(", ", DenyNames)}");
        foreach (var d in deny)
            if (!DenyNames.Contains(d)) throw new AdminError($"deny: {string.Join(", ", DenyNames)} (not '{d}')");
        var team = CreatureDataFile.OptString(o, "team");
        if (team is not null && teams.Get(team) is null) throw new AdminError($"no team '{team}'");
        var players = o["players"] is JsonArray pa ? pa.Select(Ops.ParseSteamId).Distinct().ToArray() : [];
        if (team is not null && players.Length > 0) throw new AdminError("an object belongs to a team or to players, not both");
        if (players.Length > TeamStore.MembersMax) throw new AdminError($"at most {TeamStore.MembersMax} players");
        int[]? slots = o["slots"] switch
        {
            null => null,
            JsonArray a => [.. a.Select(n => n is JsonValue v && v.TryGetValue<double>(out var d) && d == Math.Floor(d) && d is >= 0 and < 1024 ? (int)d : throw new AdminError("slots: whole numbers 0 to 1023")).Distinct().Order()],
            _ => throw new AdminError("slots must be a list"),
        };
        if (slots is { Length: 0 }) slots = null;
        var label = CreatureDataFile.OptString(o, "label") ?? "";
        if (label.Length > 64 || label.Any(char.IsControl)) throw new AdminError("label: up to 64 characters, no control characters");
        return new ObjectRecord
        {
            Id = id, Template = tmpl, TemplateName = tname, Position = pos, Deny = deny, Team = team, Players = players, Slots = slots,
            Label = label, AllowAdmins = CreatureDataFile.Bool(o, "allowAdmins", true),
        };
    }

    private void Save() => CreatureDataFile.Write(file, "objects", [.. _records.Select(r => (JsonNode)new JsonObject
    {
        ["id"] = r.Id, ["template"] = r.Template.ToString(), ["templateName"] = r.TemplateName,
        ["x"] = r.Position.X, ["y"] = r.Position.Y, ["z"] = r.Position.Z,
        ["deny"] = new JsonArray([.. r.Deny.Select(d => (JsonNode)d)]), ["team"] = r.Team,
        ["players"] = new JsonArray([.. r.Players.Select(p => (JsonNode)p.ToString(CultureInfo.InvariantCulture))]),
        ["slots"] = r.Slots is null ? null : new JsonArray([.. r.Slots.Select(s => (JsonNode)s)]), ["label"] = r.Label,
        ["allowAdmins"] = r.AllowAdmins,
    })]);

    public JsonArray ToJson() => [.. _records.Select(r => (JsonNode)new JsonObject
    {
        ["id"] = r.Id, ["template"] = r.Template.ToString(), ["templateName"] = r.TemplateName, ["pos"] = Ops.Pos(r.Position),
        ["entity"] = r.Handle is null ? null : r.Entity.Value, ["protection"] = r.Handle?.Id,
        ["deny"] = new JsonArray([.. r.Deny.Select(d => (JsonNode)d)]), ["team"] = r.Team,
        ["players"] = new JsonArray([.. r.Players.Select(p => (JsonNode)p.ToString(CultureInfo.InvariantCulture))]),
        ["slots"] = r.Slots is null ? null : new JsonArray([.. r.Slots.Select(s => (JsonNode)s)]), ["label"] = r.Label,
        ["allowAdmins"] = r.AllowAdmins, ["missingSince"] = r.MissingSince,
    })];

    public static string NewId() => "o-" + Guid.NewGuid().ToString("N")[..8];
}

internal static partial class Ops
{
    internal static ObjectLocks? Locks { get; private set; }
    private static EventSubscription? _objectLeaves, _baseLeaves, _basesChanged, _placements, _pickups;
    private static Logger? _protectLog;

    private sealed class GameObject(ObjectProtectionHandle h) : IAdminObject
    {
        public uint Id => h.Id;
        public bool Active => h.Active;
        public void Update(ProtectedObject value) => h.Update(value);
        public void Dispose() => h.Dispose();
    }

    private sealed class GameObjectWorld : IObjectWorld
    {
        public (Guid Template, string? Name, WorldPosition Position)? Inspect(EntityId entity) =>
            Spawn.Inspect(entity) is { Template: { } t } i ? (t, i.TemplateName, i.Position) : null;

        public IReadOnlyList<EntityId> Find(Guid template, WorldPosition near, double radius) => Spawn.Find(template, near, radius, 8);

        public IAdminObject Protect(ProtectedObject value) => new GameObject(Gameplay.ProtectObject(value));
    }

    internal static ObjectLocks RegisterObjects(Bridge bridge, Logger log, TeamStore teams, IObjectWorld? world = null, Func<long>? unixMs = null)
    {
        world ??= new GameObjectWorld();
        unixMs ??= () => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        var locks = new ObjectLocks(Path.Combine(DataDirectory, "objects.json"), world, teams, unixMs, log);
        locks.Load();
        Locks = locks;
        var knownTeams = teams.All.Select(t => t.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        teams.Changed += () =>
        {
            foreach (var gone in knownTeams.Where(id => teams.Get(id) is null).ToList()) locks.TeamGone(gone);
            knownTeams = teams.All.Select(t => t.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
            locks.Refresh();
        };
        bridge.Register("objects_list", _ => locks.ToJson());
        // {id?, entity | template + x, y, z, deny?: [interact, loot, transfer, break, altar, craft], team? | players?[], slots?[], label?, allowAdmins?}
        bridge.Register("objects_protect", req =>
        {
            var r = locks.Protect(req);
            log.Info($"kiln-admin: object {r.Id} ({r.TemplateName ?? r.Template.ToString()}, entity {r.Entity.Value}) protected: deny {string.Join(",", r.Deny)}, " +
                (r.Team is { } t ? $"team '{teams.Get(t)?.Name ?? t}'" : $"{r.Players.Length} player(s)") + (r.Slots is { } s ? $", slots {string.Join(",", s)}" : "") +
                $", admins {(r.AllowAdmins ? "allowed" : "refused")}");
            return locks.ToJson();
        });
        bridge.Register("objects_remove", req =>
        {
            var r = locks.Remove(Str(req, "id"));
            log.Info($"kiln-admin: object {r.Id} ({r.TemplateName ?? r.Template.ToString()}) no longer protected");
            return locks.ToJson();
        });
        return locks;
    }

    /// <summary>The lab switch <c>kiln/data/kiln-admin/config.json</c> <c>"teams": {"labAccounts": true}</c>: a player
    /// with no SteamID64 (a lab bot: no Steam account) is keyed by their account id for teams, PvP and the /team
    /// commands. Off by default; only the file sets it, read once at load, logged as a warning. Zones and locks still
    /// allow by SteamID64 (Kiln.Gameplay's check), so such a player is never an allowed owner there.</summary>
    internal static bool LabAccounts { get; private set; }

    /// <summary>Who a player is for teams: their SteamID64 (or, with the lab switch, their account id); 0 = nobody.</summary>
    internal static ulong PlayerKey(Player? p) => p is null ? 0 : p.SteamId != 0 ? p.SteamId : LabAccounts ? p.AccountId : 0;

    /// <summary>The online player with this key.</summary>
    internal static Player? PlayerByKey(ulong key)
    {
        if (key == 0 || !Players.Available) return null;
        if (Players.FindBySteamId(key) is { } p) return p;
        return LabAccounts ? Players.All.FirstOrDefault(x => x.SteamId == 0 && x.AccountId == key) : null;
    }

    private static bool ReadLabAccounts(Logger log)
    {
        try
        {
            var path = Path.Combine(DataDirectory, "config.json");
            if (!File.Exists(path)) return false;
            var on = JsonNode.Parse(File.ReadAllText(path), documentOptions: new System.Text.Json.JsonDocumentOptions
            {
                CommentHandling = System.Text.Json.JsonCommentHandling.Skip, AllowTrailingCommas = true,
            })?["teams"]?["labAccounts"] is JsonValue v && v.TryGetValue<bool>(out var b) && b;
            if (on) log.Warn($"kiln-admin: LAB SWITCH ON ({path} teams.labAccounts): players without a SteamID64 are keyed by their account id for teams and PvP; for lab servers only");
            return on;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Text.Json.JsonException or InvalidOperationException)
        {
            return false;
        }
    }

    /// <summary>Teams, PvP, the /team commands, bases, protected objects and chest labels (lane B4). Each part checks
    /// its own service; a missing one leaves its ops out.</summary>
    internal static void RegisterProtectSafe(Bridge bridge, Logger log)
    {
        _protectLog = log;
        LabAccounts = ReadLabAccounts(log);
        TeamStore teams;
        try
        {
            teams = RegisterTeams(bridge, log, key => PlayerByKey(key) is { InGame: true });
            var rules = new TeamRules(teams, () => Pvp?.Settings ?? PvpSettings.Default, new GameTeamChat(), () => Environment.TickCount64, log);
            if (Chat.Available)
            {
                var regs = TeamCommands.Register(rules);
                log.Info($"team chat commands: {string.Join(", ", regs.Select(r => "/" + r.Info.Name).Distinct())}");
            }
            if (Players.Available)
            {
                Players.Joined += p => teams.SeenAs(PlayerKey(p), p.Name);
                Players.Left += p => Pvp?.Forget(p.Entity);
            }
        }
        catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException or KilnUnavailableException)
        {
            log.Info($"team ops off ({e.GetType().Name}: {e.Message})");
            return;
        }
        Try("PvP", () => RegisterPvp(bridge, log, teams));
        Try("bases", () => RegisterBasesGame(bridge, log, teams));
        Try("protected objects", () => RegisterObjectsGame(bridge, log, teams));
        Try("chest labels", () => RegisterChestLabel(bridge, log));

        void Try(string what, Action a)
        {
            try
            {
                a();
            }
            catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException or KilnUnavailableException)
            {
                log.Info($"{what} ops off ({e.GetType().Name}: {e.Message})");
            }
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterBasesGame(Bridge bridge, Logger log, TeamStore teams)
    {
        if (!Gameplay.Available) throw new KilnUnavailableException("kiln.gameplay", "kiln.gameplay is not available");
        RegisterBases(bridge, log, teams);
        _basesChanged = Events.On<BasesChangedEvent>(_ =>
        {
            if (BaseGuard?.Sync() == true) SyncBaseZones(log);
        });
        _placements = Events.On<BuildEvent>(e =>
        {
            if (e.Kind != BuildKind.PlaceProp || e.Outcome != BuildOutcome.Done || BaseGuard is not { } g) return;
            if (Players.Available && PlayerKey(Players.Find(e.Player)) is var key and not 0) g.Placed(key, e.Position);
        }, EventPriority.Low);
        // Entity ids have no generation: notice a destroyed pending altar even if its id is reused before the next read.
        try
        {
            _baseLeaves = Events.On<EntityLeaveLevelEvent>(e => BaseGuard?.Forget(e.Entity), EventPriority.Low);
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException)
        {
            log.Warn($"kiln-admin: no altar leave-level watch ({e.Message}); gone pending altars are checked with the bases");
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterObjectsGame(Bridge bridge, Logger log, TeamStore teams)
    {
        if (!Gameplay.Available) throw new KilnUnavailableException("kiln.gameplay", "kiln.gameplay is not available");
        RegisterObjects(bridge, log, teams);
        Locks!.Rebind();
        WatchObjectLeaves();
        // a locked prop picked up: its lock ends (ObjectLocks.PickedUp)
        _pickups = Events.On<BuildEvent>(e =>
        {
            if (e.Kind != BuildKind.PickUpProp || e.Outcome != BuildOutcome.Done || e.Target.IsNone || Locks is not { } l) return;
            l.PickedUp(e.Target, Players.Available ? PlayerKey(Players.Find(e.Player)) : 0);
        }, EventPriority.Low);
    }

    private static void WatchObjectLeaves()
    {
        if (Locks is not { } locks) return;
        locks.BoundChanged = false;
        var old = _objectLeaves;
        _objectLeaves = null;
        var bound = locks.Bound;
        try
        {
            if (bound.Count > 0)
                _objectLeaves = Events.On<EntityLeaveLevelEvent>(e => Locks?.Left(e.Entity), EventFilter.ForEntities(bound), EventPriority.Low);
        }
        catch (Exception ex) when (ex is KilnUnavailableException or ArgumentException or InvalidOperationException)
        {
            _protectLog?.Warn($"kiln-admin: protected objects: no leave-level watch ({ex.Message}); a gone object is noticed by its protection's check");
        }
        old?.Dispose();
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterChestLabel(Bridge bridge, Logger log)
    {
        if (!Items.ContainerNamesAvailable) throw new KilnUnavailableException("items.rename", "kiln.items cannot rename containers here");
        // {entity, label}: the game's own rename (replicated, saved, shown in its Rename screen); "" clears
        bridge.RegisterAsync("chest_label", async req =>
        {
            var e = new EntityId(Entity(req));
            var label = req["label"] is JsonValue v && v.TryGetValue<string>(out var s) ? s : throw new AdminError("label must be text (\"\" clears)");
            bool ok;
            try
            {
                ok = await Items.SetContainerName(e, label);
            }
            catch (ArgumentException ex)
            {
                throw new AdminError(ex.Message);
            }
            if (!ok) throw new AdminError("the game did not take the name (see kiln.log)");
            log.Info($"kiln-admin: container {e.Value} {(label.Length == 0 ? "name cleared" : $"named '{label}'")}");
            return new JsonObject { ["entity"] = e.Value, ["label"] = label };
        });
    }

    /// <summary>Lane B4's step: PvP groups and calm zones (every 10 steps), heal zones (every 49), bases and object
    /// rebinding (every 125).</summary>
    internal static void ProtectStep(ulong step)
    {
        PvpStep(step);
        ZoneHealStep(step);  // heal zones every 49 steps (Ops.ZoneEffects.cs)
        if (_protectLog is not { } log) return;
        BasesStep(step, log);
        if (Locks is { } locks)
        {
            if (step % ObjectLocks.EverySteps == 0) locks.Rebind();
            if (locks.BoundChanged) WatchObjectLeaves();
        }
    }

    internal static void ProtectUnload()
    {
        _objectLeaves?.Dispose();
        _baseLeaves?.Dispose();
        _basesChanged?.Dispose();
        _placements?.Dispose();
        _pickups?.Dispose();
        _objectLeaves = _baseLeaves = _basesChanged = _placements = _pickups = null;
        Locks?.Dispose();
        BaseGuard?.Dispose();
        Locks = null;
        BaseGuard = null;
        Pvp = null;
        Teams = null;
        _protectLog = null;
    }
}
