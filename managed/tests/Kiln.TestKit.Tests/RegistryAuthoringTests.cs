// SPDX-License-Identifier: MIT
#pragma warning disable KILNX031
using System.Text.Json.Nodes;
using TestMods;
using Xunit;
using DataRegistry = Kiln.Registry.Registry;

namespace Kiln.TestKit.Tests;

public sealed class RegistryAuthoringTests
{
    [Fact]
    public void ASeededAuthorRecordsIrAndExpiresCellsWithoutClaimingNativeAvailability()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<TkRegistryMod>(new ModManifest("tk-registry")); kiln.Boot();
        kiln.Registry.Seed("items", "game:wood", "maxStack", "10");
        var text = kiln.Registry.Author(mod);
        var ir = JsonNode.Parse(text!)!;
        Assert.Equal("remove", ir["edits"]![0]!["entry"]!.GetValue<string>());
        Assert.Equal("loot", ir["edits"]![0]!["registry"]!.GetValue<string>());
        Assert.Equal(15, ir["edits"]![1]!["op"]!.GetValue<int>());
        Assert.Equal("alter", ir["stage"]!.GetValue<string>());
        var add = JsonNode.Parse(kiln.Registry.Author(mod, phase: RegistryPhase.Add)!)!;
        Assert.Equal("add", add["stage"]!.GetValue<string>());
        Assert.Equal("tk-registry:logs", add["edits"]![0]!["id"]!.GetValue<string>());
        Assert.Equal("game:wood", add["edits"]![0]!["like"]!.GetValue<string>());
        Assert.Equal(17, add["edits"]![0]!["fields"]!["maxStack"]!.GetValue<int>());
        Assert.False(DataRegistry.Available);
        Assert.Contains(Coverage.All, row => row.Area == "Registry authoring" && row.Kind == CoverageKind.RecordingFake && row.Capabilities.Count == 0);
        kiln.Unload(mod); // the mod verifies that a retained cell failed closed and releases it
    }
    // 0.2.0-dev.32: Registry.Reauthor offline is recorded (the test runs the pass itself with Author); another point is
    // refused as in a game
    [Fact]
    public void ReauthorRequestsAreRecordedNotRun()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<TkRegistryMod>(new ModManifest("tk-registry")); kiln.Boot();
        Assert.True(kiln.As(mod, () => DataRegistry.Reauthor(RegistryEntryPoint.WorldLoad)));
        Assert.False(kiln.As(mod, () => DataRegistry.Reauthor(RegistryEntryPoint.ModLoad)));
        Assert.Equal(new[] { "tk-registry" }, kiln.Registry.Reauthors);
        Assert.True(kiln.HasLog("Reauthor(ModLoad) was not queued: only the WorldLoad point is authored again on request", mod.Id), kiln.DumpLogs());
        kiln.Unload(mod);
    }
    // 0.2.0-dev.32 round 2: buffs.magnitude, buffs.tick.interval, abilities.length, the impacts registry and items.launch author
    // offline over seeded values like every registry (a time as seconds, an enum by its Kiln name)
    [Fact]
    public void SpellFieldsAuthorOverSeededValues()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<TkSpellRegistryMod>(new ModManifest("tk-spells")); kiln.Boot();
        kiln.Registry.Seed("buffs", "game:buff_748645cd", "magnitude", "3");
        kiln.Registry.Seed("buffs", "game:buff_748645cd", "tick.interval", "0.9");
        kiln.Registry.Seed("abilities", "game:attack_player_staff_fixedanim_fireball_fast", "length", "2.083");
        kiln.Registry.Seed("impacts", "game:projectile_player_staff_fireball_1", "kind", "\"projectile\"");
        kiln.Registry.Seed("impacts", "game:projectile_player_staff_fireball_1", "lifetime", "5");
        kiln.Registry.Seed("impacts", "game:projectile_player_staff_fireball_1", "pushBack", "\"small\"");
        kiln.Registry.Seed("items", "game:ammo_t1_spell_fire_ball_lvl10", "launch.speed", "30");
        kiln.Registry.Seed("impacts", "game:projectile_player_staff_fireball_1", "radius", "0.25");
        kiln.Registry.Seed("impacts", "game:projectile_player_staff_fireball_1", "gravity", "0.1");
        kiln.Registry.Seed("items", "game:t1_gem_gemofbleeding", "gem.damage", "8");
        kiln.Registry.Seed("items", "game:t1_gem_gemofbleeding", "gem.debuffDuration", "6");
        kiln.Registry.Seed("items", "game:food_t6_dish_hydration_coffeeblack", "buff.duration", "3300");
        kiln.Registry.Seed("items", "game:food_t6_dish_hydration_coffeeblack", "bonus.stamina", "30");
        kiln.Registry.Seed("items", "game:food_t6_dish_hydration_coffeeblack", "bonus.meleeDamage", "0.06");
        kiln.Registry.Seed("items", "game:consumable_potion_health_t4", "restore.health", "800");
        kiln.Registry.Seed("items", "game:consumable_bandage_t1", "restore.healthShare", "0.04");
        var edits = JsonNode.Parse(kiln.Registry.Author(mod)!)!["edits"]!.AsArray();
        JsonNode? Op(string registry, string field) =>
            edits.FirstOrDefault(e => (string?)e!["registry"] == registry && (string?)e["field"] == field)?["op"];
        Assert.Equal(6.0, Op("buffs", "magnitude")!.GetValue<double>());
        Assert.Equal(0.45, Op("buffs", "tick.interval")!.GetValue<double>(), 6);
        Assert.Equal(1.583, Op("abilities", "length")!.GetValue<double>(), 6);
        Assert.Equal(8.0, Op("impacts", "lifetime")!.GetValue<double>());
        Assert.Equal("big", Op("impacts", "pushBack")!.GetValue<string>());
        Assert.Equal(40.0, Op("items", "launch.speed")!.GetValue<double>());
        Assert.Null(Op("impacts", "kind"));  // read-only: read, never written
        // dev.32 J1c
        Assert.Equal(0.5, Op("impacts", "radius")!.GetValue<double>(), 6);
        Assert.Equal(0.0, Op("impacts", "gravity")!.GetValue<double>());
        Assert.Equal(14.0, Op("items", "gem.damage")!.GetValue<double>());
        Assert.Equal(9.0, Op("items", "gem.debuffDuration")!.GetValue<double>(), 6);
        Assert.Equal(5400.0, Op("items", "buff.duration")!.GetValue<double>(), 6);
        Assert.Equal(50.0, Op("items", "bonus.stamina")!.GetValue<double>());
        Assert.Equal(0.1, Op("items", "bonus.meleeDamage")!.GetValue<double>(), 6);
        Assert.Equal(1000.0, Op("items", "restore.health")!.GetValue<double>(), 6);
        Assert.Equal(0.1, Op("items", "restore.healthShare")!.GetValue<double>(), 6);
        kiln.Unload(mod);
    }
    [Fact]
    public void MissingSeedsThrowInsteadOfInventingGameValues()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<TkRegistryMod>(new ModManifest("tk-registry")); kiln.Boot();
        MissingSeed(kiln, mod);
        kiln.Unload(mod);
    }
    // A caught exception's stack itself references the collectible author's method. Release the assertion's local first.
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static void MissingSeed(KilnHarness kiln, ModHandle mod)
        => Assert.Throws<KeyNotFoundException>(() => kiln.Registry.Author(mod));
}
