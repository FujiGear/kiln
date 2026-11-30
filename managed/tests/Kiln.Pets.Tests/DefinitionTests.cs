// SPDX-License-Identifier: MIT
// Package 1 (19d §5.1): pet definitions. Ranges are refused by field; the creature is a Kiln id Kiln translates (the
// creatures registry's id rules), never a game name; the same definition twice is one; a definition cannot change while its
// pets have bodies; the defaults are the safe ones and every one is the mod's to change.
using Kiln;
using Xunit;

[assembly: CollectionBehavior(DisableTestParallelization = true)]
namespace Kiln.PetsTests;

internal sealed class FakeCreatures : IPetCreatureSource
{
    public bool Ready { get; set; } = true;
    public List<(Guid Template, string Name, CreatureKind Kind, int LevelMax, bool Boss)> Templates { get; } =
    [
        (new Guid("11111111-0000-0000-0000-000000000001"), "Enemy_WildBeast_Wolf", CreatureKind.Enemy, 25, false),
        (new Guid("22222222-0000-0000-0000-000000000002"), "Enemy_Vukah_Melee", CreatureKind.Enemy, 60, false),
        (new Guid("33333333-0000-0000-0000-000000000003"), "Animal_Dog", CreatureKind.Animal, 10, false),
        (new Guid("44444444-0000-0000-0000-000000000004"), "Enemy_Twin", CreatureKind.Enemy, 10, false),
        (new Guid("55555555-0000-0000-0000-000000000005"), "Enemy_Twin", CreatureKind.Enemy, 10, false),
        (new Guid("66666666-0000-0000-0000-000000000006"), "", CreatureKind.Enemy, 10, false),
        (new Guid("77777777-0000-0000-0000-000000000007"), "Boss_Fell", CreatureKind.Enemy, 30, true),
        (new Guid("88888888-0000-0000-0000-000000000008"), "Animal_Wildlife_Dog", CreatureKind.Wildlife, 10, false),
        (new Guid("99999999-0000-0000-0000-000000000009"), "NPC_Farmer", CreatureKind.Villager, 10, false),
    ];

    public PetCreatureInfo? Resolve(string id, out string? reason)
    {
        var (g, why) = PetCreatures.Match(id, Templates.Select(t => (t.Template, t.Name)));
        reason = why;
        if (why is not null) return null;
        var t = Templates.First(x => x.Template == g);
        // as kiln.creatures names a template its catalog has no name for: made from its template name ("Wild Beast Wolf")
        return new PetCreatureInfo(id, g, null, t.LevelMax, DisplayNames.Derived(t.Name, id), PetCreatures.ProblemOf(id, t.Kind, t.Boss), t.Kind);
    }
}

public sealed class DefinitionTests : IDisposable
{
    private readonly FakeCreatures _creatures = new();

    public DefinitionTests()
    {
        PetsRuntime.ResetForTests();
        PetCreatures.ResetForTests();
        PetCreatures.Source = _creatures;
    }

    public void Dispose()
    {
        PetsRuntime.ResetForTests();
        PetCreatures.ResetForTests();
    }

    private static PetDefinition Wolf(string id = "mod-a:wolf") => new() { Id = id, Creature = "game:enemy_wildbeast_wolf" };

    [Fact]
    public void A_definition_registers_and_reads_back()
    {
        var r = Pets.DefineAs(Wolf(), "mod-a");
        Assert.True(r.Ok, r.Reason);
        Assert.Same(r.Definition, Pets.Definition("mod-a:wolf"));
        Assert.Contains(Pets.Definitions, d => d.Id == "mod-a:wolf");
    }

    [Fact]
    public void The_defaults_protect_players_and_leave_a_bodyless_anchor()
    {
        var d = Wolf();
        Assert.Equal(PetPvpMode.Off, d.Targets.Pvp);
        Assert.Null(d.Targets.HostileFactions);
        Assert.Equal(PetDownedOutcome.RecoveryAnchor, d.Downed.Outcome);
        Assert.Equal(PetMovementMode.QueryInput, d.Movement.Mode);
        Assert.True(d.Revive.Allowed);
        Assert.Null(d.Revive.Cost);
        Assert.Equal(1, d.Limits.LivePerCharacter);
        Assert.Equal(32, d.Limits.RetainedPerCharacter);
        Assert.Equal(16, d.Limits.LivePerWorld);
        // the hostile list never names players or their allies
        Assert.DoesNotContain(Faction.Player, PetTargetPolicy.DefaultHostileFactions);
        Assert.DoesNotContain(Faction.PlayerAlly, PetTargetPolicy.DefaultHostileFactions);
        Assert.Equal(8, PetTargetPolicy.DefaultHostileFactions.Count);
    }

    [Fact]
    public void The_same_definition_again_is_one_and_posts_nothing_new()
    {
        Assert.True(Pets.DefineAs(Wolf(), "mod-a").Ok);
        PetsRuntime.DrainEventsForTests(out var first);
        Assert.Single(first);
        Assert.True(Pets.DefineAs(Wolf() with { Targets = new PetTargetPolicy() }, "mod-a").Ok);
        PetsRuntime.DrainEventsForTests(out var second);
        Assert.Empty(second);
    }

    [Fact]
    public void Another_definition_replaces_it_unless_its_pets_are_in_use()
    {
        Assert.True(Pets.DefineAs(Wolf(), "mod-a").Ok);
        var changed = Wolf() with { Name = "Rex" };
        Assert.True(Pets.DefineAs(changed, "mod-a").Ok);
        Assert.Equal("Rex", Pets.Definition("mod-a:wolf")!.Name);
        PetsRuntime.InUse = id => id == "mod-a:wolf";
        var refused = Pets.DefineAs(Wolf() with { Name = "Max" }, "mod-a");
        Assert.False(refused.Ok);
        Assert.StartsWith("DefinitionInUse", refused.Reason, StringComparison.Ordinal);
        Assert.Equal("Rex", Pets.Definition("mod-a:wolf")!.Name);
    }

    [Theory]
    [InlineData("game:enemy_nowhere", "CreatureUnknown")]
    [InlineData("game:enemy_twin", "CreatureAmbiguous")]
    [InlineData("game:npc_farmer", "CreatureUnsupported")]
    [InlineData("game:boss_fell", "CreatureUnsupported")]
    [InlineData("other-mod:wolf", "CreatureUnknown")]
    public void A_creature_Kiln_cannot_make_a_pet_of_is_refused_with_its_reason(string creature, string reason)
    {
        var r = Pets.DefineAs(Wolf() with { Creature = creature }, "mod-a");
        Assert.False(r.Ok);
        Assert.StartsWith(reason, r.Reason, StringComparison.Ordinal);
        Assert.Null(Pets.Definition("mod-a:wolf"));
    }

    [Theory]
    [InlineData("game:enemy_twin~44444444")]
    [InlineData("game:enemy_twin~55555555")]
    [InlineData("game:template_66666666")]
    [InlineData("game:enemy_vukah_melee")]
    public void The_registry_id_rules_name_one_template(string creature)
    {
        var r = Pets.DefineAs(Wolf() with { Creature = creature }, "mod-a");
        Assert.True(r.Ok, r.Reason);
    }

    [Fact]
    public void A_creature_block_registered_by_Kiln_Blocks_is_a_creature()
    {
        PetCreatures.RegisterBlock("mod-b:wolf", "mod-b:wolf", Guid.NewGuid(), "mod-b.wolf", 0, "Wolf");
        Assert.True(Pets.DefineAs(Wolf("mod-b:pet") with { Creature = "mod-b:wolf" }, "mod-b").Ok);
    }

    [Fact]
    public void Before_the_games_creatures_are_readable_a_definition_waits_for_its_first_body()
    {
        _creatures.Ready = false;
        Assert.True(Pets.DefineAs(Wolf() with { Creature = "game:enemy_nowhere" }, "mod-a").Ok);
    }

    [Fact]
    public void The_level_is_bounded_by_the_creatures_highest_level()
    {
        var e = Assert.Throws<ArgumentException>(() => Pets.DefineAs(Wolf() with { Level = new PetLevelPolicy { Level = 26 } }, "mod-a"));
        Assert.Contains("level.level", e.Message, StringComparison.Ordinal);
        Assert.True(Pets.DefineAs(Wolf() with { Level = new PetLevelPolicy { Level = 25 } }, "mod-a").Ok);
    }

    [Theory]
    [InlineData("Mod-A:wolf")]
    [InlineData("wolf")]
    [InlineData("a:b:c")]
    [InlineData("mod a:wolf")]
    public void An_id_that_is_no_Kiln_id_is_refused(string id)
    {
        var e = Assert.Throws<ArgumentException>(() => Pets.DefineAs(Wolf(id), "mod-a"));
        Assert.Contains("id", e.Message, StringComparison.Ordinal);
    }

    [Fact]
    public void A_cost_must_name_an_item_and_a_count()
    {
        Assert.Throws<ArgumentException>(() => Pets.DefineAs(Wolf() with { Revive = new PetRevivePolicy { Cost = new PetCostDefinition(new ItemId(0), 1) } }, "mod-a"));
        Assert.Throws<ArgumentException>(() => Pets.DefineAs(Wolf() with { Revive = new PetRevivePolicy { Cost = new PetCostDefinition(new ItemId(5), 1000) } }, "mod-a"));
        Assert.True(Pets.DefineAs(Wolf() with { Revive = new PetRevivePolicy { Cost = new PetCostDefinition(new ItemId(5), 3) } }, "mod-a").Ok);
    }

    // review of dev.32 pets: Define took FarmAnimal as a hostile faction while kiln.pets' native bind refuses a mask with
    // the players' side or farm animals in it, so every summon of such a pet failed ProtectionRefused
    [Fact]
    public void A_hostile_list_the_native_guard_would_refuse_is_refused_at_define()
    {
        var e = Assert.Throws<ArgumentException>(() => Pets.DefineAs(Wolf() with { Targets = new PetTargetPolicy { HostileFactions = [Faction.FarmAnimal] } }, "mod-a"));
        Assert.Contains("targets.hostileFactions", e.Message, StringComparison.Ordinal);
        const uint nativeNeverFair = (1u << 7) | (1u << 8) | (1u << 11) | (1u << 12);   // pets_safety.cpp kNeverFair
        foreach (var f in Enum.GetValues<Faction>())
        {
            var d = Wolf() with { Targets = new PetTargetPolicy { HostileFactions = [f] } };
            bool ok;
            try { ok = Pets.DefineAs(d, "mod-a").Ok; }
            catch (ArgumentException) { ok = false; }
            if (ok) Assert.Equal(0u, d.Targets.HostileMask & nativeNeverFair);
        }
    }

    [Fact]
    public void The_hostile_mask_is_the_factions_bits()
    {
        Assert.Equal((1u << 3) | (1u << 6), new PetTargetPolicy { HostileFactions = [Faction.Vukah, Faction.WildBeast] }.HostileMask);
        Assert.Equal(0u, new PetTargetPolicy { HostileFactions = [] }.HostileMask);
    }

    private sealed class FakeBrains(params string[] withBrain) : IPetBrains
    {
        public bool HasBrain(string variant) => withBrain.Contains(variant);
        public void Start(EntityId body, string variant, ControlLeaseId lease) { }
        public void Stop(EntityId body) { }
    }

    // PETS-2 item 3: movement mode Brain needs a creature block whose behaviour has a brain
    [Fact]
    public void Brain_movement_needs_a_creature_block_with_a_brain()
    {
        var was = PetsRuntime.Brains;
        PetsRuntime.Brains = new FakeBrains("mod-a:minded");
        try
        {
            PetCreatures.RegisterBlock("mod-a:minded", "mod-a:minded", Guid.NewGuid(), "mod-a:minded", 20, "Minded");
            PetCreatures.RegisterBlock("mod-a:plain", "mod-a:plain", Guid.NewGuid(), "mod-a:plain", 20, "Plain");
            var brain = new PetMovementPolicy { Mode = PetMovementMode.Brain };
            var ok = PetsRuntime.Define(new PetDefinition { Id = "mod-a:minded-pet", Creature = "mod-a:minded", Movement = brain }, "mod-a");
            Assert.True(ok.Ok, ok.Reason);
            var plain = PetsRuntime.Define(new PetDefinition { Id = "mod-a:plain-pet", Creature = "mod-a:plain", Movement = brain }, "mod-a");
            Assert.False(plain.Ok);
            Assert.StartsWith("CreatureUnsupported", plain.Reason);
            var game = PetsRuntime.Define(new PetDefinition { Id = "mod-a:game-pet", Creature = "game:enemy_wildbeast_wolf", Movement = brain }, "mod-a");
            Assert.False(game.Ok);
            Assert.Contains("creature block", game.Reason);
            PetsRuntime.Brains = null;   // no brain host at all (Kiln.Blocks has no creature with a brain)
            Assert.False(PetsRuntime.Define(new PetDefinition { Id = "mod-a:minded-pet2", Creature = "mod-a:minded", Movement = brain }, "mod-a").Ok);
        }
        finally { PetsRuntime.Brains = was; }
    }

    // review of PETS-2: the pet-body mark outlived its world. The roster forgets a world's bodies when it ends without
    // retiring them (they went with it), so their ids stayed marked: a creature of the next world that got such an id was a
    // "pet body" (Kiln.Blocks never ran its brain and dropped its moves, Pets.Adopt refused it AlreadyAPet)
    [Fact]
    public void A_pet_body_mark_holds_in_its_own_world_only()
    {
        var was = PetsRuntime.WorldEpochNow;
        ulong epoch = 1;
        PetsRuntime.WorldEpochNow = () => epoch;
        var old = new EntityId(41001);
        var now = new EntityId(41002);
        try
        {
            PetsRuntime.BodyMade(old);
            Assert.True(PetsRuntime.IsPetBody(old));
            epoch = 2;   // the world ended, another started
            Assert.False(PetsRuntime.IsPetBody(old));
            PetsRuntime.BodyMade(now);
            Assert.True(PetsRuntime.IsPetBody(now));
            Assert.False(PetsRuntime.IsPetBody(old));
            PetsRuntime.BodyGone(now);
            Assert.False(PetsRuntime.IsPetBody(now));
        }
        finally
        {
            PetsRuntime.BodyGone(old);
            PetsRuntime.BodyGone(now);
            PetsRuntime.WorldEpochNow = was;
        }
    }

    // PETS-2 item 2: wildlife and farm animals walk and can be pets; they cannot be the game's enemy guard (no enemy AI)
    [Fact]
    public void Wildlife_and_farm_animals_can_be_pets_that_walk_but_never_the_games_guard()
    {
        Assert.True(Pets.DefineAs(Wolf() with { Id = "mod-a:dog", Creature = "game:animal_wildlife_dog" }, "mod-a").Ok);
        Assert.True(Pets.DefineAs(Wolf() with { Id = "mod-a:farm-dog", Creature = "game:animal_dog" }, "mod-a").Ok);
        var guard = Pets.DefineAs(Wolf() with { Id = "mod-a:guard-dog", Creature = "game:animal_wildlife_dog", Movement = new PetMovementPolicy { Mode = PetMovementMode.EngineGuard } }, "mod-a");
        Assert.False(guard.Ok);
        Assert.StartsWith("CreatureUnsupported", guard.Reason);
        Assert.Contains("EngineGuard", guard.Reason);
        Assert.Null(PetCreatures.ProblemOf("game:x", CreatureKind.Animal, false));
        Assert.NotNull(PetCreatures.ProblemOf("game:x", CreatureKind.Wildlife, true));
        Assert.NotNull(PetCreatures.ProblemOf("game:x", CreatureKind.Villager, false));
        Assert.NotNull(PetCreatures.ProblemOf("game:x", CreatureKind.None, false));
    }

    // INT2 (review of API-SHAPE-2): Pets.Definition is any-thread, so what it returns is Kiln's copy, never the mod's own
    // HostileFactions list (Taming's Owned(d) for the same issue): a list the mod changes later changes nothing
    [Fact]
    public void A_definitions_hostile_factions_are_Kilns_copy_so_the_mods_list_changed_later_changes_nothing()
    {
        var mine = new List<Faction> { Faction.Fogger };
        var r = Pets.DefineAs(Wolf() with { Targets = new PetTargetPolicy { HostileFactions = mine } }, "mod-a");
        Assert.True(r.Ok, r.Reason);
        mine.Add(Faction.Vukah);   // the mod keeps its list and changes it after Define
        foreach (var seen in new[] { Pets.Definition("mod-a:wolf")!, Pets.Definitions.Single(), r.Definition! })
        {
            Assert.Equal([Faction.Fogger], seen.Targets.HostileFactions!);
            Assert.False(seen.Targets.HostileFactions is List<Faction> || seen.Targets.HostileFactions is Faction[]);   // nobody's to change
            Assert.Equal(1u << (byte)Faction.Fogger, seen.Targets.HostileMask);
        }
        Assert.True(Pets.DefineAs(Wolf() with { Targets = new PetTargetPolicy { HostileFactions = [Faction.Fogger] } }, "mod-a").Ok);   // the same by value
    }
}
