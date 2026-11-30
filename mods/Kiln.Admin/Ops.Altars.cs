// SPDX-License-Identifier: MIT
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
