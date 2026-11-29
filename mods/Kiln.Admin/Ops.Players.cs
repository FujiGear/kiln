// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;

namespace Kiln.Admin;

internal static partial class Ops
{
    /// <summary>Same shape as the Lua mod: [{entity, pos{x,y,z}, ...}] plus name/steamId/admin/permissions. Since
    /// 0.2.0-dev.31.33 (lane B6) each player also has <c>userGroupId</c> and <c>rights[]</c> (the server user group's
    /// rights by name, see <see cref="RightNames"/>; both absent when only the game log is read: it has neither),
    /// <c>team</c> (Kiln.Admin's teams, when there are any: <see cref="TeamOf"/>) and <c>powers</c> (the admin powers
    /// switched on for the player: <see cref="PowersOf"/>).</summary>
    internal static JsonArray PlayerList()
    {
        var list = new JsonArray();
        foreach (var p in Players.All)
        {
            if (!p.InGame) continue;
            var o = new JsonObject
            {
                ["entity"] = p.Entity.Value,
                ["name"] = p.Name,
                ["steamId"] = p.SteamId.ToString(),
                ["admin"] = p.IsAdmin,
                ["permissions"] = p.Permissions.ToString(),
            };
            if (p.Position is { } pos) o["pos"] = Pos(pos);
            AddRights(p, Players.Source == PlayerSource.Records, o);
            TeamOf(p, o);
            PowersOf(p, o);
            HealthOf(p.Entity, o);
            CombatOf(p.Entity, o);
            // without kiln.combat: the replicated vitals (NetworkPlayerAttributes, one step old)
            if (o["healthMax"] is null && p.Snapshot() is { HealthMax: > 0 } snap)
            {
                o["health"] = Math.Max(0, snap.Health ?? 0);
                o["healthMax"] = snap.HealthMax;
            }
            list.Add(o);
        }
        return list;
    }

    /// <summary>The rights a user group can give, in the game's bit order, by the names the web pages show. ReceiveExp is not
    /// here: the game gives it to every group (Kiln.Permissions masks it out too).</summary>
    internal static readonly (PlayerPermissions Bit, string Name)[] RightNames =
    [
        (PlayerPermissions.KickBan, "kickBan"), (PlayerPermissions.AccessInventories, "accessInventories"),
        (PlayerPermissions.EditBase, "editBase"), (PlayerPermissions.EditWorld, "editWorld"),
        (PlayerPermissions.ExtendBase, "extendBase"),
    ];

    /// <summary>The rights of <paramref name="rights"/> by name.</summary>
    internal static JsonArray RightsJson(PlayerPermissions rights) =>
        new([.. RightNames.Where(r => (rights & r.Bit) != 0).Select(r => (JsonNode)r.Name)]);

    /// <summary>Adds userGroupId and rights[] where the player's record has them (<paramref name="fromRecords"/>: not when the
    /// game log is all that is read, it knows neither).</summary>
    internal static void AddRights(Player p, bool fromRecords, JsonObject o)
    {
        if (!fromRecords) return;
        o["userGroupId"] = p.UserGroupId;
        if (p.PermissionsKnown) o["rights"] = RightsJson(p.Permissions);
    }

    /// <summary>Adds <c>team</c> ({id, name, color, leader}) when Kiln.Admin's teams have the player in one. Implemented
    /// where the teams are (lane B4); nothing is added without it.</summary>
    static partial void TeamOf(Player player, JsonObject o);

    /// <summary>Adds <c>powers</c> ({god, stamina, mana, noFall, aura}, only the switches that are on) for a player who
    /// has any. Implemented where the powers are (lane B5); nothing is added without it.</summary>
    static partial void PowersOf(Player player, JsonObject o);

    /// <summary>Adds health/healthMax from the NetworkHealth component when kiln.world is available (creatures have
    /// it; player characters don't). <see cref="CombatOf"/> runs after it and wins.</summary>
    static partial void HealthOf(EntityId entity, JsonObject player);

    /// <summary>Adds god (invulnerable) and the live health/healthMax when kiln.combat is available.</summary>
    static partial void CombatOf(EntityId entity, JsonObject player);

    static partial void RegisterPlayers(Bridge bridge, Logger log)
    {
        if (!Players.Available)
        {
            bridge.Register("players", _ => throw new AdminError("kiln.players is unavailable on this server build"));
            return;
        }
        bridge.Register("players", _ => PlayerList());
    }

    // Deaths, like the Lua mod: a player whose health drops to 0 from above 0 gets a grave marker (last 50).
    private static readonly Dictionary<uint, long> LastHealth = [];
    private static readonly List<JsonObject> Deaths = [];

    static partial void StatePlayers(JsonObject state)
    {
        if (!Players.Available) return;
        var list = PlayerList();
        var seen = new HashSet<uint>();
        foreach (var node in list)
        {
            if (node is not JsonObject p || p["entity"] is null) continue;
            var e = p["entity"]!.GetValue<uint>();
            seen.Add(e);
            if (p["health"] is not JsonValue h || p["pos"] is not JsonObject pos) continue;
            var health = h.TryGetValue<int>(out var hi) ? hi : h.TryGetValue<uint>(out var hu) ? (long)hu : -1;
            if (health < 0) continue;
            if (health == 0 && LastHealth.TryGetValue(e, out var prev) && prev > 0)
            {
                Deaths.Add(new JsonObject { ["entity"] = e, ["pos"] = pos.DeepClone(), ["clock"] = Environment.TickCount64 / 1000.0 });
                if (Deaths.Count > 50) Deaths.RemoveAt(0);
            }
            LastHealth[e] = health;
        }
        foreach (var gone in LastHealth.Keys.Where(k => !seen.Contains(k)).ToList()) LastHealth.Remove(gone);
        state["players"] = list;
        state["deaths"] = new JsonArray([.. Deaths.Select(d => (JsonNode)d.DeepClone())]);
    }

    internal static Player RequirePlayer(JsonObject req, string key = "entity")
    {
        var id = new EntityId(Entity(req, key));
        return Players.Find(id) is { InGame: true } p ? p : throw new AdminError("That player is no longer in the world.");
    }
}
