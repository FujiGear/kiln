// SPDX-License-Identifier: MIT
// creature_stats (Ops.CreatureStats.cs, since 0.2.0-dev.32.17): the game's MaxHealth and hit damage in float32, the
// player-count scaling, the level clamp and the request's checks. The balancing numbers below are test inputs (the values
// the world's BalancingTable holds on the 3 servers Kiln supports); the op reads them from kiln.gamedata at run time. The
// two formula values are test inputs too (what kiln.creatures reads from the game's code on the 7 builds, sigdb
// creatures.stats); the op takes them from Creatures.FormulaValues and is off without them.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class CreatureStatsTests
{
    private static readonly CreatureBalance Balance = CreatureBalance.From(
        [10, 0.15, 0.8, 0.1, 1.6, 5, 10, 100, 100, 50, 20, 5, 3, 2.5]);

    // MaxHealth's growth per level and an attack's attribute points per level, as read from the game's code
    private static readonly CreatureFormula Formula = new(0.01f, 3f);

    // A Vukah's EnemyScaling: healthScaleFactor 1.2; player scaling as a test input
    private static CreatureScaling Scaling(bool health = true, bool damage = true, uint minPlayers = 0) =>
        CreatureScaling.From([health ? 1 : 0, damage ? 1 : 0, 0.48, 0.25, minPlayers, 1.2]);

    [Fact]
    public void The_fields_are_read_in_the_records_order()
    {
        Assert.Equal(14, CreatureBalance.Fields.Length);
        Assert.Equal(new CreatureBalance(10, 0.15f, 0.8f, 0.1f, 1.6f, 5, 10, 100, 100, 50, 20, 5, 3, 2.5f), Balance);
        Assert.Equal(6, CreatureScaling.Fields.Length);
        Assert.Equal(new CreatureScaling(true, false, 0.48f, 0.25f, 2, 1.2f), CreatureScaling.From([1, 0, 0.48, 0.25, 2, 1.2]));
    }

    // a Vukah's health seen on lab servers at these levels, one player (docs/re/creatures.md §1.5, §11)
    [Theory]
    [InlineData(1u, 119)]
    [InlineData(10u, 417)]
    [InlineData(12u, 511)]
    [InlineData(20u, 1031)]
    public void Max_health_is_the_games_at_each_level(uint level, int health)
    {
        Assert.Equal(health, CreatureStatsMath.MaxHealth(Balance, level, CreatureStatsMath.HealthFactor(Scaling(), 1), 1f, Formula));
    }

    [Fact]
    public void Max_health_follows_the_world_factor_and_is_at_least_1()
    {
        Assert.Equal(239, CreatureStatsMath.MaxHealth(Balance, 1, 1.2f, 2f, Formula));
        Assert.Equal(1, CreatureStatsMath.MaxHealth(Balance, 1, 0.0001f, 1f, Formula));
        // past what an int holds, the game's conversion gives its "indefinite" value, kept as the game's 32-bit slot
        Assert.Equal(1, CreatureStatsMath.MaxHealth(Balance, 1, float.PositiveInfinity, 1f, Formula));
    }

    [Fact]
    public void Players_are_at_least_the_templates_minimum_and_1()
    {
        Assert.Equal(1u, CreatureStatsMath.Players(0, Scaling()));
        Assert.Equal(3u, CreatureStatsMath.Players(1, Scaling(minPlayers: 3)));
        Assert.Equal(5u, CreatureStatsMath.Players(5, Scaling(minPlayers: 3)));
    }

    [Fact]
    public void Players_scale_health_and_damage_only_when_the_template_says_so()
    {
        Assert.Equal(1.2f * (1f * 0.48f + 1f), CreatureStatsMath.HealthFactor(Scaling(), 2));
        Assert.Equal(1.2f, CreatureStatsMath.HealthFactor(Scaling(health: false), 4));
        Assert.Equal(0.75f * (3f * 0.25f + 1f), CreatureStatsMath.DamageMultiplier(Scaling(), 4, 0.75f));
        Assert.Equal(0.75f, CreatureStatsMath.DamageMultiplier(Scaling(damage: false), 4, 0.75f));
        Assert.Equal(177, CreatureStatsMath.MaxHealth(Balance, 1, CreatureStatsMath.HealthFactor(Scaling(), 2), 1f, Formula));
    }

    [Theory]
    [InlineData(1u, 0.75f, 48u)]
    [InlineData(10u, 0.75f, 156u)]
    [InlineData(20u, 0.75f, 285u)]
    [InlineData(20u, -0.75f, 285u)]
    public void A_hit_is_a_players_expected_health_over_the_hits_to_kill_times_the_damage_mod(uint level, float mod, uint hit)
    {
        Assert.Equal(hit, CreatureStatsMath.Hit(Balance, level, mod, Formula));
    }

    // the numbers follow the values read from the game: another build's growth or points give other numbers
    [Fact]
    public void The_formula_values_are_the_ones_read_from_the_game()
    {
        var factor = CreatureStatsMath.HealthFactor(Scaling(), 1);
        var health = CreatureStatsMath.MaxHealth(Balance, 10, factor, 1f, Formula);
        Assert.True(CreatureStatsMath.MaxHealth(Balance, 10, factor, 1f, Formula with { HealthGrowthPerLevel = 0.02f }) > health);
        Assert.True(CreatureStatsMath.MaxHealth(Balance, 10, factor, 1f, Formula with { HealthGrowthPerLevel = 0.005f }) < health);
        Assert.Equal(health, CreatureStatsMath.MaxHealth(Balance, 10, factor, 1f, Formula with { AttributePointsPerLevel = 6f }));
        var hit = CreatureStatsMath.Hit(Balance, 10, 0.75f, Formula);
        Assert.True(CreatureStatsMath.Hit(Balance, 10, 0.75f, Formula with { AttributePointsPerLevel = 6f }) > hit);
        Assert.Equal(hit, CreatureStatsMath.Hit(Balance, 10, 0.75f, Formula with { HealthGrowthPerLevel = 0.02f }));
    }

    // nothing read (kiln.creatures absent, or creatures.stats off on the build) is no formula: never a number of Kiln's
    [Fact]
    public void Only_values_read_from_the_game_make_a_formula()
    {
        Assert.Equal(Formula, CreatureFormula.Of((0.01f, 3f)));
        Assert.Equal(new CreatureFormula(0.02f, 4f), CreatureFormula.Of((0.02f, 4f)));
        Assert.Null(CreatureFormula.Of(null));
        Assert.Null(CreatureFormula.Of((0f, 0f)));
        Assert.Null(CreatureFormula.Of((0.01f, 0f)));
        Assert.Null(CreatureFormula.Of((0f, 3f)));
        Assert.Null(CreatureFormula.Of((float.NaN, 3f)));
        Assert.Null(CreatureFormula.Of((0.01f, float.PositiveInfinity)));
        Assert.Equal("creatures.stats", CreatureFormula.Capability);
    }

    [Fact]
    public void Off_on_a_build_says_why()
    {
        var why = "creatures.stats is unavailable: symbol @creatures/MaxHealth.growth: find[0]: 0 matches (symbol-missing, from sigdb).";
        var text = CreatureFormula.Held(why);
        Assert.StartsWith("creature_stats is off on this game build", text);
        Assert.Contains(why, text);
    }

    private static CreatureStatsRequest Request(string json) => CreatureStatsRequest.Parse((JsonObject)JsonNode.Parse(json)!);

    [Fact]
    public void A_request_takes_any_whole_level_and_player_count_from_1()
    {
        var r = Request("""{"template":"Enemy_Vukah","level":250}""");
        Assert.Equal(("Enemy_Vukah", 250u, 1u), (r.Template, r.Level, r.Players));
        Assert.Equal(4294967295u, Request("""{"template":"x","level":4294967295,"players":64}""").Level);
        Assert.Equal(64u, Request("""{"template":"x","level":1,"players":64}""").Players);
    }

    [Theory]
    [InlineData("""{"level":1}""")]
    [InlineData("""{"template":"x"}""")]
    [InlineData("""{"template":"x","level":0}""")]
    [InlineData("""{"template":"x","level":1.5}""")]
    [InlineData("""{"template":"x","level":-1}""")]
    [InlineData("""{"template":"x","level":4294967296}""")]
    [InlineData("""{"template":"x","level":1,"players":0}""")]
    [InlineData("""{"template":"x","level":1,"players":2.5}""")]
    public void A_request_without_meaning_is_refused(string json)
    {
        Assert.Throws<AdminError>(() => Request(json));
    }

    private static readonly Guid Vukah = Guid.Parse("00000000-0000-0000-0000-00000000beef");

    private static JsonObject Json(string request, uint levelMax, CreatureScaling? scaling, (float, float)? damageMod,
        float worldHealth = 1f, float worldDamage = 0.75f) =>
        Ops.CreatureStatsJson(Request(request), "Enemy_Vukah", Vukah, "Vukah", false, levelMax, Balance, scaling, damageMod,
            worldHealth, worldDamage, Formula);

    [Fact]
    public void The_answer_has_the_absolute_numbers()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":10}""", 100, Scaling(), (1f, 0f));
        Assert.Equal(Vukah.ToString(), (string)o["template"]!);
        Assert.Equal("Enemy_Vukah", (string)o["templateName"]!);
        Assert.Equal("Vukah", (string)o["displayName"]!);
        Assert.False((bool)o["boss"]!);
        Assert.Equal(10u, (uint)o["level"]!);
        Assert.Equal(100u, (uint)o["levelMax"]!);
        Assert.Equal(1u, (uint)o["players"]!);
        Assert.True((bool)o["scaled"]!);
        Assert.Equal(417, (int)o["health"]!);
        Assert.Equal(156u, (uint)o["damage"]!);
        Assert.Equal(0.75, (double)o["damageFactor"]!);
        Assert.Equal(1f, (float)o["worldHealthFactor"]!);
        Assert.Equal(0.75f, (float)o["worldDamageFactor"]!);
    }

    [Fact]
    public void The_damage_mod_is_base_times_the_scaled_multiplier_plus_the_adder()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":10,"players":3}""", 100, Scaling(), (2f, 0.5f));
        var mod = 2f * CreatureStatsMath.DamageMultiplier(Scaling(), 3, 0.75f) + 0.5f;
        Assert.Equal(Math.Round(mod, 4), (double)o["damageFactor"]!);
        Assert.Equal(CreatureStatsMath.Hit(Balance, 10, mod, Formula), (uint)o["damage"]!);
        Assert.Equal(3u, (uint)o["players"]!);
        Assert.Equal(CreatureStatsMath.MaxHealth(Balance, 10, CreatureStatsMath.HealthFactor(Scaling(), 3), 1f, Formula), (int)o["health"]!);
    }

    [Fact]
    public void A_level_past_the_templates_maximum_is_the_maximum_as_in_the_game()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":105}""", 30, Scaling(), (1f, 0f));
        Assert.Equal(30u, (uint)o["level"]!);
        Assert.Equal(2117, (int)o["health"]!);
        // no maximum known: the level asked for
        Assert.Equal(105u, (uint)Json("""{"template":"Enemy_Vukah","level":105}""", 0, Scaling(), (1f, 0f))["level"]!);
        Assert.Null(Json("""{"template":"Enemy_Vukah","level":1}""", 0, Scaling(), (1f, 0f))["levelMax"]);
    }

    [Fact]
    public void The_templates_minimum_player_count_is_the_one_answered()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":1}""", 100, Scaling(minPlayers: 2), (1f, 0f));
        Assert.Equal(2u, (uint)o["players"]!);
        Assert.Equal(177, (int)o["health"]!);
    }

    [Fact]
    public void A_template_without_enemy_scaling_has_no_level_numbers()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":10,"players":2}""", 100, null, (1f, 0f));
        Assert.False((bool)o["scaled"]!);
        Assert.Equal(2u, (uint)o["players"]!);
        Assert.Null(o["health"]);
        Assert.Null(o["damage"]);
        Assert.Null(o["damageFactor"]);
    }

    [Fact]
    public void A_template_without_a_damage_mod_has_health_only()
    {
        var o = Json("""{"template":"Enemy_Vukah","level":10}""", 100, Scaling(), null);
        Assert.Equal(417, (int)o["health"]!);
        Assert.Null(o["damage"]);
        Assert.Null(o["damageFactor"]);
    }
}
