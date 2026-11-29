// SPDX-License-Identifier: MIT
// Kiln's one reader (dev.32 round 3 G3) in the gear formulas and the creature catalog: GearMath's four numbers are the
// balance registry's balance.gear (the check at content ready reads them there, no longer at offsets of the game's
// balancing table), and Creatures.Templates shows the creatures registry's result of a changed field. Old mods keep their
// numbers: the registry's values on this build are the shipped ones, so every formula gives what it gave before.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Blocks.Tests;

[CollectionDefinition("gate reads", DisableParallelization = true)]
public sealed class GateReadsCollection;

[Collection("gate reads")]
public sealed class GateReadsTests : IDisposable
{
    private readonly RegistryReadsFake _registry = new();

    public GateReadsTests()
    {
        RegistryReads.Override = _registry;
        GearMath.Reset();
    }

    public void Dispose()
    {
        RegistryReads.Override = null;
        GearMath.Reset();
    }

    private RegistryReadsFake Gear(double seed, double creep, double offset, double gradient) =>
        _registry.Value("balance", "game:balance", "gear.seed", seed).Value("balance", "game:balance", "gear.creep", creep)
            .Value("balance", "game:balance", "gear.armorOffset", offset).Value("balance", "game:balance", "gear.armorGradient", gradient);

    // every formula over every level, a spread of powers, armours, shares and speeds
    private static List<double> Formulas()
    {
        var r = new List<double>();
        for (var level = GearMath.MinLevel; level <= GearMath.MaxLevel; level++)
        {
            r.Add(GearMath.BasePower(level));
            foreach (var power in new[] { 1, 7, 30, 99, 250, 999 })
            {
                r.Add(GearMath.DmgModFor(power, level));
                r.Add(GearMath.DmgModFor(power, level, 1.25));
                r.Add(GearMath.PowerOf(GearMath.DmgModFor(power, level, 0.8), 0.8, level));
                r.Add(GearMath.ArmorShare(power, level));
            }
            foreach (var share in new[] { 0.05, 0.2, 0.33, 1.0 }) r.Add(GearMath.ArmorOf(share, level));
        }
        return r;
    }

    [Fact]
    public void The_registry_gives_the_shipped_numbers_and_every_formula_gives_what_it_gave_before()
    {
        var before = Formulas();
        // balance.gear on this build (server f0d824be, the proof record): the game's 10, 0.15, 23, 15, as JSON gives them
        Gear(10, 0.15000000596046448, 23, 15);
        var c = GearMath.FromRegistry(out var why, out var preparing);
        Assert.False(preparing, why);
        Assert.NotNull(c);
        Assert.True(c!.Value.DamageAsShipped && c.Value.ArmorAsShipped);
        Assert.True(GearMath.Follow(c.Value));
        Assert.Equal(before, Formulas());
        Assert.Equal((10u, 0.15f, 23f, 15f), (GearMath.Seed, GearMath.Creep, GearMath.ArmorOffset, GearMath.ArmorGradient));
        Assert.Equal(GearMath.BasePower(30), Compiler.BasePower(30));  // Kiln.Blocks forwards
    }

    [Fact]
    public void A_build_with_other_numbers_is_followed_and_the_check_reads_the_registry()
    {
        Gear(12, 0.2, 25, 16);
        BlockRuntime.CheckCurve(damage: true, armor: true);  // reported (kiln.log) and followed
        Assert.Equal((12u, 0.2f, 25f, 16f), (GearMath.Seed, GearMath.Creep, GearMath.ArmorOffset, GearMath.ArmorGradient));
        Assert.Equal((int)(long)(12u * 0.2f * 10 + 12u), GearMath.BasePower(10));
        Assert.Equal((int)MathF.Round((16f * 10 + 25f) * 0.5f, MidpointRounding.AwayFromZero), GearMath.ArmorOf(0.5, 10));
        // a seed that is not whole stays the shipped one
        GearMath.Reset();
        Gear(10.5, 0.15, 23, 15);
        Assert.False(GearMath.Follow(GearMath.FromRegistry(out _, out _)!.Value));
        Assert.Equal(10u, GearMath.Seed);
    }

    [Fact]
    public void A_curve_the_registry_refuses_leaves_the_shipped_numbers()
    {
        Assert.Null(GearMath.FromRegistry(out var why, out var preparing));  // not in the registry at all
        Assert.False(preparing);
        Assert.Contains("balance.gear.seed", why);
        _registry.Refuse("balance", "game:balance", "gear.seed", RegistryReads.Unavailable, "preparing");
        Assert.Null(GearMath.FromRegistry(out _, out preparing));
        Assert.True(preparing);
        Gear(10, 0.15, 23, 15).Value("balance", "game:balance", "gear.creep", "fast");
        Assert.Null(GearMath.FromRegistry(out why, out _));
        Assert.Contains("not a number", why);
        BlockRuntime.CheckCurve(damage: true, armor: true);  // reported, nothing followed
        Assert.Equal((10u, 0.15f), (GearMath.Seed, GearMath.Creep));
    }

    private static CreatureTemplate Template(string name, string guid, int level = 5) =>
        new(new Guid(guid), name, "", CreatureKind.Enemy, CreatureFlags.None, Faction.Vukah, level, 10, 0, Guid.Empty, Guid.Empty, 1, 3, 1f, 1f,
            Guid.Empty, Guid.Empty);

    [Fact]
    public void A_creature_template_shows_the_registrys_result_of_a_changed_field()
    {
        var vukah = Template("Enemy_Vukah_Melee", "11111111-0000-0000-0000-000000000001");
        var fields = new Dictionary<string, JsonNode?>
        {
            ["level"] = 12, ["levelMax"] = 20, ["faction"] = "playerAlly", ["scale"] = 1.5, ["xp"] = 2.5, ["loot.slots.min"] = 2, ["loot.slots.max"] = 4,
        };
        var t = Creatures.WithRegistry(vukah, fields);
        Assert.Equal((12, 20, Faction.PlayerAlly, 1.5f, 2.5f, 2, 4), (t.Level, t.LevelMax, t.Faction, t.Scale, t.XpMod, t.LootSlotsMin, t.LootSlotsMax));
        Assert.Equal(vukah, Creatures.WithRegistry(vukah, new Dictionary<string, JsonNode?>()));  // nothing changed: the catalog's values
        Assert.Equal(vukah, Creatures.WithRegistry(vukah, new Dictionary<string, JsonNode?> { ["faction"] = "nobody", ["level"] = "high" }));
    }

    [Fact]
    public void Creature_ids_follow_the_registrys_rule()
    {
        var a = Template("Enemy_Twin", "aaaaaaaa-0000-0000-0000-000000000001");
        var b = Template("Enemy_Twin", "bbbbbbbb-0000-0000-0000-000000000002");
        var c = Template("", "cccccccc-0000-0000-0000-000000000003");
        var rows = RegistryRows.Parse("""{"generation":1,"fields":[{"registry":"creatures","id":"game:enemy_twin~aaaaaaaa","field":"level","result":9}]}""", 1)!;
        var ids = Creatures.RegistryIds([a, b, c], rows);
        Assert.Equal("game:enemy_twin~aaaaaaaa", ids[a.Id]);
        Assert.Equal("game:enemy_twin", ids[b.Id]);
        Assert.Equal("game:template_cccccccc", ids[c.Id]);
    }
}
