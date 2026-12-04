// SPDX-License-Identifier: MIT
// creature_stats (since 0.2.0-dev.32.17, Kilnwarden's KILN-ASK item 4b): a creature template's absolute health and damage
// at a level and a player count, computed as the game computes them, from the game's own data read at run time (the
// world's BalancingTable, the template's EnemyScaling and DamageMod, the world settings), never from numbers of Kiln's.
//
// The game's code (static reads of the 3 server exes in sfi/out/binaries, the same instructions on 26430253, 27054986 and
// 27094742; docs/re/creatures.md "Level, players and the absolute numbers"):
//  - enemy_scaling (server 27054986 0x131a20): players = max(the creature's player count, EnemyScaling.playerCountScaling
//    .minPlayerCount, 1); a health factor = enemyLevelScaling.healthScaleFactor, times (1 + (players - 1) x healthScaling)
//    when scaleHealth; Health_Max_Base = MaxHealth(level, factor, boss); DamageMod_Multiplier = the world's damage factor
//    (enemyDamageFactor, bossDamageFactor for a template with Boss), times (1 + (players - 1) x damageScaling) when
//    scaleDamage. DamageMod = Base x Multiplier + Adder (the attribute's formula).
//  - MaxHealth (27054986 0x9476b0, 27094742 0x947c40, 26430253 0x9363b0): see CreatureStatsMath.MaxHealth.
//  - the damage of an attack's damage distribution (27054986 0x92f9f0, 27094742 0x92ff80, 26430253 0x91e710, called by
//    the impact's configuration with the attacker's Level and DamageMod): see CreatureStatsMath.Hit.
// Two numbers are in the game's code, not its data: MaxHealth's growth per level and the player's expected attribute points
// per level in Hit. kiln.creatures reads both from the running exe, at the addresses sigdb captures on each build
// (creatures.stats: creatures/HealthGrowthPerLevel, creatures/AttributePointsPerLevel; sigdb/symbols/server.d/
// creature-stats.json), and hands them over as Creatures.FormulaValues. Kiln keeps no copy: on a build where they do not
// resolve or read, creature_stats is off with the capability's reason.
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>The world's <c>keen::BalancingTable</c> values the two formulas read, by the game's field names.</summary>
internal readonly record struct CreatureBalance(
    uint GenericWeaponSeed, float PowerCreepWeapon, float CritBonus, float BaseCritChance, float EpicWeaponBonus,
    uint HtkStartPve, uint HtkEndPve, uint PlayerLevelMax, uint PlayerBaseHealth, uint PlayerHealthPerAP, uint FlameLevelMax,
    uint HtkStartEvp, uint HtkEndEvp, float ExpectedBaseDamageFactor)
{
    /// <summary>The reflection names of the fields, in the record's order.</summary>
    public static readonly string[] Fields =
    [
        "genericWeaponSeed", "powerCreepWeapon", "critBonus", "baseCritChance", "epicWeaponBonus", "htkStartPve", "htkEndPve",
        "playerLevelMax", "playerBaseHealth", "playerHealthPerAP", "flameLevelMax", "htkStartEvp", "htkEndEvp",
        "expectedBaseDamageFactor",
    ];

    /// <summary>From the field values in <see cref="Fields"/>' order.</summary>
    public static CreatureBalance From(IReadOnlyList<double> v) => new(
        (uint)v[0], (float)v[1], (float)v[2], (float)v[3], (float)v[4], (uint)v[5], (uint)v[6], (uint)v[7], (uint)v[8],
        (uint)v[9], (uint)v[10], (uint)v[11], (uint)v[12], (float)v[13]);
}

/// <summary>A template's <c>EnemyScaling</c> (the part enemy_scaling reads for health and damage).</summary>
internal readonly record struct CreatureScaling(bool ScaleHealth, bool ScaleDamage, float HealthScaling, float DamageScaling,
    uint MinPlayerCount, float HealthScaleFactor)
{
    public static readonly string[] Fields =
    [
        "EnemyScaling.playerCountScaling.scaleHealth", "EnemyScaling.playerCountScaling.scaleDamage",
        "EnemyScaling.playerCountScaling.healthScaling", "EnemyScaling.playerCountScaling.damageScaling",
        "EnemyScaling.playerCountScaling.minPlayerCount", "EnemyScaling.enemyLevelScaling.healthScaleFactor",
    ];

    public static CreatureScaling From(IReadOnlyList<double> v) =>
        new(v[0] != 0, v[1] != 0, (float)v[2], (float)v[3], (uint)v[4], (float)v[5]);
}

/// <summary>The two numbers of the game's creature formulas that are in its code, as kiln.creatures read them from the
/// running exe (sigdb creatures.stats).</summary>
/// <param name="HealthGrowthPerLevel">MaxHealth's growth per level (creatures/HealthGrowthPerLevel).</param>
/// <param name="AttributePointsPerLevel">A player's expected attribute points per level in an attack's damage
/// (creatures/AttributePointsPerLevel).</param>
internal readonly record struct CreatureFormula(float HealthGrowthPerLevel, float AttributePointsPerLevel)
{
    /// <summary>The capability that says whether kiln.creatures read them on this build, and why not.</summary>
    public const string Capability = "creatures.stats";

    /// <summary>From what kiln.creatures read (<c>Creatures.FormulaValues</c>); null when it read nothing (no fallback).</summary>
    public static CreatureFormula? Of((float HealthGrowthPerLevel, float AttributePointsPerLevel)? read) =>
        read is { } v && v.HealthGrowthPerLevel > 0 && v.AttributePointsPerLevel > 0 && float.IsFinite(v.HealthGrowthPerLevel) &&
        float.IsFinite(v.AttributePointsPerLevel) ? new CreatureFormula(v.HealthGrowthPerLevel, v.AttributePointsPerLevel) : null;

    /// <summary>creature_stats' refusal on a build where the values were not read, with the capability's sentence.</summary>
    public static string Held(string why) =>
        $"creature_stats is off on this game build: the game's creature formula values were not read from it ({why})";
}

/// <summary>The game's formulas, in float32 and in the order the game's code multiplies (so the result is the game's to
/// the point).</summary>
internal static class CreatureStatsMath
{
    /// <summary>The players a creature scales for: the game's own rule, max(players, minPlayerCount, 1).</summary>
    public static uint Players(uint players, CreatureScaling s) => Math.Max(1, Math.Max(players, s.MinPlayerCount));

    /// <summary>The health factor enemy_scaling passes MaxHealth.</summary>
    public static float HealthFactor(CreatureScaling s, uint players)
    {
        var f = s.HealthScaleFactor;
        if (s.ScaleHealth) f *= ((float)players - 1f) * s.HealthScaling + 1f;
        return f;
    }

    /// <summary>DamageMod_Multiplier as enemy_scaling writes it: the world's damage factor, scaled by players.</summary>
    public static float DamageMultiplier(CreatureScaling s, uint players, float worldDamageFactor)
    {
        var m = worldDamageFactor;
        if (s.ScaleDamage) m *= ((float)players - 1f) * s.DamageScaling + 1f;
        return m;
    }

    /// <summary>A creature's maximum health (Health_Max_Base) at <paramref name="level"/>: the expected damage of a player's
    /// weapon at that level, int(seed x creep x level + seed), times the expected crit (1 + baseCritChance x critBonus),
    /// (1 + growth x level) to the 4th (growth: the game's <see cref="CreatureFormula.HealthGrowthPerLevel"/>), the epic
    /// weapon bonus, the world's health factor, the hits to kill (htkStartPve + (htkEndPve - htkStartPve) x level /
    /// playerLevelMax) and the template's factor; whole, at least 1.</summary>
    public static int MaxHealth(CreatureBalance b, uint level, float factor, float worldHealthFactor, CreatureFormula f)
    {
        float lv = level;
        var power = (uint)Trunc((float)b.GenericWeaponSeed * b.PowerCreepWeapon * lv + b.GenericWeaponSeed);
        var growth = lv * f.HealthGrowthPerLevel + 1f;  // read from the game's code by kiln.creatures (see the file's head)
        var x = b.BaseCritChance * b.CritBonus + 1f;
        x *= power;
        x *= growth;
        x *= growth;
        x *= growth;
        x *= growth;
        x *= b.EpicWeaponBonus;
        x *= worldHealthFactor;
        x *= lv / b.PlayerLevelMax * (float)unchecked(b.HtkEndPve - b.HtkStartPve) + b.HtkStartPve;
        x *= factor;
        var h = (uint)Trunc(x);
        return (int)Math.Max(1u, h);  // the game's: at least 1, stored in a 32-bit slot
    }

    /// <summary>The damage of an attack whose damage distribution's shares add up to 1, by an attacker at
    /// <paramref name="level"/> with <paramref name="damageMod"/>: a player's expected health at that level (playerBaseHealth
    /// + playerHealthPerAP x points x level x flameLevelMax / playerLevelMax; points: the game's
    /// <see cref="CreatureFormula.AttributePointsPerLevel"/>) over the hits to kill a player (htkStartEvp -
    /// (htkStartEvp - htkEndEvp) x level / playerLevelMax), times expectedBaseDamageFactor and DamageMod. Each attack does
    /// its distribution's share of it, before the target's armour, resistances, block and crits.</summary>
    public static uint Hit(CreatureBalance b, uint level, float damageMod, CreatureFormula f)
    {
        float lv = level;
        float health = b.PlayerHealthPerAP;
        health *= lv * f.AttributePointsPerLevel;  // read from the game's code by kiln.creatures (see the file's head)
        health *= b.FlameLevelMax;
        health /= b.PlayerLevelMax;
        health += b.PlayerBaseHealth;
        var htk = (float)b.HtkStartEvp - (float)unchecked(b.HtkStartEvp - b.HtkEndEvp) * (lv / b.PlayerLevelMax);
        var x = health / htk * b.ExpectedBaseDamageFactor * damageMod;
        return (uint)Trunc(Math.Abs(x));
    }

    // cvttss2si to 64 bits: out of range (and NaN) is 0x8000000000000000
    private static long Trunc(float x) => float.IsNaN(x) || x >= 9.223372E18f || x < -9.223372E18f ? long.MinValue : (long)x;
}

/// <summary>What a <c>creature_stats</c> request asks: <c>{template, level, players?}</c>.</summary>
internal sealed record CreatureStatsRequest(string Template, uint Level, uint Players)
{
    public static CreatureStatsRequest Parse(JsonObject req)
    {
        var template = CreatureDataFile.OptString(req, "template") ?? throw new AdminError("template required (a name or GUID)");
        // whole numbers from 1 (the game's Level and player count are unsigned 32-bit and at least 1); no ceiling of Kiln's
        static uint Whole(JsonObject o, string key, uint fallback)
        {
            if (o[key] is null) return fallback;
            var d = Ops.Number(o, key);
            return d >= 1 && d <= uint.MaxValue && d == Math.Floor(d) ? (uint)d : throw new AdminError($"{key}: a whole number, at least 1");
        }
        if (req["level"] is null) throw new AdminError("level required");
        return new CreatureStatsRequest(template, Whole(req, "level", 1), Whole(req, "players", 1));
    }
}

internal static partial class Ops
{
    /// <summary>The answer of <c>creature_stats</c> for the values read (pure; the unit tests call it).</summary>
    internal static JsonObject CreatureStatsJson(CreatureStatsRequest r, string templateName, Guid template, string displayName,
        bool boss, uint levelMax, CreatureBalance balance, CreatureScaling? scaling, (float Base, float Adder)? damageMod,
        float worldHealthFactor, float worldDamageFactor, CreatureFormula formula)
    {
        // the Level attribute's formula keeps a creature at most at its Level_Max (and at least 1)
        var level = levelMax > 0 ? Math.Min(r.Level, levelMax) : r.Level;
        var o = new JsonObject
        {
            ["template"] = template.ToString(), ["templateName"] = templateName, ["displayName"] = displayName, ["boss"] = boss,
            ["level"] = level, ["levelMax"] = levelMax == 0 ? null : (uint?)levelMax,
        };
        if (scaling is not { } s)
        {
            // no EnemyScaling: enemy_scaling does not run for it, so nothing here follows its level
            o["players"] = r.Players;
            o["scaled"] = false;
            o["health"] = null;
            o["damage"] = null;
            o["damageFactor"] = null;
            return o;
        }
        var players = CreatureStatsMath.Players(r.Players, s);
        o["players"] = players;
        o["scaled"] = true;
        o["health"] = CreatureStatsMath.MaxHealth(balance, level, CreatureStatsMath.HealthFactor(s, players), worldHealthFactor, formula);
        if (damageMod is { } d)
        {
            var mod = d.Base * CreatureStatsMath.DamageMultiplier(s, players, worldDamageFactor) + d.Adder;
            o["damage"] = CreatureStatsMath.Hit(balance, level, mod, formula);
            o["damageFactor"] = Math.Round(mod, 4);
        }
        else
        {
            o["damage"] = null;
            o["damageFactor"] = null;
        }
        o["worldHealthFactor"] = worldHealthFactor;
        o["worldDamageFactor"] = worldDamageFactor;
        return o;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterCreatureStats(Bridge bridge)
    {
        // {template (name, display name or GUID), level, players? (1)} -> {template, templateName, displayName, boss, level,
        // levelMax, players, scaled, health, damage, damageFactor, worldHealthFactor?, worldDamageFactor?}
        bridge.Register("creature_stats", req =>
        {
            var r = CreatureStatsRequest.Parse(req);
            var t = Creatures.Template(r.Template) ?? throw new AdminError($"no creature template '{r.Template}'");
            if (!Content.GameDataAvailable) throw new AdminError("creature_stats needs kiln.gamedata (the game's data), which this server does not have");
            // the two numbers of the game's code the formulas need, as kiln.creatures read them from this build; none of Kiln's
            var formula = CreatureFormula.Of(Creatures.FormulaValues)
                ?? throw new AdminError(CreatureFormula.Held(Capabilities.Why(CreatureFormula.Capability)));
            return GameDataGuard(() =>
            {
                var entry = Content.Templates.Get(t.Id) ?? throw new AdminError($"kiln.gamedata has no template {t.Name}");
                var table = Content.GameData(GameDataSection.Balance).Get("Balance")
                    ?? throw new AdminError("kiln.gamedata has no balancing table on this build");
                var balance = CreatureBalance.From([.. CreatureBalance.Fields.Select(f => table.Get(f).AsDouble)]);
                CreatureScaling? scaling;
                try
                {
                    scaling = CreatureScaling.From([.. CreatureScaling.Fields.Select(f => entry.Get(f).AsDouble)]);
                }
                catch (KeyNotFoundException)
                {
                    scaling = null;  // no EnemyScaling: not scaled by level
                }
                (float, float)? damageMod;
                try
                {
                    // DamageMod's slots in the game's attribute resource: DamageMod, _Base, _Multiplier, _Adder
                    // (docs/re/creatures.md 1.5; regmap creatures damage.multiplier is dataStorage[2])
                    damageMod = ((float)entry.Get("DamageMod.dataStorage[1]").AsDouble, (float)entry.Get("DamageMod.dataStorage[3]").AsDouble);
                }
                catch (KeyNotFoundException)
                {
                    damageMod = null;
                }
                if (!Settings.Available || !Settings.Ready) throw new AdminError("the world settings are not readable yet (Kiln.Settings)");
                var (healthName, damageName) = t.IsBoss ? ("bossHealthFactor", "bossDamageFactor") : ("enemyHealthFactor", "enemyDamageFactor");
                var health = Convert.ToSingle(Settings.Get(healthName), System.Globalization.CultureInfo.InvariantCulture);
                var damage = Convert.ToSingle(Settings.Get(damageName), System.Globalization.CultureInfo.InvariantCulture);
                return CreatureStatsJson(r, t.Name, t.Id, t.DisplayName, t.IsBoss, (uint)Math.Max(0, t.LevelMax), balance, scaling, damageMod,
                    health, damage, formula);
            });
        });
    }
}
