// SPDX-License-Identifier: MIT
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>altars_list (0.2.0-dev.31.32, AlphaNovaLight): the placed Flame Altars, for the admin map's altar layer
/// (docs/kiln/launcher/admin-protocol.md section 8). Each altar is one build zone of Kiln.Build's base list
/// (<see cref="Build.Bases"/>: the altar, the zone's centre and half size, abandoned), with what the other services add
/// where they read here: the altar's base and its own id (Kiln.Blocks' <see cref="Bases.All"/>), the name a player gave
/// it (<see cref="Items.ContainerName"/>), its own position (<see cref="World.Position"/>), its level (the zone's size
/// in the table the game runs with, <see cref="Build.BaseLimits"/>) and the world's Flame level with the altars it
/// allows. A read that is off leaves its fields out; the zones still list. The game keeps no owner or builder of an
/// altar, so there is none to list. Listed on every Kiln.Admin; without Kiln.Build it answers why.</summary>
internal static partial class Ops
{
    /// <summary>One altar of a base (Kiln.Blocks' BaseAltar and its base's id), by the altar's entity.</summary>
    internal sealed record AltarBase(uint Entity, Guid Id, Guid Base);

    /// <summary>What <see cref="AltarsJson"/> lists: the zones, and the optional reads (null where off here).</summary>
    internal sealed record AltarSources(IReadOnlyList<PlayerBase> Zones, IReadOnlyList<AltarBase>? Bases, Func<EntityId, string?>? Name,
        Func<EntityId, WorldPosition?>? Position, int? FlameLevel, int? Limit, IReadOnlyList<AltarSize>? Sizes);

    /// <summary>How far (metres, an axis) a zone's full size may be from a level's in the table and still be that level.</summary>
    private const double LevelSlack = 0.75;

    internal static void RegisterAltars(Bridge bridge, Logger log)
    {
        // - -> {altars[{entity, id?, base?, name?, pos{x,y,z}, center{x,y,z}, half{x,y,z}, level?, abandoned}], flameLevel?, limit?}
        bridge.Register("altars_list", _ =>
        {
            try
            {
                return AltarsNow();
            }
            catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
            {
                throw new AdminError("kiln.build is unavailable on this server build: Flame Altars can't be listed");
            }
        });
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static JsonObject AltarsNow()
    {
        if (!Build.Available) throw new AdminError("kiln.build is unavailable on this server build: Flame Altars can't be listed");
        var zones = Build.Bases;
        var limits = Optional(() => Build.BaseLimits);
        return AltarsJson(new AltarSources(zones, Optional(AltarBasesNow),
            Items.ContainerNamesAvailable ? e => Items.ContainerName(e) : null,
            World.Available ? e => World.Position(e) : null,
            limits?.FlameLevel ?? Optional(() => WorldProgress.Flame?.Level), limits?.EffectiveCount, limits?.EffectiveSizes));
    }

    /// <summary>altars_list's rows by entity, for bases_list (K4); null when they cannot be read here.</summary>
    internal static IReadOnlyDictionary<uint, JsonObject>? AltarFactsNow()
    {
        try
        {
            return AltarRows(AltarsNow());
        }
        catch (Exception e) when (e is AdminError or KilnUnavailableException or InvalidOperationException or NotSupportedException
            or FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            return null;
        }
    }

    internal static Dictionary<uint, JsonObject> AltarRows(JsonObject altarsList)
    {
        var rows = new Dictionary<uint, JsonObject>();
        foreach (var a in altarsList["altars"]?.AsArray() ?? [])
            if (a is JsonObject o && o["entity"] is JsonValue v && v.TryGetValue<uint>(out var e)) rows.TryAdd(e, o);
        return rows;
    }

    /// <summary>Every altar of every base now (Kiln.Blocks; null where kiln.stations reads nothing here).</summary>
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static IReadOnlyList<AltarBase>? AltarBasesNow()
    {
        if (!Bases.Available) return null;
        return [.. Bases.All.SelectMany(b => b.Altars.Select(a => new AltarBase(a.Entity.Value, a.Id.Value, b.Id.Value)))];
    }

    /// <summary>An optional read: null when its service, capability or world is not here (or not this thread's).</summary>
    private static T? Optional<T>(Func<T?> read)
    {
        try
        {
            return read();
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException
            or FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            return default;
        }
    }

    internal static JsonObject AltarsJson(AltarSources s)
    {
        var bases = (s.Bases ?? []).GroupBy(b => b.Entity).ToDictionary(g => g.Key, g => g.First());
        var list = new JsonArray();
        foreach (var z in s.Zones)
        {
            var e = z.Altar;
            var pos = s.Position is { } at ? Optional(() => at(e)) : null;
            var o = new JsonObject
            {
                ["entity"] = e.Value,
                ["pos"] = Pos(pos ?? z.Center),
                ["center"] = Pos(z.Center),
                ["half"] = Vec(z.Half),
                ["level"] = LevelOf(z, s.Sizes),
                ["abandoned"] = z.Abandoned,
            };
            if (bases.TryGetValue(e.Value, out var b))
            {
                o["id"] = b.Id.ToString();
                o["base"] = b.Base.ToString();
            }
            if (s.Name is { } name && Optional(() => name(e)) is { Length: > 0 } n) o["name"] = n;
            list.Add(o);
        }
        return new JsonObject { ["altars"] = list, ["flameLevel"] = s.FlameLevel, ["limit"] = s.Limit };
    }

    /// <summary>The altar level whose full size in the table is this zone's (twice its half size, x and z); null when no
    /// level or more than one has it (the game's levels 4 and 5 share 160 m).</summary>
    private static int? LevelOf(PlayerBase z, IReadOnlyList<AltarSize>? sizes)
    {
        if (sizes is null) return null;
        var hits = sizes.Where(l => Math.Abs(l.Size.X - 2 * z.Half.X) <= LevelSlack && Math.Abs(l.Size.Z - 2 * z.Half.Z) <= LevelSlack)
            .Select(l => l.AltarLevel).Distinct().ToList();
        return hits.Count == 1 ? hits[0] : null;
    }
}

/// <summary>What bases_place_altar and bases_remove_altar ask of the game (Kiln.Build, Kiln.Content, Kiln.Map and Kiln.Rules
/// in the game; tests use a fake). Since 0.2.0-dev.32.17.</summary>
internal interface IAltarGame
{
    /// <summary>Why an altar cannot be checked or placed here now (no kiln.build, the game's placement checks off on this
    /// build, no game data); null when it can. Placing's only: removing asks <see cref="RemoveOff"/>.</summary>
    string? Off();

    /// <summary>Why a standing altar cannot be removed here now (no kiln.build: <see cref="Remove"/> and <see cref="Exists"/>
    /// are its prop removal and prop read); null when it can. Not the placement checks or the item data: only placing uses
    /// them. Since 0.2.0-dev.32.18.</summary>
    string? RemoveOff();

    /// <summary>The item that founds the base: <paramref name="item"/> (a name, <c>0x</c> id or GUID) when given, else the
    /// first item whose data says <c>equipment.requiresAltarSlot</c>. Null when there is none.</summary>
    string? AltarItem(string? item);

    /// <summary>The game's placement checks of the item at the spot (<see cref="Build.CheckPlacement"/>).</summary>
    PlacementCheck Check(string item, WorldPosition at, Quaternion rotation);

    /// <summary>The ground's height at (x, z): the map's ground search (the one of <c>MapActionRequest.FindGroundAsync</c>,
    /// from <paramref name="from"/> or its own start); null when it found none in time.</summary>
    Task<double?> Ground(double x, double z, double? from, TimeSpan timeout);

    /// <summary>Loads the voxel tiles under the box; false when they did not load in time.</summary>
    Task<bool> Load(WorldPosition min, WorldPosition max, TimeSpan timeout);

    /// <summary>Whether simulated water stands in the box; null when it cannot be read here.</summary>
    bool? Water(WorldPosition min, WorldPosition max);

    /// <summary>The world's altars now: the game's count and limit, its base structures, the altars that are not abandoned
    /// and the level-1 build zone's full size.</summary>
    AltarCounts Counts();

    /// <summary>Places the item (a Kiln prop place with the flags an altar needs); <see cref="EntityId.None"/> when refused.</summary>
    EntityId Place(string item, WorldPosition at, Quaternion rotation);

    /// <summary>Removes the altar; false when it is not there or the removal was refused.</summary>
    bool Remove(EntityId altar);

    /// <summary>Whether the entity is still a placed prop.</summary>
    bool Exists(EntityId entity);

    /// <summary>Completes at the next server step, on the tick thread.</summary>
    Task NextStep();
}

/// <summary>The world's altars as bases_place_altar answers and checks them; -1 (null for the size) where a read is off.</summary>
/// <param name="Count">The game's own altar count (<see cref="BaseLimits.CurrentAltars"/>: the altars it counts against its
/// limit, after any left out with <c>AltarClasses</c>' Uncounted).</param>
/// <param name="Limit">The altar limit at the world's Flame level as the game runs it (<see cref="BaseLimits.EffectiveCount"/>).</param>
/// <param name="Hard">The game's base structures (<see cref="AltarRoom.Hard"/>: the reservation slots its placement walks).</param>
/// <param name="World">The altars placed in the world that are not abandoned (<see cref="Build.Bases"/>).</param>
/// <param name="LevelOneSize">The build zone's full size at altar level 1 in the table the game runs with.</param>
internal sealed record AltarCounts(int Count, int Limit, int Hard, int World, Vector3? LevelOneSize);

/// <summary>A <c>bases_place_altar</c> request: <c>{x, z, y?, yaw?, owner?, pastLimit?, dryRun?, item?, from?, timeoutMs?}</c>.</summary>
internal sealed record AltarPlaceRequest(double X, double Z, double? Y, double Yaw, JsonObject? Owner, bool PastLimit, bool DryRun,
    string? Item, double? From, TimeSpan Timeout)
{
    /// <summary>The wait for the ground, the tiles and the new base when the request names none. Not a limit: any longer
    /// <c>timeoutMs</c> is the caller's choice.</summary>
    public const int DefaultTimeoutMs = 10_000;

    public static AltarPlaceRequest Parse(JsonObject req)
    {
        var ms = req["timeoutMs"] is null ? DefaultTimeoutMs : Ops.Number(req, "timeoutMs");
        // only what means nothing is refused: no wait at all, or more than a TimeSpan holds (its own format's limit)
        if (!(ms > 0) || ms > TimeSpan.MaxValue.TotalMilliseconds) throw new AdminError("timeoutMs: a number of milliseconds above 0");
        var owner = req["owner"] switch
        {
            null => null,
            JsonObject o => o,
            _ => throw new AdminError("owner: {players: [SteamID64...], founder?} or {team, founder?}"),
        };
        return new AltarPlaceRequest(Ops.Number(req, "x"), Ops.Number(req, "z"), req["y"] is null ? null : Ops.Number(req, "y"),
            req["yaw"] is null ? 0 : Ops.Number(req, "yaw"), owner, CreatureDataFile.Bool(req, "pastLimit", false),
            CreatureDataFile.Bool(req, "dryRun", false), CreatureDataFile.OptString(req, "item"),
            req["from"] is null ? null : Ops.Number(req, "from"), TimeSpan.FromMilliseconds(ms));
    }

    /// <summary>The rotation about the vertical axis, as build_prop_place turns a prop (yaw in degrees).</summary>
    public Quaternion Rotation => Quaternion.CreateFromAxisAngle(Vector3.UnitY, (float)(Yaw * Math.PI / 180));
}

/// <summary>bases_place_altar and bases_remove_altar (since 0.2.0-dev.32.17, Kilnwarden's KILN-ASK item 2): a Flame Altar
/// placed where the game's own placement checks allow it, its base founded with its owner in the server step the base first
/// shows (<see cref="BaseProtector.Expect"/>), and taken away again with its owner record.</summary>
/// <remarks>The checks, in this order, each a refusal code: <c>no_ground</c> (no y and the ground search found none),
/// <c>outside</c> (a corner of the placement box outside the playable area) and <c>no_build</c> (the no-build zones the item's
/// <c>checkInhibitBuild</c> names): the game's own zone checks (<see cref="Build.CheckPlacement"/>); <c>water</c> (water in
/// the placement box for an item that does not allow it; the Flame Altar allows it); <c>limit</c> (the game's count at its
/// limit; <c>pastLimit</c> is the admin's choice to place past it); <c>game_limit</c> (the world's altars at the game's base
/// structures, not with <c>pastLimit</c>: the game's base grouping keeps that many areas, docs/re/build.md sections 12 and
/// 14; only while the running limit is not above them: a mod that raised it past them lets players past them too);
/// <c>unloaded</c> (the voxel tiles under the altar did not load). Not refused: a base the new zone touches (the game merges
/// overlapping zones into one base; listed as <c>touches</c>). Not checked (listed as <c>unchecked</c>): the slope (the
/// cursor's on a client), the Shroud, and what a player's cursor checks for the player (reach, permission, materials,
/// enemies near, what occupies the spot).</remarks>
internal sealed class AltarPlacer(IAltarGame game, BaseStore store, BaseProtector guard, Func<string, bool> teamExists, Logger log)
{
    /// <summary>What the game's own checks are not run for here (the answer's <c>unchecked</c>).</summary>
    public static readonly string[] Unchecked = ["slope", "shroud", "player"];

    public async Task<JsonObject> Place(JsonObject req)
    {
        var r = AltarPlaceRequest.Parse(req);
        if (game.Off() is { } off) throw new AdminError(off);
        guard.Sync();  // the bases now, for the answer's touches
        // the owner is checked before anything is placed, so a base is never founded with an owner then refused
        var owner = r.Owner is null ? ((string? Team, ulong[] Players, ulong? Founder)?)null : BaseStore.ParseOwner(r.Owner, teamExists);
        var item = game.AltarItem(r.Item) ?? throw new AdminError(r.Item is null
            ? "no item of this game's data founds a base (equipment.requiresAltarSlot)" : $"no item '{r.Item}'");
        var rot = r.Rotation;
        var y = r.Y;
        if (y is null)
        {
            y = await game.Ground(r.X, r.Z, r.From, r.Timeout);
            if (y is null)
                return Answer(r, item, null, new WorldPosition(r.X, 0, r.Z), "no_ground",
                    $"no ground was found at ({r.X:0.##}, {r.Z:0.##}) within {r.Timeout.TotalMilliseconds:0} ms (none in the column, or its voxel tiles did not load)");
        }
        var at = new WorldPosition(r.X, y.Value, r.Z);
        var check = game.Check(item, at, rot);
        if (!check.RequiresAltarSlot)
            throw new AdminError($"the item {check.Item} founds no base (its equipment.requiresAltarSlot is false): place it with build_prop_place");
        if (Refusal(r, check) is { } refused) return Answer(r, item, check, at, refused.Code, refused.Why);
        if (!await game.Load(check.BoundsMin, check.BoundsMax, r.Timeout))
            return Answer(r, item, check, at, "unloaded", $"the voxel tiles under the altar did not load within {r.Timeout.TotalMilliseconds:0} ms");
        if (r.DryRun) return Answer(r, item, check, at, null, null);
        var e = game.Place(item, at, rot);
        if (e.IsNone) throw new AdminError("the altar was not placed (kiln.build or a mod's BuildEditingEvent handler refused it)");
        // from here on the altar stands: a throw records the request's owner or takes the altar away again, never neither
        BaseFounded? founded = null;
        try
        {
            log.Info($"kiln-admin: Flame Altar {check.Item} placed at ({at.X:0.##}, {at.Y:0.##}, {at.Z:0.##}): entity {e}" +
                     (r.PastLimit ? " (past the altar limit: the admin's choice)" : ""));
            guard.Expect(e, owner, game.Exists);
            // the base shows a step or more after the altar's entity: each step reads the bases; the one that first lists
            // the altar founds the base with its owner (BaseProtector.Sync), and this answers
            var until = Until(DateTime.UtcNow, r.Timeout);
            while (true)
            {
                await game.NextStep();
                guard.Sync();
                if ((founded = guard.Founded(e)) is not null || DateTime.UtcNow >= until) break;
            }
            if (founded is null)
            {
                log.Warn($"kiln-admin: Flame Altar entity {e}: its base did not show within {r.Timeout.TotalMilliseconds:0} ms; " +
                         "its base gets the request's owner when it shows");
            }
            return Answer(r, item, check, at, null, null, e, founded);
        }
        catch (Exception x)
        {
            throw AfterPlaced(e, owner, founded ?? guard.Founded(e), x);
        }
    }

    // now + the request's wait, held inside DateTime's range (years 1 to 9999: the format's limit, not Kiln's), as
    // Build.Load holds its own: a timeoutMs past the year 9999 (KAP takes any a TimeSpan holds) is a deadline never reached.
    // Before 0.2.0-dev.32.18 it threw ArgumentOutOfRangeException here, after the altar was placed.
    private static DateTime Until(DateTime now, TimeSpan wait) =>
        wait >= DateTime.MaxValue - now ? DateTime.MaxValue : wait <= DateTime.MinValue - now ? DateTime.MinValue : now + wait;

    /// <summary>What a throw after the altar was placed answers (since 0.2.0-dev.32.18; before, the altar stayed and the
    /// caller got the bare error). Its base founded: the owner is recorded, and the error says so. Not founded yet: the
    /// altar is taken away again and nothing is left (an altar gone after a removal that threw counts as taken away); when
    /// it cannot be (a mod refused, or the removal threw and the altar is still there or cannot be read), it stays expected,
    /// so the bases check that first lists it founds its base with the request's owner.</summary>
    private AdminError AfterPlaced(EntityId e, (string? Team, ulong[] Players, ulong? Founder)? owner, BaseFounded? founded, Exception x)
    {
        var why = x is AdminError ? x.Message : $"{x.GetType().Name}: {x.Message}";
        if (founded is not null)
            return new AdminError($"the Flame Altar {founded.Altar} was placed and its base {founded.Base} founded" +
                                  (founded.Record is null ? "" : " with its owner") + $", then the request failed ({why})");
        var removed = false;
        try
        {
            removed = game.Remove(e);
        }
        catch (Exception)
        {
            // the game failed part way: whether the altar went is read below
        }
        try
        {
            // refused, or the removal threw (perhaps after the altar went): gone counts as removed, so no expectation is
            // left for an entity that is not there; one that cannot be read stays expected below
            removed = removed || !game.Exists(e);
        }
        catch (Exception)
        {
            // unknown: it stays expected below
        }
        if (removed)
        {
            guard.Forget(e);
            log.Warn($"kiln-admin: Flame Altar entity {e}: removed again after the request failed ({why})");
            return new AdminError($"the Flame Altar was placed, then removed again, so nothing is left ({why})");
        }
        guard.Expect(e, owner, game.Exists);
        log.Warn($"kiln-admin: Flame Altar entity {e}: the request failed ({why}) and the altar could not be removed; " +
                 "its base gets the request's owner when it shows");
        return new AdminError($"the Flame Altar (entity {e}) was placed and could not be removed again: its base gets the " +
                              $"request's owner when it shows ({why})");
    }

    /// <summary>The first refusal of the checks that need no tiles, in the answer's order.</summary>
    private (string Code, string Why)? Refusal(AltarPlaceRequest r, PlacementCheck check)
    {
        if (check.Refused.HasFlag(PlacementZones.OutsidePlayableArea)) return ("outside", "a corner of the altar's placement box is outside the world's playable area");
        if ((check.Refused & (PlacementZones.NoBuild | PlacementZones.NoBuildStrict)) != 0)
            return ("no_build", $"the spot is in a no-build zone ({(check.Refused.HasFlag(PlacementZones.NoBuildStrict) ? "one the game keeps around NPCs" : "the world's")})");
        if (!check.WaterAllowed && game.Water(check.BoundsMin, check.BoundsMax) == true) return ("water", "the item does not allow water and the spot has water");
        var c = game.Counts();
        if (!r.PastLimit)
        {
            if (c.Count < 0 || c.Limit < 0)
                throw new AdminError("the game's altar count or limit cannot be read on this server now (Build.BaseLimits); pastLimit: true places without that check");
            if (c.Count >= c.Limit) return ("limit", $"the world has {c.Count} altars counted, the limit at its Flame level is {c.Limit} (pastLimit: true places past it)");
        }
        // a correctness limit, not a Kiln cap: past the game's base structures its base grouping has no area left
        // (docs/re/build.md sections 12 and 14); a running limit above them is a mod's choice the game follows
        if (c.Hard > 0 && c.World >= c.Hard && !(c.Limit > c.Hard))
            return ("game_limit", $"the world has {c.World} altars, the game keeps {c.Hard} bases at most");
        return null;
    }

    private JsonObject Answer(AltarPlaceRequest r, string item, PlacementCheck? check, WorldPosition at, string? refusal, string? why,
        EntityId entity = default, BaseFounded? founded = null)
    {
        var c = game.Counts();
        var half = c.LevelOneSize is { } size ? size / 2 : (Vector3?)null;
        var o = new JsonObject
        {
            ["ok"] = refusal is null, ["refusal"] = refusal, ["reason"] = why, ["dryRun"] = r.DryRun,
            ["entity"] = entity.IsNone ? null : entity.Value, ["altar"] = founded?.Altar, ["base"] = founded?.Base,
            ["pos"] = Ops.Pos(at), ["yaw"] = r.Yaw,
            ["half"] = half is { } h ? new JsonObject { ["x"] = h.X, ["y"] = h.Y, ["z"] = h.Z } : null,
            ["count"] = c.Count < 0 ? null : c.Count, ["limit"] = c.Limit < 0 ? null : c.Limit, ["hard"] = c.Hard < 0 ? null : c.Hard,
            ["world"] = c.World < 0 ? null : c.World, ["pastLimit"] = r.PastLimit,
            ["item"] = check?.Item ?? item, ["displayName"] = check?.DisplayName,
            ["zones"] = check is null ? null : ZoneNames(check.Zones),
            ["touches"] = half is { } th ? Touches(at, th, entity) : null,
            ["owner"] = founded?.Record is { } rec ? BaseStore.RecordJson(rec) : null,
            ["unchecked"] = new JsonArray([.. Unchecked.Select(u => (JsonNode)u)]),
        };
        return o;
    }

    private static JsonArray ZoneNames(PlacementZones z)
    {
        var a = new JsonArray();
        if (z.HasFlag(PlacementZones.NoBuild)) a.Add("no_build");
        if (z.HasFlag(PlacementZones.NoBuildStrict)) a.Add("no_build_strict");
        if (z.HasFlag(PlacementZones.OutsidePlayableArea)) a.Add("outside");
        return a;
    }

    // the bases whose box the new altar's level-1 zone (centred on it) overlaps or touches: the game makes them one base
    private JsonArray Touches(WorldPosition at, Vector3 half, EntityId self)
    {
        var list = new JsonArray();
        foreach (var b in guard.Bases)
        {
            if (b.Altars.Any(a => a.Entity == self && !self.IsNone)) continue;
            if (at.X + half.X < b.Min.X || at.X - half.X > b.Max.X || at.Y + half.Y < b.Min.Y || at.Y - half.Y > b.Max.Y ||
                at.Z + half.Z < b.Min.Z || at.Z - half.Z > b.Max.Z) continue;
            list.Add(new JsonObject
            {
                ["base"] = b.Id.ToString(), ["altars"] = new JsonArray([.. b.Altars.Select(a => (JsonNode)a.Id.ToString())]),
                ["owned"] = store.Of(b) is not null,
            });
        }
        return list;
    }

    /// <summary><c>bases_remove_altar {altar}</c>: <c>altar</c> is the altar's id (a GUID) or its entity. Removes the altar
    /// and its owner record and founder together; when the altar's base keeps other altars and its record was the base's,
    /// the record moves to the next of them (the base keeps its owner). An altar already gone has its record removed.</summary>
    /// <remarks>Asks only for what it uses (since 0.2.0-dev.32.18; in 0.2.0-dev.32.17 it refused whenever placing could not
    /// run, <c>build.placement</c> off included): a read of the bases now (which base holds the altar, its id and entity,
    /// whose record is the base's; without it the op is an error and removes nothing), Kiln.Admin's own base store, and for
    /// an altar still standing kiln.build's prop removal (<see cref="IAltarGame.RemoveOff"/>). Not the game's placement
    /// checks or the item data. Its own errors all come before anything is removed or forgotten, so each is a refusal
    /// (<see cref="AdminError.Refused"/>, KAP code <c>refused</c>: nothing changed); an exception (from the game, above all
    /// while removing, a Kiln service, or the record's write) stays <c>op_failed</c> (the altar may be gone already).</remarks>
    public JsonObject Remove(JsonObject req)
    {
        var g = Guid.Empty;
        var d = 0d;
        var byId = req["altar"] is JsonValue v && v.TryGetValue<string>(out var s) && Guid.TryParse(s, out g) && g != Guid.Empty;
        if (!byId && !(req["altar"] is JsonValue n && n.TryGetValue<double>(out d) && d >= 1 && d <= uint.MaxValue && d == Math.Floor(d)))
            throw new AdminError("altar: a Flame Altar's id (a GUID) or its entity", refused: true);
        // an older read is not enough: an altar it lists may be gone, one it lacks may stand, and the base may have merged or split
        if (!guard.Sync())
            throw new AdminError("the bases cannot be read on this server now (Kiln.Bases: stations.read), so the Flame Altar's " +
                                 "base and owner record are not known: nothing was removed", refused: true);
        string? id;
        EntityId entity = default;
        BaseInfo? b;
        if (byId)
        {
            id = g.ToString();
            b = guard.BaseOfAltar(id);
            if (b?.Altars.FirstOrDefault(a => a.Id.Value == g) is { } found) entity = found.Entity;
        }
        else
        {
            entity = new EntityId((uint)d);
            b = guard.Bases.FirstOrDefault(x => x.Altars.Any(a => a.Entity == entity));
            id = b?.Altars.First(a => a.Entity == entity).Id.ToString();
        }
        // a standing altar (an entity to read or remove) is kiln.build's prop; the record of one already gone is the store's
        if (!entity.IsNone && game.RemoveOff() is { } off) throw new AdminError(off, refused: true);
        if (id is null && !game.Exists(entity)) throw new AdminError($"no Flame Altar has the entity {entity} now", refused: true);
        if (id is not null && b is null && store.Get(id) is null && !store.HasFounder(id))
            throw new AdminError($"no base has the Flame Altar {id} now", refused: true);
        var removed = false;
        if (!entity.IsNone)
        {
            removed = game.Remove(entity);
            // refused (a mod's BuildEditingEvent handler, before kiln.build changed anything): the altar stays, and so does its
            // record. An exception from the game here is op_failed instead: the altar may be gone already
            if (!removed && game.Exists(entity))
                throw new AdminError($"the Flame Altar {id ?? entity.ToString()} was not removed (a mod refused it)", refused: true);
            // gone now, so nothing waits for its base: bases_place_altar may still expect it (a failure after placing whose
            // removal a mod refused), and a later base that lists this entity must not be founded with that request's owner
            guard.Forget(entity);
        }
        string? movedTo = null;
        var record = false;
        if (id is not null)
        {
            var rec = store.Get(id);
            var next = b?.Altars.Select(a => a.Id.ToString()).FirstOrDefault(a => !string.Equals(a, id, StringComparison.OrdinalIgnoreCase));
            if (rec is not null && b is not null && next is not null && ReferenceEquals(store.Of(b), rec) && store.Get(next) is null)
            {
                store.Move(id, next);
                movedTo = next;
            }
            record = store.Remove(id) || movedTo is not null;
        }
        guard.Sync();
        log.Info($"kiln-admin: Flame Altar {id ?? entity.ToString()}{(removed ? " removed" : " (already gone)")}" +
                 (movedTo is not null ? $"; its base's owner record moved to altar {movedTo}" : record ? "; its owner record removed" : ""));
        return new JsonObject
        {
            ["removed"] = removed, ["altar"] = id, ["entity"] = entity.IsNone ? null : entity.Value, ["record"] = record, ["movedTo"] = movedTo,
        };
    }
}

/// <summary>The game behind bases_place_altar (Kiln.Build's placement checks and props, Kiln.Content's item data, Kiln.Map's
/// ground search, Kiln.Rules' base structures) and bases_remove_altar (Kiln.Build's props only). Every read that is off here
/// answers as off; a missing service DLL is caught by the op.</summary>
internal sealed class GameAltars : IAltarGame
{
    private string? _item;  // the item found by its data, checked again at each use

    [MethodImpl(MethodImplOptions.NoInlining)]
    public string? Off()
    {
        if (!Build.Available) return "kiln.build is unavailable on this server build: Flame Altars can't be placed";
        if (!Build.PlacementAvailable) return $"the game's placement checks are off on this server build ({Build.PlacementCapability}: {Capabilities.Why(Build.PlacementCapability)})";
        if (!Content.GameDataAvailable) return "kiln.gamedata is unavailable: the altar's item data can't be read";
        return null;
    }

    // Build.RemoveProp and Build.Prop need kiln.build and nothing more (capability kiln.build; native prop_remove)
    [MethodImpl(MethodImplOptions.NoInlining)]
    public string? RemoveOff() => Build.Available ? null : "kiln.build is unavailable on this server build: Flame Altars can't be removed";

    [MethodImpl(MethodImplOptions.NoInlining)]
    public string? AltarItem(string? item)
    {
        if (item is not null) return Content.ItemData.Get(item)?.Name;
        if (_item is not null && Founds(Content.ItemData.Get(_item))) return _item;
        _item = null;
        foreach (var e in Content.ItemData)
            if (Founds(e)) return _item = e.Name;
        return null;
    }

    private static bool Founds(GameDataEntry? e)
    {
        try
        {
            return e is not null && e.Get("equipment.requiresAltarSlot").Bool;
        }
        catch (Exception x) when (x is KeyNotFoundException or ArgumentException or KilnUnavailableException or InvalidOperationException)
        {
            return false;  // an item without the field
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    public PlacementCheck Check(string item, WorldPosition at, Quaternion rotation) => Build.CheckPlacement(item, at, rotation);

    [MethodImpl(MethodImplOptions.NoInlining)]
    public async Task<double?> Ground(double x, double z, double? from, TimeSpan timeout)
    {
        // a map action's own search (Kiln.Map): rays down the column, one load of it when needed
        var spot = new MapActionRequest("bases_place_altar", "kiln-admin", EntityId.None, "", 0, new WorldPosition(x, 0, z), null, null);
        var g = from is { } f ? await spot.FindGroundAsync(f, timeout) : await spot.FindGroundAsync(timeout: timeout);
        return g?.Y;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    public Task<bool> Load(WorldPosition min, WorldPosition max, TimeSpan timeout) => Build.Load(Build.BoxBetween(min, max), timeout);

    [MethodImpl(MethodImplOptions.NoInlining)]
    public bool? Water(WorldPosition min, WorldPosition max)
    {
        if (!Kiln.Water.Available) return null;
        var box = Build.BoxBetween(min, max);
        for (var x = box.X; x < box.X + box.SizeX; x++)
        for (var z = box.Z; z < box.Z + box.SizeZ; z++)
        {
            var col = Kiln.Water.Column(x, z, box.Y, box.Y + box.SizeY);
            if (!col.Ok) return null;
            if (col.Units.Any(u => u > 0)) return true;
        }
        return false;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    public AltarCounts Counts()
    {
        var limits = Optional(() => Build.BaseLimits);
        var hard = Optional(HardNow) ?? -1;
        var world = Optional(() => (int?)Build.Bases.Count(z => !z.Abandoned)) ?? -1;
        var one = limits?.EffectiveSizes.FirstOrDefault(s => s.AltarLevel == 1)?.Size;
        return new AltarCounts(limits?.CurrentAltars ?? -1, limits?.EffectiveCount ?? -1, hard, world, one);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static int? HardNow() => AltarClasses.Room().Hard is var h and > 0 ? h : null;

    [MethodImpl(MethodImplOptions.NoInlining)]
    public EntityId Place(string item, WorldPosition at, Quaternion rotation) =>
        // InBases: an altar may go where another base's zone reaches (the game merges them); AllowAltars: it founds a base
        Build.PlaceProp(item, at, rotation, 0, new BuildOptions { Flags = BuildFlags.AllowAltars | BuildFlags.InBases, Label = "admin altar" });

    [MethodImpl(MethodImplOptions.NoInlining)]
    public bool Remove(EntityId altar) => Build.RemoveProp(altar, new BuildOptions { Label = "admin remove altar" });

    [MethodImpl(MethodImplOptions.NoInlining)]
    public bool Exists(EntityId entity) => Build.Prop(entity) is not null;

    public async Task NextStep() => await Ops.TickThread();

    private static T? Optional<T>(Func<T?> read)
    {
        try
        {
            return read();
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException or BuildException
            or FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            return default;
        }
    }
}
