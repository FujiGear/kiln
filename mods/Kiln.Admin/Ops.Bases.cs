// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>What a protected base refuses strangers (spec 1.5). Off until an admin turns it on for that base (owner
/// 2026-11-29, spec section 7 answer 9).</summary>
internal sealed record BaseProtect(bool On, bool Build, string[] Kinds, bool Transfer, bool Altar, bool AllowAdmins)
{
    /// <summary>The kinds made private when protection is first turned on: doors, stations, altars, chests, beds.</summary>
    public static readonly string[] DefaultKinds = ["door", "station", "altar", "container", "bed"];
    public static readonly BaseProtect Off = new(false, true, DefaultKinds, true, true, true);

    public JsonObject ToJson() => new()
    {
        ["on"] = On, ["build"] = Build, ["kinds"] = new JsonArray([.. Kinds.Select(k => (JsonNode)k)]), ["transfer"] = Transfer,
        ["altar"] = Altar, ["allowAdmins"] = AllowAdmins,
    };

    public BaseProtect With(JsonObject? o)
    {
        if (o is null) return this;
        var kinds = o["kinds"] switch
        {
            null => Kinds,
            JsonArray a => a.Select(n => n is JsonValue v && v.TryGetValue<string>(out var s) ? s.Trim().ToLowerInvariant() : "").Distinct().ToArray(),
            _ => throw new AdminError("protect.kinds must be a list"),
        };
        foreach (var k in kinds) Ops.ZoneKind(k);
        return new BaseProtect(CreatureDataFile.Bool(o, "on", On), CreatureDataFile.Bool(o, "build", Build), kinds,
            CreatureDataFile.Bool(o, "transfer", Transfer), CreatureDataFile.Bool(o, "altar", Altar), CreatureDataFile.Bool(o, "allowAdmins", AllowAdmins));
    }

    /// <summary>The zone's denies: building (build, break, terraform) when <see cref="Build"/>; interact and loot of the
    /// private kinds; moves into and out of private containers when <see cref="Transfer"/>; Flame Altar actions when
    /// <see cref="Altar"/>; crafts when stations or containers are private (a craft takes from the base's storage without
    /// any move, spec 3.5 "Base stock"); a station's buttons (select, stop, use-all, fill from chests, water) when stations
    /// are private (since 0.2.0-dev.32.17: a stranger who cannot open the station cannot press them another way).</summary>
    public (GameplayActions Deny, InteractionKinds Kinds) Zone()
    {
        var kinds = InteractionKinds.None;
        foreach (var k in Kinds) kinds |= Ops.ZoneKind(k);
        var deny = GameplayActions.None;
        if (Build) deny |= GameplayActions.Build | GameplayActions.Break | GameplayActions.Terraform;
        if (kinds != InteractionKinds.None) deny |= GameplayActions.Interact | GameplayActions.Loot;
        if (Transfer && kinds.HasFlag(InteractionKinds.Container)) deny |= GameplayActions.Transfer;
        if (Altar) deny |= GameplayActions.Altar;
        if ((kinds & (InteractionKinds.Station | InteractionKinds.Container)) != 0) deny |= GameplayActions.Craft;
        if ((kinds & InteractionKinds.Station) != 0) deny |= GameplayActions.Station;
        return (deny, kinds);
    }
}

/// <summary>Kiln.Admin's record of one base, kept by one of its Flame Altars' own ids (BaseAltar.Id: the GUID the game
/// saves with the altar, which never changes; a base's id changes when an overlapping altar comes or goes).</summary>
internal sealed record BaseRecord(string Altar, string? Team, ulong[] Players, BaseProtect Protect)
{
    public bool Empty => Team is null && Players.Length == 0 && !Protect.On;
}

/// <summary>The bases' owners and protection (<c>kiln/data/kiln-admin/bases.json</c>), and who placed each altar (the
/// founder, seen from the placement: the game keeps no owner, docs/re/admin-protect.md 4).</summary>
internal sealed class BaseStore(string file)
{
    /// <summary>Founders seen from placements (no record) kept at most: the oldest such guesses go first. A record's founder
    /// is never dropped.</summary>
    public const int FoundersMax = 1024;
    private readonly Dictionary<string, BaseRecord> _records = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, (ulong SteamId, long At)> _founders = new(StringComparer.OrdinalIgnoreCase);

    public IEnumerable<BaseRecord> All => _records.Values;
    public BaseRecord? Get(string altar) => _records.GetValueOrDefault(altar);
    public ulong? FounderOf(string altar) => _founders.TryGetValue(altar, out var f) ? f.SteamId : null;
    public bool HasFounder(string altar) => _founders.ContainsKey(altar);

    /// <summary>The record of a base: the first of its altars that has one.</summary>
    public BaseRecord? Of(BaseInfo b) => b.Altars.Select(a => Get(a.Id.ToString())).FirstOrDefault(r => r is not null);

    public void Load(Logger log)
    {
        foreach (var o in CreatureDataFile.Read(file, "bases", log))
        {
            try
            {
                if (o["founder"] is { } fo && CreatureDataFile.OptString(o, "altar") is { } fa && Guid.TryParse(fa, out var fg))
                    _founders[fg.ToString()] = (Ops.ParseSteamId(fo), o["foundedAt"] is JsonValue at && at.TryGetValue<long>(out var t) ? t : 0);
                if (o["record"] is not JsonObject r) continue;
                var rec = Parse(r);
                _records[rec.Altar] = rec;
            }
            catch (AdminError e)
            {
                log.Warn($"{file}: a base skipped ({e.Message})");
            }
        }
    }

    public void SetFounder(string altar, ulong steamId, long unixMs)
    {
        _founders[altar] = (steamId, unixMs);
        if (_founders.Count > FoundersMax)
            foreach (var old in _founders.OrderBy(f => f.Value.At).Take(_founders.Count - FoundersMax).Select(f => f.Key).ToList())
                if (!_records.ContainsKey(old)) _founders.Remove(old);
        Save();
    }

    /// <summary><c>bases_set</c>: <c>{altar, team?, players?[], founder?, protect?}</c> over the base's record (a
    /// missing key keeps what it had; <c>team: null</c> clears it). The altar must be in a base now.</summary>
    public BaseRecord Set(JsonObject req, string altar, Func<string, bool> teamExists)
    {
        var old = Get(altar) ?? new BaseRecord(altar, null, [], BaseProtect.Off);
        var players = req["players"] switch
        {
            null => old.Players,
            JsonArray a => [.. a.Select(Ops.ParseSteamId).Distinct()],
            _ => throw new AdminError("players must be a list of SteamID64s"),
        };
        if (players.Length > TeamStore.MembersMax) throw new AdminError($"at most {TeamStore.MembersMax} players");
        // a team or players: the one the request names replaces the other
        var team = req.ContainsKey("team") ? CreatureDataFile.OptString(req, "team") : req["players"] is JsonArray { Count: > 0 } ? null : old.Team;
        if (team is not null && !teamExists(team)) throw new AdminError($"no team '{team}'");
        if (team is not null && req["players"] is JsonArray { Count: > 0 }) throw new AdminError("a base belongs to a team or to players, not both");
        if (team is not null) players = [];
        var protect = old.Protect.With(req["protect"] as JsonObject);
        if (req["protect"] is not null and not JsonObject) throw new AdminError("protect must be an object");
        if (req["founder"] is { } f)
        {
            if (f is JsonValue fv && fv.TryGetValue<string>(out var fs) && fs.Length == 0) _founders.Remove(altar);
            else _founders[altar] = (Ops.ParseSteamId(f), 0);
        }
        var rec = new BaseRecord(altar, team, players, protect);
        if (rec.Empty) _records.Remove(altar);
        else _records[altar] = rec;
        Save();
        return rec;
    }

    /// <summary>An owner as <c>bases_place_altar</c> takes it, <c>{players: [SteamID64...], founder?}</c> or
    /// <c>{team, founder?}</c>, checked as <see cref="Set"/> checks it (since 0.2.0-dev.32.17): checked before the altar is
    /// placed, so a base is never founded with an owner that is then refused.</summary>
    public static (string? Team, ulong[] Players, ulong? Founder) ParseOwner(JsonObject owner, Func<string, bool> teamExists)
    {
        var players = owner["players"] switch
        {
            null => [],
            JsonArray a => a.Select(Ops.ParseSteamId).Distinct().ToArray(),
            _ => throw new AdminError("owner.players must be a list of SteamID64s"),
        };
        var team = CreatureDataFile.OptString(owner, "team");
        if (team is not null && players.Length > 0) throw new AdminError("owner: a base belongs to a team or to players, not both");
        if (team is null && players.Length == 0) throw new AdminError("owner: {players: [SteamID64...], founder?} or {team, founder?}");
        if (players.Length > TeamStore.MembersMax) throw new AdminError($"at most {TeamStore.MembersMax} players");
        if (team is not null && !teamExists(team)) throw new AdminError($"no team '{team}'");
        return (team, players, owner["founder"] is { } f ? Ops.ParseSteamId(f) : null);
    }

    /// <summary>A base <c>bases_place_altar</c> founded: its record (the owner, protection as the altar's record had it, else
    /// off) and its founder, written together.</summary>
    public BaseRecord Found(string altar, string? team, ulong[] players, ulong? founder, long unixMs)
    {
        var previous = Get(altar);
        var hadFounder = _founders.TryGetValue(altar, out var previousFounder);
        var rec = new BaseRecord(altar, team, players, previous?.Protect ?? BaseProtect.Off);
        _records[altar] = rec;
        if (founder is { } f) _founders[altar] = (f, unixMs);
        try
        {
            Save();
        }
        catch
        {
            // An owner is not live until it is kept: rollback may remove the altar, or the expectation may retry.
            if (previous is null) _records.Remove(altar);
            else _records[altar] = previous;
            if (hadFounder) _founders[altar] = previousFounder;
            else _founders.Remove(altar);
            throw;
        }
        return rec;
    }

    /// <summary><c>bases_remove_altar</c>: the altar's record and founder go together. True when it had either.</summary>
    public bool Remove(string altar)
    {
        var had = _records.Remove(altar) | _founders.Remove(altar);
        if (had) Save();
        return had;
    }

    /// <summary>Moves an altar's record to another altar of its base (the altar goes, the base stays with its owner).</summary>
    public void Move(string from, string to)
    {
        if (!_records.Remove(from, out var rec)) return;
        _records[to] = rec with { Altar = to };
        Save();
    }

    /// <summary>A team went: its bases have no owner now (their protection stays, for admins only).</summary>
    public void TeamGone(string team)
    {
        var changed = false;
        foreach (var r in _records.Values.Where(r => string.Equals(r.Team, team, StringComparison.OrdinalIgnoreCase)).ToList())
        {
            _records[r.Altar] = r with { Team = null };
            changed = true;
        }
        if (changed) Save();
    }

    private void Save() => CreatureDataFile.Write(file, "bases", [.. _records.Keys.Union(_founders.Keys, StringComparer.OrdinalIgnoreCase).Select(a =>
    {
        var o = new JsonObject { ["altar"] = a };
        if (_founders.TryGetValue(a, out var f))
        {
            o["founder"] = f.SteamId.ToString(CultureInfo.InvariantCulture);
            o["foundedAt"] = f.At;
        }
        if (_records.TryGetValue(a, out var r)) o["record"] = RecordJson(r);
        return (JsonNode)o;
    })]);

    public static JsonObject RecordJson(BaseRecord r) => new()
    {
        ["altar"] = r.Altar, ["team"] = r.Team,
        ["players"] = new JsonArray([.. r.Players.Select(p => (JsonNode)p.ToString(CultureInfo.InvariantCulture))]),
        ["protect"] = r.Protect.ToJson(),
    };

    private static BaseRecord Parse(JsonObject o)
    {
        var altar = CreatureDataFile.OptString(o, "altar") is { } a && Guid.TryParse(a, out var g) ? g.ToString() : throw new AdminError("altar: a GUID");
        var players = o["players"] is JsonArray pa ? pa.Select(Ops.ParseSteamId).ToArray() : [];
        return new BaseRecord(altar, CreatureDataFile.OptString(o, "team"), players, BaseProtect.Off.With(o["protect"] as JsonObject));
    }
}

/// <summary>The base an altar <c>bases_place_altar</c> placed founded: the altar's id, its base's id and the owner record
/// written (null when the request named no owner).</summary>
internal sealed record BaseFounded(string Altar, string Base, BaseRecord? Record);

/// <summary>The game's bases as the protection needs them (Kiln.Bases and Kiln.Spawn in the game; tests use a fake).</summary>
internal interface IBaseWorld
{
    /// <summary>Every base now; null when Kiln.Bases cannot read here (no server world yet).</summary>
    IReadOnlyList<BaseInfo>? All();
    WorldPosition? PositionOf(EntityId entity);
    string? NameOf(BaseInfo b);
    /// <summary>altars_list's rows (Ops.Altars.cs) by the altar's entity, for bases_list's altar lines (pos, level, name);
    /// null when they cannot be read here (no kiln.build).</summary>
    IReadOnlyDictionary<uint, JsonObject>? AltarFacts() => null;
}

/// <summary>Kiln's base members (Kiln.BaseMembers, since 0.2.0-dev.32.16) as Kiln.Admin writes them: by an altar id, an owner
/// of 0 and members, not kept in Kiln's file (bases.json is the record). Tests use a fake.</summary>
internal interface IBaseMembers
{
    /// <summary>The store works here now (<c>bases.members</c> on, a server world's bases read).</summary>
    bool Available { get; }
    /// <summary>The mod id Kiln.Admin's own writes carry (<c>BaseMembership.By</c>).</summary>
    string Self { get; }
    (ulong Owner, IReadOnlyList<ulong> Members, bool Kept, string By)? Get(string altar);
    /// <summary>Writes the altar's members (no owner, not kept by Kiln). Null when done, else why not.</summary>
    string? Set(string altar, IReadOnlyList<ulong> members);
    /// <summary>Takes the altar's members away (none there counts as done). Null when done, else why not.</summary>
    string? Remove(string altar);
}

/// <summary>Keeps a protection zone on each protected base's box (spec 1.5): made, moved when the base changes
/// (<c>BasesChangedEvent</c>, and a check every few seconds since the first rebuild after a start posts nothing),
/// updated when the team's members change, removed when protection is turned off or the base is gone. Records the founder
/// of each altar placed while it runs. Gives each base's owners to Kiln's base members (<paramref name="members"/>), so other
/// mods see them (<c>Bases.MayBuild</c>).</summary>
internal sealed class BaseProtector(IBaseWorld world, BaseStore store, TeamStore teams, Func<long> unixMs, Logger log, IBaseMembers? members = null)
{
    public const int EverySteps = 125;  // ~5 s
    /// <summary>The placement nearest a new altar, this close and this recent, is its founder's.</summary>
    public const double FounderMetres = 4;
    public const long FounderMs = 60_000;

    private readonly Dictionary<string, (IAdminZone Zone, ProtectionZone Spec)> _zones = new(StringComparer.OrdinalIgnoreCase);
    private readonly List<(ulong SteamId, WorldPosition At, long Ms)> _placed = [];
    // altars bases_place_altar placed whose base has not shown yet (by entity), with their owner; and the ones founded
    private sealed record ExpectedAltar((string? Team, ulong[] Players, ulong? Founder)? Owner, Func<EntityId, bool>? Exists);
    private readonly Dictionary<uint, ExpectedAltar> _expected = [];
    private readonly Dictionary<uint, BaseFounded> _founded = [];
    private HashSet<string>? _knownAltars;
    private IReadOnlyList<BaseInfo> _bases = [];
    // the members given to Kiln's base members, by altar, and the last refusal said in the log for each
    private readonly Dictionary<string, ulong[]> _given = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> _refused = new(StringComparer.OrdinalIgnoreCase);
    // the altars whose members another mod wrote (left as they are), and which mod, as said in the log
    private readonly Dictionary<string, string> _others = new(StringComparer.OrdinalIgnoreCase);

    public IReadOnlyList<BaseInfo> Bases => _bases;
    public bool Read { get; private set; }
    public int ZoneCount => _zones.Count;
    public IAdminZone? ZoneOf(string altar) => _zones.TryGetValue(altar, out var z) ? z.Zone : null;
    public ProtectionZone? SpecOf(string altar) => _zones.TryGetValue(altar, out var z) ? z.Spec : null;

    /// <summary>The base that holds this altar id now, or null.</summary>
    public BaseInfo? BaseOfAltar(string altar) =>
        Guid.TryParse(altar, out var g) ? _bases.FirstOrDefault(b => b.Altars.Any(a => a.Id.Value == g)) : null;

    /// <summary><c>bases_place_altar</c> placed this altar (since 0.2.0-dev.32.17): the <see cref="Sync"/> whose read of the bases
    /// first lists it founds its base with <paramref name="owner"/> (record and founder) before anything else of that step
    /// reads the records, and no placement guess names its founder.</summary>
    public void Expect(EntityId altar, (string? Team, ulong[] Players, ulong? Founder)? owner, Func<EntityId, bool>? exists = null)
    {
        _founded.Remove(altar.Value);
        _expected[altar.Value] = new ExpectedAltar(owner, exists);
    }

    /// <summary>The base an expected altar founded, once a <see cref="Sync"/> saw it; null before.</summary>
    public BaseFounded? Founded(EntityId altar) => _founded.GetValueOrDefault(altar.Value);

    /// <summary>Stops tracking an altar that was removed; a timeout alone keeps its owner pending.</summary>
    public void Forget(EntityId altar)
    {
        _expected.Remove(altar.Value);
        _founded.Remove(altar.Value);
    }

    /// <summary>A player placed a prop (a BuildEvent): kept a minute, to name the founder of an altar it turns out to be.</summary>
    public void Placed(ulong steamId, WorldPosition at)
    {
        if (steamId == 0) return;
        var now = unixMs();
        _placed.RemoveAll(p => now - p.Ms > FounderMs);
        if (_placed.Count >= 64) _placed.RemoveAt(0);
        _placed.Add((steamId, at, now));
    }

    /// <summary>Reads the bases and brings every zone in line. Returns false when the bases could not be read.</summary>
    public bool Sync()
    {
        GiveMembers();
        IReadOnlyList<BaseInfo>? bases;
        try
        {
            bases = world.All();
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException)
        {
            bases = null;
        }
        if (bases is null)
        {
            Read = false;
            return false;
        }
        Read = true;
        _bases = bases;
        if (FoundExpected()) GiveMembers();  // the new owners reach Kiln's base members in this same step
        Founders();
        var want = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var r in store.All.Where(r => r.Protect.On))
        {
            if (BaseOfAltar(r.Altar) is not { } b) continue;
            if (ZoneFor(r, b) is not { } spec) continue;
            want.Add(r.Altar);
            if (_zones.TryGetValue(r.Altar, out var have))
            {
                if (have.Spec == spec || Same(have.Spec, spec)) continue;
                have.Zone.Update(spec);
                _zones[r.Altar] = (have.Zone, spec);
                log.Info($"kiln-admin: protected base {Label(b)}: zone updated ({Box(spec)}, {spec.AllowedSteamIds.Count} allowed)");
            }
            else
            {
                try
                {
                    _zones[r.Altar] = (Ops.ZoneFactory(spec), spec);
                    log.Info($"kiln-admin: protected base {Label(b)}: zone on ({Box(spec)}, refuses {spec.Deny}, private {spec.Kinds}, {spec.AllowedSteamIds.Count} allowed)");
                }
                catch (Exception e) when (e is KilnUnavailableException or ArgumentException)
                {
                    log.Warn($"kiln-admin: protected base {Label(b)}: the zone was refused ({e.Message})");
                }
            }
        }
        foreach (var gone in _zones.Keys.Where(k => !want.Contains(k)).ToList())
        {
            _zones[gone].Zone.Dispose();
            _zones.Remove(gone);
            log.Info($"kiln-admin: protected base of altar {gone}: zone removed ({(store.Get(gone) is { Protect.On: true } ? "the base is gone" : "protection off")})");
        }
        return true;
    }

    /// <summary>The zone a protected base needs, or null when it refuses nothing.</summary>
    public ProtectionZone? ZoneFor(BaseRecord r, BaseInfo b)
    {
        var (deny, kinds) = r.Protect.Zone();
        if (deny == GameplayActions.None) return null;
        var allowed = Owners(r);
        return new ProtectionZone
        {
            Name = "base " + (world.NameOf(b) ?? r.Altar), Shape = ZoneShape.Box, Min = b.Min, Max = b.Max, Deny = deny, Kinds = kinds,
            AllowedSteamIds = allowed, AllowAdmins = r.Protect.AllowAdmins,
        };
    }

    /// <summary>The players a base's record names: its team's members, or its players (the zone lets them in).</summary>
    public ulong[] Owners(BaseRecord r) => (r.Team is { } t ? teams.MembersOf(t) : []).Concat(r.Players).Distinct().Order().ToArray();

    /// <summary>Gives each base's owners (<see cref="Owners"/>) to Kiln's base members by the record's altar, when they changed
    /// (and once after each start: Kiln does not keep them, bases.json does). A base with none has its members taken away.
    /// Kiln.Admin writes only where there is no membership or the one there is its own: one another mod wrote (before this
    /// start or since) is never replaced or taken away; that is logged once per altar. A founder grants nothing here
    /// either. Waits while the members are off here; a refusal is logged once and tried again at the next check.</summary>
    private void GiveMembers()
    {
        if (members is null || !members.Available) return;
        var want = new Dictionary<string, ulong[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var r in store.All)
            if (Owners(r) is { Length: > 0 } owners) want[r.Altar] = owners;
        foreach (var (altar, owners) in want)
        {
            var now = members.Get(altar);
            if (now is { } other && !Ours(other))
            {
                Others(altar, other.By);
                _given.Remove(altar);
                continue;
            }
            _others.Remove(altar);
            if (now is not null && _given.TryGetValue(altar, out var had) && had.SequenceEqual(owners)) continue;
            if (Refused(altar, members.Set(altar, owners))) continue;
            _given[altar] = owners;
        }
        foreach (var altar in _given.Keys.Where(a => !want.ContainsKey(a)).ToList())
        {
            // only its own is taken away; another mod's (written since) is left as it is
            if (members.Get(altar) is { } now && Ours(now) && Refused(altar, members.Remove(altar))) continue;
            _given.Remove(altar);
        }
        foreach (var altar in _others.Keys.Where(a => !want.ContainsKey(a)).ToList()) _others.Remove(altar);
    }

    // Kiln.Admin's own: written by it (By) and not kept by Kiln (it never asks Kiln to keep one)
    private bool Ours((ulong Owner, IReadOnlyList<ulong> Members, bool Kept, string By) m) =>
        !m.Kept && string.Equals(m.By, members!.Self, StringComparison.Ordinal);

    private void Others(string altar, string by)
    {
        if (_others.TryGetValue(altar, out var said) && said == by) return;
        _others[altar] = by;
        log.Info($"kiln-admin: base of altar {altar}: its owners were not given to Kiln's base members: the mod {by} wrote that " +
                 "base's members, and another mod's are never replaced (left as they are)");
    }

    private bool Refused(string altar, string? why)
    {
        if (why is null)
        {
            _refused.Remove(altar);
            return false;
        }
        if (!_refused.TryGetValue(altar, out var said) || said != why)
            log.Warn($"kiln-admin: base of altar {altar}: its owners were not given to Kiln's base members ({why}); tried again at the next check");
        _refused[altar] = why;
        return true;
    }

    public void Dispose()
    {
        foreach (var (z, _) in _zones.Values) z.Dispose();
        _zones.Clear();
    }

    // the expected altars this read lists: each founds its base with its owner now (record and founder in one write)
    private bool FoundExpected()
    {
        if (_expected.Count == 0) return false;
        // A player or another mod can remove an altar after its request timed out. Do not leave that entity id's
        // owner waiting forever (or give it to an unrelated base that later reuses the id). Unknown is not gone.
        foreach (var (id, expected) in _expected.ToArray())
        {
            try
            {
                if (expected.Exists?.Invoke(new EntityId(id)) == false) Forget(new EntityId(id));
            }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException
                or FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
            {
                // The prop cannot be read here now: keep the expectation until it can, or a leave event ends it.
            }
        }
        var wrote = false;
        foreach (var b in _bases)
        foreach (var a in b.Altars)
        {
            if (!_expected.TryGetValue(a.Entity.Value, out var expected)) continue;
            var owner = expected.Owner;
            var id = a.Id.ToString();
            _knownAltars?.Add(id);  // placed by an admin: no placement guess names its founder
            BaseRecord? rec = null;
            if (owner is { } o)
            {
                rec = store.Found(id, o.Team, o.Players, o.Founder, unixMs());
                wrote = true;
            }
            // A failed write must stay pending: an event handler's exception may be caught before the op's own
            // next check, and that check must retry (or report the write failure), not answer success without an owner.
            _expected.Remove(a.Entity.Value);
            _founded[a.Entity.Value] = new BaseFounded(id, b.Id.ToString(), rec);
            log.Info($"kiln-admin: Flame Altar {id} (entity {a.Entity}) founded base {b.Id}" + (rec is null ? " with no owner"
                : rec.Team is { } t ? $" for team '{teams.Get(t)?.Name ?? t}'" : $" for {rec.Players.Length} player(s)") +
                (owner?.Founder is { } f ? $", founder {f}" : ""));
        }
        return wrote;
    }

    private void Founders()
    {
        var altars = _bases.SelectMany(b => b.Altars).ToList();
        if (_knownAltars is null)
        {
            // the altars there at the first read were placed before this run: their founder is not known (unless kept)
            _knownAltars = new HashSet<string>(altars.Select(a => a.Id.ToString()), StringComparer.OrdinalIgnoreCase);
            return;
        }
        var now = unixMs();
        foreach (var a in altars)
        {
            var id = a.Id.ToString();
            if (!_knownAltars.Add(id) || store.HasFounder(id)) continue;
            if (world.PositionOf(a.Entity) is not { } at) continue;
            // the placement nearest the altar is the altar's own (a placement is where the piece went); earliest on a tie.
            // Not the latest: a prop someone sets beside a new altar before the bases are read again must not make them
            // its founder.
            var hit = _placed.Where(p => now - p.Ms <= FounderMs && p.At.DistanceTo(at) <= FounderMetres)
                .OrderBy(p => p.At.DistanceTo(at)).ThenBy(p => p.Ms).FirstOrDefault();
            if (hit.SteamId == 0) continue;
            store.SetFounder(id, hit.SteamId, now);
            log.Info($"kiln-admin: Flame Altar {id} placed by {teams.NameOf(hit.SteamId)} ({hit.SteamId}): recorded as its founder");
        }
    }

    private string Label(BaseInfo b) => $"'{world.NameOf(b) ?? b.Id.ToString()}'";

    private static string Box(ProtectionZone z) => $"({z.Min.X:F0}, {z.Min.Y:F0}, {z.Min.Z:F0}) to ({z.Max.X:F0}, {z.Max.Y:F0}, {z.Max.Z:F0})";

    private static bool Same(ProtectionZone a, ProtectionZone b) =>
        a.Name == b.Name && a.Shape == b.Shape && a.Min == b.Min && a.Max == b.Max && a.Deny == b.Deny && a.Kinds == b.Kinds &&
        a.AllowAdmins == b.AllowAdmins && a.AllowedSteamIds.SequenceEqual(b.AllowedSteamIds);

    /// <summary>A base's altar: entity and id, plus altars_list's pos, level and name (K4) where that list has the altar.</summary>
    private static JsonObject AltarLine(BaseAltar a, IReadOnlyDictionary<uint, JsonObject>? facts)
    {
        var o = new JsonObject { ["entity"] = a.Entity.Value, ["id"] = a.Id.ToString() };
        if (facts is null || !facts.TryGetValue(a.Entity.Value, out var f)) return o;
        o["pos"] = f["pos"]?.DeepClone();
        o["level"] = f["level"]?.DeepClone();
        if (f["name"] is { } n) o["name"] = n.DeepClone();
        return o;
    }

    public JsonArray ToJson()
    {
        var list = new JsonArray();
        var shown = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var facts = _bases.Count > 0 ? world.AltarFacts() : null;
        foreach (var b in _bases)
        {
            var r = store.Of(b);
            var key = r?.Altar ?? (b.Altars.Count > 0 ? b.Altars[0].Id.ToString() : b.Id.ToString());
            foreach (var a in b.Altars) shown.Add(a.Id.ToString());
            var founder = b.Altars.Select(a => store.FounderOf(a.Id.ToString())).FirstOrDefault(f => f is not null);
            list.Add(new JsonObject
            {
                ["id"] = b.Id.ToString(), ["present"] = true, ["key"] = key,
                ["altars"] = new JsonArray([.. b.Altars.Select(a => (JsonNode)AltarLine(a, facts))]),
                ["min"] = Ops.Pos(b.Min), ["max"] = Ops.Pos(b.Max), ["name"] = world.NameOf(b),
                ["team"] = r?.Team, ["players"] = new JsonArray([.. (r?.Players ?? []).Select(p => (JsonNode)p.ToString(CultureInfo.InvariantCulture))]),
                ["founder"] = founder?.ToString(CultureInfo.InvariantCulture),
                ["protect"] = (r?.Protect ?? BaseProtect.Off).ToJson(),
                ["zone"] = r is not null && _zones.TryGetValue(r.Altar, out var z) ? new JsonObject { ["id"] = z.Zone.Id, ["active"] = z.Zone.Active } : null,
                ["storage"] = b.StorageCount, ["stations"] = b.StationCount,
            });
        }
        // records whose base is not there now (the altar went, or the world is not read yet)
        foreach (var r in store.All.Where(r => !shown.Contains(r.Altar)))
            list.Add(new JsonObject
            {
                ["id"] = null, ["present"] = false, ["key"] = r.Altar,
                ["altars"] = new JsonArray(new JsonObject { ["entity"] = null, ["id"] = r.Altar }),
                ["team"] = r.Team, ["players"] = new JsonArray([.. r.Players.Select(p => (JsonNode)p.ToString(CultureInfo.InvariantCulture))]),
                ["founder"] = store.FounderOf(r.Altar)?.ToString(CultureInfo.InvariantCulture), ["protect"] = r.Protect.ToJson(), ["zone"] = null,
            });
        return list;
    }
}

internal static partial class Ops
{
    internal static BaseProtector? BaseGuard { get; private set; }

    private sealed class GameBaseWorld : IBaseWorld
    {
        public IReadOnlyList<BaseInfo>? All() => Kiln.Bases.Available ? Kiln.Bases.All : null;
        public WorldPosition? PositionOf(EntityId entity) => Spawn.Inspect(entity)?.Position;
        public string? NameOf(BaseInfo b) => b.Name;
        public IReadOnlyDictionary<uint, JsonObject>? AltarFacts() => AltarFactsNow();
    }

    /// <summary>Kiln.BaseMembers: Kiln.Admin's writes are not kept by Kiln (keep: false), bases.json is their record.</summary>
    private sealed class GameBaseMembers : IBaseMembers
    {
        public bool Available => Kiln.BaseMembers.Available;

        // what Kiln writes as By for Kiln.Admin: its mod id, as seen on its own last write (the mod's context names it)
        public string Self { get; private set; } = "kiln-admin";

        public (ulong Owner, IReadOnlyList<ulong> Members, bool Kept, string By)? Get(string altar)
        {
            try
            {
                return Kiln.BaseMembers.Get(Altar(altar)) is { } m ? (m.Owner, m.Members, m.Kept, m.By) : null;
            }
            catch (KilnUnavailableException)
            {
                return null;
            }
        }

        public string? Set(string altar, IReadOnlyList<ulong> members) => Write(() =>
        {
            var r = Kiln.BaseMembers.Set(Altar(altar), 0, members, keep: false);
            if (r is { Ok: true, Membership: { } m }) Self = m.By;
            return r;
        });

        public string? Remove(string altar) => Write(() => Kiln.BaseMembers.Remove(Altar(altar)), noneIsDone: true);

        private static BaseId Altar(string altar) => new(Guid.Parse(altar));

        private static string? Write(Func<BaseMembershipResult> write, bool noneIsDone = false)
        {
            try
            {
                var r = write();
                return r.Ok || (noneIsDone && r.Refusal == BaseMembershipRefusal.NotFound) ? null : r.Reason ?? r.Refusal.ToString();
            }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or ArgumentException)
            {
                return e.Message;
            }
        }
    }

    internal static BaseProtector RegisterBases(Bridge bridge, Logger log, TeamStore teams, IBaseWorld? world = null, Func<long>? unixMs = null,
        IBaseMembers? members = null, IAltarGame? altars = null)
    {
        world ??= new GameBaseWorld();
        unixMs ??= () => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        var store = new BaseStore(Path.Combine(DataDirectory, "bases.json"));
        store.Load(log);
        var guard = new BaseProtector(world, store, teams, unixMs, log, members ?? new GameBaseMembers());
        BaseGuard = guard;
        BaseBoxOfAltar = altar => guard.BaseOfAltar(altar) is { } b ? (b.Min, b.Max) : null;
        var knownTeams = teams.All.Select(t => t.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        teams.Changed += () =>
        {
            foreach (var gone in knownTeams.Where(id => teams.Get(id) is null).ToList()) store.TeamGone(gone);
            knownTeams = teams.All.Select(t => t.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
            guard.Sync();
        };
        guard.Sync();
        bridge.Register("bases_list", _ =>
        {
            guard.Sync();
            return guard.ToJson();
        });
        // {altar, team?, players?[], founder?, protect?: {on?, build?, kinds?[], transfer?, altar?, allowAdmins?}}
        bridge.Register("bases_set", req =>
        {
            if (!guard.Sync()) throw new AdminError("the bases cannot be read on this server now (Kiln.Bases: stations.read)");
            var altar = Str(req, "altar") is { } a && Guid.TryParse(a, out var g) && g != Guid.Empty ? g.ToString() : throw new AdminError("altar: a Flame Altar's id (a GUID)");
            if (guard.BaseOfAltar(altar) is null && store.Get(altar) is null) throw new AdminError($"no base has the Flame Altar {altar} now");
            var r = store.Set(req, altar, id => teams.Get(id) is not null);
            guard.Sync();
            SyncBaseZones(log);
            log.Info($"kiln-admin: base of altar {altar}: " + (r.Team is { } t ? $"team '{teams.Get(t)?.Name ?? t}'" : r.Players.Length > 0 ? $"{r.Players.Length} player(s)" : "no owner") +
                $", protection {(r.Protect.On ? $"on (build {(r.Protect.Build ? "members only" : "open")}, private {string.Join(",", r.Protect.Kinds)}, transfer {r.Protect.Transfer}, altar {r.Protect.Altar}, admins {r.Protect.AllowAdmins})" : "off")}");
            return guard.ToJson();
        });
        try
        {
            RegisterAltarOps(bridge, log, teams, store, guard, altars);
        }
        catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            log.Info($"bases_place_altar and bases_remove_altar off: a Kiln service they need is not here ({e.GetType().Name})");
        }
        return guard;
    }

    // since 0.2.0-dev.32.17 (KILN-ASK item 2; AltarPlacer in Ops.Altars.cs):
    // bases_place_altar {x, z, y?, yaw?, owner?: {players[], founder?} | {team, founder?}, pastLimit?, dryRun?, item?, from?,
    //   timeoutMs?} -> {ok, refusal, reason, dryRun, entity, altar, base, pos, yaw, half, count, limit, hard, world, pastLimit,
    //   item, displayName, zones, touches, owner, unchecked}
    // bases_remove_altar {altar: id | entity} -> {removed, altar, entity, record, movedTo}
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterAltarOps(Bridge bridge, Logger log, TeamStore teams, BaseStore store, BaseProtector guard, IAltarGame? altars)
    {
        var placer = new AltarPlacer(altars ?? new GameAltars(), store, guard, id => teams.Get(id) is not null, log);
        bridge.RegisterAsync("bases_place_altar", async req =>
        {
            try
            {
                return await placer.Place(req);
            }
            catch (Exception e) when (AltarError(e) is { } a)
            {
                throw a;
            }
        });
        bridge.Register("bases_remove_altar", req =>
        {
            try
            {
                return placer.Remove(req);
            }
            catch (Exception e) when (AltarError(e) is { } a)
            {
                throw a;
            }
        });
    }

    // what the altar ops answer for a service that is not there or refused (a DLL missing: Kiln.Build, Kiln.Map, Kiln.Rules)
    private static AdminError? AltarError(Exception e) => e switch
    {
        FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException =>
            new AdminError($"a Kiln service this op needs is not on this server ({e.GetType().Name}): Flame Altars can't be placed or removed"),
        KilnUnavailableException => new AdminError(e.Message),
        BuildException => new AdminError($"kiln.build: {e.Message}"),
        _ => null,
    };

    /// <summary>The bases' regular check (and the base zones of zones_add with them).</summary>
    internal static void BasesStep(ulong step, Logger log)
    {
        if (BaseGuard is not { } guard || step % BaseProtector.EverySteps != 0) return;
        if (guard.Sync()) SyncBaseZones(log);
    }
}
