// SPDX-License-Identifier: MIT
// Fakes for lane B4's rules (teams, PvP, bases, locked objects, zones): Kiln.PlayerHostility, Kiln.Gameplay's zones and
// object protections, Kiln.Bases and Kiln.Spawn, players for the /team commands. Each records what was asked of it.
using System.Text.Json.Nodes;

namespace Kiln.Admin.Tests;

internal sealed class HostilityFake : IHostility
{
    public bool Available { get; set; } = true;
    public string? Reason => Available ? null : "combat.pvp is off (test)";
    public readonly Dictionary<EntityId, int> Groups = [];
    public readonly HashSet<(int, int)> Pairs = [];
    public int Clears, Calls;

    public void SetGroup(EntityId player, int group)
    {
        Calls++;
        if (group == 0) Groups.Remove(player);
        else Groups[player] = group;
    }

    public void SetHostile(int a, int b, bool hostile)
    {
        Calls++;
        var k = a <= b ? (a, b) : (b, a);
        if (hostile) Pairs.Add(k);
        else Pairs.Remove(k);
    }

    public void Clear()
    {
        Clears++;
        Groups.Clear();
        Pairs.Clear();
    }

    /// <summary>Kiln's effective rule (spec 3.4): both have a group, they differ, and the pair is declared.</summary>
    public bool Hostile(EntityId a, EntityId b) =>
        a != b && Groups.TryGetValue(a, out var ga) && Groups.TryGetValue(b, out var gb) && Pairs.Contains(ga <= gb ? (ga, gb) : (gb, ga));
}

internal sealed class ZoneFake(ProtectionZone zone, uint id) : IAdminZone
{
    public ProtectionZone Zone { get; private set; } = zone;
    public uint Id => id;
    public bool Disposed { get; private set; }
    public int Updates { get; private set; }
    public bool Active => !Disposed;
    public void Update(ProtectionZone z)
    {
        Zone = z;
        Updates++;
    }
    public void Dispose() => Disposed = true;
}

internal sealed class ZoneFactoryFake
{
    private uint _next = 100;
    public readonly List<ZoneFake> Made = [];
    public IAdminZone Make(ProtectionZone z)
    {
        var f = new ZoneFake(z, ++_next);
        Made.Add(f);
        return f;
    }
    public IEnumerable<ZoneFake> Live => Made.Where(z => !z.Disposed);
}

internal sealed class BaseWorldFake : IBaseWorld
{
    public List<BaseInfo>? Bases = [];
    public readonly Dictionary<EntityId, WorldPosition> Positions = [];
    public readonly Dictionary<BaseId, string> Names = [];
    public IReadOnlyList<BaseInfo>? All() => Bases;
    public WorldPosition? PositionOf(EntityId entity) => Positions.TryGetValue(entity, out var p) ? p : null;
    public string? NameOf(BaseInfo b) => Names.GetValueOrDefault(b.Id);
    /// <summary>altars_list's rows by entity (null: not readable here).</summary>
    public Dictionary<uint, JsonObject>? Altars;
    public IReadOnlyDictionary<uint, JsonObject>? AltarFacts() => Altars;

    public static BaseInfo Base(Guid altar, uint entity, WorldPosition min, WorldPosition max, params (Guid Id, uint Entity)[] more) =>
        new(new BaseId(new[] { altar }.Concat(more.Select(m => m.Id)).Min()), 0,
            [new BaseAltar(new EntityId(entity), new BaseId(altar)), .. more.Select(m => new BaseAltar(new EntityId(m.Entity), new BaseId(m.Id)))],
            min, max, 0, 0, 1, 0);
}

/// <summary>Kiln's base members (Kiln.BaseMembers) as Kiln.Admin writes them: what it holds per altar, the writes made.</summary>
internal sealed class BaseMembersFake : IBaseMembers
{
    public bool Available { get; set; } = true;
    public string Self => "kiln-admin";
    public readonly Dictionary<string, (ulong Owner, IReadOnlyList<ulong> Members, bool Kept, string By)> Records = new(StringComparer.OrdinalIgnoreCase);
    /// <summary>Set: every write is refused with this reason.</summary>
    public string? Refuse;
    public int Writes;

    public (ulong Owner, IReadOnlyList<ulong> Members, bool Kept, string By)? Get(string altar) => Records.TryGetValue(altar, out var r) ? r : null;

    public string? Set(string altar, IReadOnlyList<ulong> members)
    {
        Writes++;
        if (Refuse is { } why) return why;
        Records[altar] = (0, members.ToArray(), false, Self);
        return null;
    }

    public string? Remove(string altar)
    {
        Writes++;
        if (Refuse is { } why) return why;
        Records.Remove(altar);
        return null;
    }
}

internal sealed class ObjectFake(ProtectedObject value, uint id) : IAdminObject
{
    public ProtectedObject Object { get; private set; } = value;
    public uint Id => id;
    public bool Disposed { get; private set; }
    public bool Gone { get; set; }
    public bool Active => !Disposed && !Gone;
    public void Update(ProtectedObject v) => Object = v;
    public void Dispose() => Disposed = true;
}

internal sealed class ObjectWorldFake : IObjectWorld
{
    public readonly Dictionary<EntityId, (Guid Template, string? Name, WorldPosition Position)> Entities = [];
    public readonly List<ObjectFake> Made = [];
    private uint _next = 1;
    public bool Down;
    /// <summary>Set: Kiln.Gameplay refuses every protection (a player, a stale entity).</summary>
    public bool Refuse;

    public (Guid Template, string? Name, WorldPosition Position)? Inspect(EntityId entity) => Entities.TryGetValue(entity, out var e) ? e : null;

    public IReadOnlyList<EntityId> Find(Guid template, WorldPosition near, double radius)
    {
        if (Down) throw new InvalidOperationException("no server world (test)");
        return [.. Entities.Where(e => e.Value.Template == template && e.Value.Position.DistanceTo(near) <= radius)
            .OrderBy(e => e.Value.Position.DistanceTo(near)).Select(e => e.Key)];
    }

    public IAdminObject Protect(ProtectedObject value)
    {
        if (Refuse || !Entities.ContainsKey(value.Entity)) throw new ArgumentException("not an entity (test)");
        var o = new ObjectFake(value, ++_next);
        Made.Add(o);
        return o;
    }

    public IEnumerable<ObjectFake> Live => Made.Where(o => !o.Disposed);
}

internal sealed class TeamChatFake : ITeamChat
{
    public readonly Dictionary<ulong, string> Online = [];
    public readonly List<(ulong To, string Text)> Told = [];
    public bool Tell(ulong steamId, string text)
    {
        if (!Online.ContainsKey(steamId)) return false;
        Told.Add((steamId, text));
        return true;
    }
    (ulong SteamId, string Name)? ITeamChat.Online(string who) =>
        Online.Where(p => p.Value.Equals(who.Trim(), StringComparison.OrdinalIgnoreCase) || p.Key.ToString() == who.Trim())
            .Select(p => ((ulong, string)?)(p.Key, p.Value)).FirstOrDefault();
    public bool IsOnline(ulong steamId) => Online.ContainsKey(steamId);
    IReadOnlyList<(ulong SteamId, string Name)> ITeamChat.Named(string name) =>
        [.. Online.Where(p => p.Value.Equals(name.Trim(), StringComparison.OrdinalIgnoreCase)).Select(p => (p.Key, p.Value))];
    public string? LastTo(ulong steamId) => Told.LastOrDefault(t => t.To == steamId).Text;
}

internal static class J
{
    public static JsonObject O(string json) => (JsonObject)JsonNode.Parse(json)!;
}
