// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>Per-player admin powers that end when the player leaves (docs/kiln/launcher/admin-protocol.md "Powers"):
/// god mode, stamina and mana that never run out, no fall damage, and a heal aura. God, stamina, mana and no fall damage
/// are one Kiln.Rules rule set per player (label <see cref="PowersLabel"/>), so they combine with every other mod's rules
/// and end with the player: Kiln.Rules ends a single player's rule set when that player leaves, also when the next player
/// gets the same entity id before anyone looked. Without Kiln.Rules only god mode works, as Kiln.Combat's hold that
/// Ops.Combat.cs releases with the player (the 0.2.0-dev.31.32 fix). The aura is Kiln.Admin's own loop.</summary>
internal static partial class Ops
{
    /// <summary>The rule set's label (Kiln.Rules' listings and logs).</summary>
    internal const string PowersLabel = "kiln-admin:powers";

    /// <summary>The heal aura (owner question 7: our own design, easy to change here): players within this many metres of
    /// the admin ...</summary>
    internal const double AuraRadius = 12;
    /// <summary>... regain this share of their maximum health ...</summary>
    internal const double AuraHealShare = 0.04;
    /// <summary>... every this many steps (2 s at the server's 24.5 steps a second).</summary>
    internal const int AuraEverySteps = 49;

    /// <summary>What a player was given: every switch off is "the game's".</summary>
    internal readonly record struct PowerFlags(bool God, bool Stamina, bool Mana, bool NoFall, bool Aura)
    {
        public bool None => !God && !Stamina && !Mana && !NoFall && !Aura;
        public bool AnyRule => God || Stamina || Mana || NoFall;

        public override string ToString()
        {
            if (None) return "none";
            var on = new List<string>();
            if (God) on.Add("god");
            if (Stamina) on.Add("stamina");
            if (Mana) on.Add("mana");
            if (NoFall) on.Add("no fall damage");
            if (Aura) on.Add("heal aura");
            return string.Join(", ", on);
        }
    }

    private sealed class PlayerPowers(EntityId entity, ulong steamId, string name)
    {
        public readonly EntityId Entity = entity;
        public readonly ulong SteamId = steamId;
        public readonly string Name = name;
        public PowerFlags Flags;
        public IDisposable? Rules;   // Kiln.Rules' RuleSet, typed loosely so this file loads without Kiln.Rules
    }

    private static readonly Dictionary<EntityId, PlayerPowers> PowersOf = [];
    private static Logger? _powersLog;
    private static ModContext? _powersMod;
    private static ulong _auraStep;

    static partial void RegisterPowers(Bridge bridge, Logger log)
    {
        if (!Players.Available) return;
        _powersLog = log;
        foreach (var p in PowersOf.Values) ReleasePowers(p, "Kiln.Admin loaded again");
        PowersOf.Clear();
        Players.Left += PowersLeft;
        if (ModContext.CurrentMod is { } mod && !ReferenceEquals(mod, _powersMod))
        {
            _powersMod = mod;
            mod.Tick.Pre += PowersPre;
        }
        // {entity} -> {entity, name, god, stamina, mana, noFall, aura}
        bridge.Register("powers_get", req => PowersJson(RequirePlayer(req)));
        // {entity, god?, stamina?, mana?, noFall?, aura?} -> as powers_get (the switches not sent keep their value)
        bridge.Register("powers_set", req =>
        {
            var p = RequirePlayer(req);
            var now = CurrentPowers(p)?.Flags ?? default;
            var next = new PowerFlags(
                PowerSwitch(req, "god") ?? now.God, PowerSwitch(req, "stamina") ?? now.Stamina, PowerSwitch(req, "mana") ?? now.Mana,
                PowerSwitch(req, "noFall") ?? now.NoFall, PowerSwitch(req, "aura") ?? now.Aura);
            SetPowers(p, next);
            return PowersJson(p);
        });
    }

    /// <summary>Gives <paramref name="player"/> exactly <paramref name="flags"/> (tick thread).</summary>
    /// <exception cref="AdminError">Kiln.Rules is missing and something other than god mode or the aura was asked.</exception>
    internal static void SetPowers(Player player, PowerFlags flags)
    {
        var cur = CurrentPowers(player);
        if (cur is null)
        {
            if (flags.None) return;
            PowersOf[player.Entity] = cur = new PlayerPowers(player.Entity, player.SteamId, player.Name);
        }
        if (cur.Flags == flags) return;
        var before = cur.Flags;
        ApplyPowerRules(cur, flags);
        cur.Flags = flags;
        _powersLog?.Info($"kiln-admin: powers of {cur.Name} (steam {cur.SteamId}, entity {cur.Entity}): {flags} (was {before})");
        if (flags.None) PowersOf.Remove(player.Entity);
    }

    /// <summary>The player's powers as the ops answer them (the switches as given; <c>god</c> is the effective god mode:
    /// false when rules.json denies invulnerability).</summary>
    internal static JsonObject PowersJson(Player player)
    {
        var f = CurrentPowers(player)?.Flags ?? default;
        return new JsonObject
        {
            ["entity"] = player.Entity.Value, ["name"] = player.Name,
            ["god"] = f.God && (!Combat.Available || Combat.IsInvulnerable(player.Entity)),
            ["stamina"] = f.Stamina, ["mana"] = f.Mana, ["noFall"] = f.NoFall, ["aura"] = f.Aura,
        };
    }

    // The entry for this player, or null; an entry left by someone who had this entity id before is dropped here.
    private static PlayerPowers? CurrentPowers(Player player)
    {
        if (!PowersOf.TryGetValue(player.Entity, out var p)) return null;
        if (p.SteamId == player.SteamId) return p;
        ReleasePowers(p, "another player has the entity id now");
        PowersOf.Remove(player.Entity);
        return null;
    }

    private static bool? PowerSwitch(JsonObject req, string key) =>
        req[key] is null ? null
        : req[key] is JsonValue v && v.TryGetValue<bool>(out var b) ? b : throw new AdminError($"{key} must be true or false");

    private static void ApplyPowerRules(PlayerPowers p, PowerFlags flags)
    {
        if (TryPowerRuleSet(p, flags)) return;
        // No Kiln.Rules: god mode as Kiln.Combat's hold (GodHeld, Ops.Combat.cs: released when the player leaves, when the
        // entity id is someone else's, and at unload), nothing else.
        if (flags.Stamina || flags.Mana || flags.NoFall)
            throw new AdminError("stamina, mana and no fall damage need Kiln.Rules, which this server does not have");
        if (flags.God == GodHeld.ContainsKey(p.Entity.Value)) return;
        if (!Combat.Available) throw new AdminError("god mode needs Kiln.Combat, which this server does not have");
        Combat.SetInvulnerable(p.Entity, flags.God);
        if (flags.God) GodHeld[p.Entity.Value] = p.SteamId;
        else GodHeld.Remove(p.Entity.Value);
    }

    // False when Kiln.Rules is not there.
    private static bool TryPowerRuleSet(PlayerPowers p, PowerFlags flags)
    {
        try
        {
            PowerRuleSet(p, flags);
            return true;
        }
        catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            return false;
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void PowerRuleSet(PlayerPowers p, PowerFlags flags)
    {
        var rules = new PlayerRules
        {
            Invulnerable = flags.God ? true : null,
            MinStamina = flags.Stamina ? 1 : null,
            MinMana = flags.Mana ? 1 : null,
            NoFallDamage = flags.NoFall ? true : null,
        };
        var set = p.Rules as RuleSet;
        if (!flags.AnyRule)
        {
            set?.Dispose();
            p.Rules = null;
        }
        else if (set is { Active: true })
        {
            set.Update(rules);
        }
        else
        {
            p.Rules = Kiln.Rules.Apply(p.Entity, rules, label: PowersLabel);
        }
    }

    private static void ReleasePowers(PlayerPowers p, string why)
    {
        try
        {
            p.Rules?.Dispose();  // a single player's rule set: Kiln.Rules has usually ended it at the leave already
            p.Rules = null;
            if (GodHeld.TryGetValue(p.Entity.Value, out var steam) && steam == p.SteamId) ReleaseGod(p.Entity.Value, why);
        }
        catch (Exception e) when (e is InvalidOperationException or KilnUnavailableException)
        {
            // the entity is gone already: the hold went with it, or the next set call clears it
            _powersLog?.Info($"kiln-admin: powers of {p.Name}: {e.Message}");
        }
        if (!p.Flags.None) _powersLog?.Info($"kiln-admin: powers of {p.Name} (steam {p.SteamId}) ended: {why}");
        p.Flags = default;
    }

    private static void PowersLeft(Player player)
    {
        if (!PowersOf.TryGetValue(player.Entity, out var p) || p.SteamId != player.SteamId) return;
        PowersOf.Remove(player.Entity);
        ReleasePowers(p, "they left");
    }

    // The heal aura, every AuraEverySteps.
    private static void PowersPre(in TickInfo tick)
    {
        if (tick.Step < _auraStep) _auraStep = tick.Step;  // another world's steps start again from 0
        if (tick.Step < _auraStep + AuraEverySteps || PowersOf.Count == 0) return;
        _auraStep = tick.Step;
        if (!Combat.Available) return;
        List<Player>? players = null;
        foreach (var p in PowersOf.Values)
        {
            if (!p.Flags.Aura) continue;
            players ??= [.. Players.All.Where(x => x.InGame && x.Position is not null)];
            var admin = players.FirstOrDefault(x => x.Entity == p.Entity && x.SteamId == p.SteamId);
            if (admin?.Position is not { } at) continue;
            foreach (var x in players)
            {
                var d = x.Position!.Value;
                var dx = d.X - at.X;
                var dy = d.Y - at.Y;
                var dz = d.Z - at.Z;
                if (dx * dx + dy * dy + dz * dz > AuraRadius * AuraRadius) continue;
                if (!Combat.TryGetHealth(x.Entity, out var h) || h.Dead || h.Max <= 0 || h.Current >= h.Max) continue;
                Combat.Heal(x.Entity, Math.Max(1, (int)Math.Ceiling(h.Max * AuraHealShare)));
            }
        }
    }
}
