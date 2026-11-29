// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;

namespace Kiln.Admin;

internal static partial class Ops
{
    // Deaths with killer from kiln.combat (replaces the health-polling grave markers when available).
    private static readonly List<JsonObject> CombatDeaths = [];
    private static EventSubscription? _deathSub;
    private static Logger? _combatLog;

    static partial void RegisterCombat(Bridge bridge, Logger log)
    {
        if (!Combat.Available) return;
        _combatLog = log;
        // {entity} -> {entity, health, healthMax, dead, god}
        bridge.Register("health", req =>
        {
            var e = new EntityId(Entity(req));
            var h = Combat.GetHealth(e) ?? throw new AdminError("That entity has no health.");
            return new JsonObject { ["entity"] = e.Value, ["health"] = h.Current, ["healthMax"] = h.Max, ["dead"] = h.Dead, ["god"] = h.Invulnerable };
        });
        // {entity, amount?} -> heal a player to full (or by amount)
        bridge.Register("heal", req =>
        {
            var p = RequirePlayer(req);
            var h = Combat.GetHealth(p.Entity) ?? throw new AdminError("That player has no health.");
            var amount = req["amount"] is JsonValue v && v.TryGetValue<double>(out var a) ? (int)Math.Clamp(a, 0, int.MaxValue) : h.Max;
            var healed = Combat.Heal(p.Entity, amount);
            return new JsonObject { ["entity"] = p.Entity.Value, ["healed"] = healed, ["health"] = Combat.GetHealth(p.Entity)?.Current };
        });
        // {entity, on?} -> god mode for a player: the God switch of the player's powers (Ops.Powers.cs), a Kiln.Rules rule
        // set for that player that ends when they leave. Without Kiln.Rules it is Kiln.Combat's hold, kept in GodHeld
        // below and released when the player leaves (or their entity is gone, or the entity id belongs to someone else
        // now) and when Kiln.Admin unloads: Kiln.Combat's hold is per entity, and entity ids are reused.
        GodHeld.Clear();
        if (Players.Available)
        {
            Players.Left += GodLeft;
            Players.Joined += GodJoined;
        }
        bridge.Register("god", req =>
        {
            var p = RequirePlayer(req);
            if (req["on"] is not null && (req["on"] is not JsonValue ov || !ov.TryGetValue<bool>(out _)))
                throw new AdminError("on must be true or false");
            var on = req["on"] is JsonValue v && v.TryGetValue<bool>(out var b) ? b : !Combat.IsInvulnerable(p.Entity);
            if (!Players.Available) throw new AdminError("god mode needs Kiln.Players, which this server does not have");
            var flags = CurrentPowers(p)?.Flags ?? default;
            SetPowers(p, flags with { God = on });
            return new JsonObject { ["entity"] = p.Entity.Value, ["god"] = Combat.IsInvulnerable(p.Entity) };
        });
        // {entity} -> kill a player or an enemy (a killing blow, no credit: no XP for anyone who hit it before)
        bridge.RegisterAsync("kill", async req =>
        {
            var e = new EntityId(Entity(req));
            if (Combat.GetHealth(e) is null) throw new AdminError("That entity has no health.");
            var r = await Combat.Kill(e, EntityId.None, new DamageOptions { NoCredit = true });
            return new JsonObject { ["entity"] = e.Value, ["killed"] = r.KillingBlow, ["state"] = r.State.ToString() };
        });
        // {entity, amount, attacker?} -> damage as a hit; credit goes to the attacker, and without one to nobody
        bridge.RegisterAsync("damage", async req =>
        {
            var e = new EntityId(Entity(req));
            var amount = (int)Math.Clamp(Number(req, "amount"), 1, 1_000_000);
            var attacker = req["attacker"] is JsonValue ? new EntityId(Entity(req, "attacker")) : EntityId.None;
            var r = await Combat.Damage(e, amount, attacker,
                new DamageOptions { Reaction = HitReaction.Light, NoCredit = attacker.IsNone });
            return new JsonObject { ["entity"] = e.Value, ["state"] = r.State.ToString(), ["health"] = r.HealthAfter, ["killed"] = r.KillingBlow };
        });
        _deathSub ??= Events.On<EntityDeathEvent>(d =>
        {
            if (!d.IsPlayer) return;
            var o = new JsonObject
            {
                ["entity"] = d.Victim.Value, ["killer"] = d.Killer.Value, ["origin"] = d.Origin.ToString(), ["pos"] = Pos(d.Position),
                ["time"] = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
            };
            // Names now: the killer may be gone (despawned, logged out) by the time the dashboard reads this.
            if (Players.Available && Players.Find(d.Victim)?.Name is { Length: > 0 } victim) o["victimName"] = victim;
            if (d.Killer.IsNone) o["killerKind"] = "none";
            else if (Players.Available && Players.Find(d.Killer) is { } kp)
            {
                o["killerKind"] = "player";
                o["killerName"] = kp.Name;
            }
            else
            {
                var t = new JsonObject();
                TemplateOf(d.Killer, t);
                o["killerKind"] = "creature";
                if (t["name"] is JsonNode n) o["killerName"] = n.DeepClone();
                if (t["guid"] is JsonNode g) o["killerGuid"] = g.DeepClone();
            }
            CombatDeaths.Add(o);
            if (CombatDeaths.Count > 50) CombatDeaths.RemoveAt(0);
        });
    }

    // Entities Kiln.Admin holds god mode for -> the SteamID64 of the player it was given to.
    private static readonly Dictionary<uint, ulong> GodHeld = [];
    private static int _godCheck;

    private static void GodLeft(Player player) => ReleaseGod(player.Entity.Value, $"{player.Name} left");

    // A join with an entity id that is still held for someone else (a leave not seen yet): that hold ends first.
    private static void GodJoined(Player player)
    {
        if (GodHeld.TryGetValue(player.Entity.Value, out var steam) && steam != player.SteamId)
            ReleaseGod(player.Entity.Value, $"entity {player.Entity.Value} is {player.Name}'s now");
    }

    /// <summary>Every ~1 s (AdminMod's tick): a held entity that is no longer its player's (gone, despawned, out of
    /// the game, another player's now) loses god mode, also when no leave or join was reported for it.</summary>
    internal static void GodCheck()
    {
        if (GodHeld.Count == 0 || ++_godCheck % 25 != 0 || !Players.Available) return;
        foreach (var (e, steam) in GodHeld.ToList())
            if (Players.Find(new EntityId(e)) is not { InGame: true } p || p.SteamId != steam)
                ReleaseGod(e, "its player is no longer in game with that entity");
    }

    private static void ReleaseGod(uint entity, string why)
    {
        if (!GodHeld.Remove(entity) || !Combat.Available) return;
        try
        {
            Combat.SetInvulnerable(new EntityId(entity), false);
            _combatLog?.Info($"god mode of entity {entity} ended: {why}");
        }
        catch (Exception e) when (e is InvalidOperationException or KilnUnavailableException)
        {
            _combatLog?.Warn($"god mode of entity {entity}: could not end it ({e.Message})");
        }
    }

    /// <summary>god, and the live health (the Health attribute, the same read as the health op). A player character
    /// has no NetworkHealth component (its replicated vitals are NetworkPlayerAttributes), so this is the read that
    /// gives players a health.</summary>
    static partial void CombatOf(EntityId entity, JsonObject player)
    {
        if (!Combat.Available) return;
        player["god"] = Combat.IsInvulnerable(entity);
        if (Combat.TryGetHealth(entity, out var h) && h.Max > 0)
        {
            player["health"] = Math.Max(0, h.Current);
            player["healthMax"] = h.Max;
        }
    }

    static partial void StateCombat(JsonObject state)
    {
        if (CombatDeaths.Count == 0) return;
        var arr = new JsonArray();
        foreach (var d in CombatDeaths) arr.Add(d.DeepClone());
        state["combatDeaths"] = arr;
    }
}
