// SPDX-License-Identifier: MIT
// Villager combat bodies (VillagerCombat.cs, docs/kiln/services/villager-bodies.md): VillagerCombatBlock staged in OnBoot and as JSON,
// refused at staging when its shape is wrong, lowered to the patches collector as "villagerCombat@<name>" (kiln.content expands it:
// native/services/content/tests/villagercombat_test.cpp); the companion tuning premade.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Blocks.Tests;

[Collection("boot generation")]  // BootGeneration is process-wide
public sealed class VillagerCombatTests
{
    private const string Gunther = "game:townsfolk_male_villager_01_gunthergaleforth", Hannah = "game:townsfolk_female_villager_01_hannahreed";

    private static BootContext Boot() => new("living-legends", 1, BootRoles.DedicatedServer, new UnavailableGameData());

    private static string Request(IEnumerable<BootStaged> staged) => new JsonObject
    {
        ["id"] = "living-legends", ["clients"] = "mod",
        ["staged"] = new JsonArray(staged.Select(s => (JsonNode)new JsonObject { ["kind"] = s.Kind, ["key"] = s.Key, ["json"] = s.Json }).ToArray()),
    }.ToJsonString();

    [Fact]
    public void A_villager_combat_block_is_staged_as_its_document_and_goes_to_the_patches_collector_as_villagerCombat_at_its_name()
    {
        var f = Boot();
        var staged = BootDefinitions.For(f).Define("sidekicks", new VillagerCombatBlock
        {
            Villagers = [Gunther, Hannah], Styles = [VillagerFightStyle.SwordAndShield, VillagerFightStyle.DualDaggers],
        });
        Assert.True(staged.Ok, staged.Reason);
        Assert.Equal(new BootBlockId<VillagerCombatBlock>("living-legends", "villagerCombat", "sidekicks"), staged.Reference);
        var one = Assert.Single(f.Staged);
        Assert.Equal("villagerCombat", one.Kind);
        // the document kiln.content reads (villagercombat.hpp parse), keys sorted, styles by their camelCase names
        Assert.Equal($$"""{"brain":"companion","styles":["swordAndShield","dualDaggers"],"villagers":["{{Gunther}}","{{Hannah}}"]}""", one.Json);
        // the defaults: sword and shield, the companion's brain
        var g = Boot();
        Assert.True(BootDefinitions.For(g).Define("plain", new VillagerCombatBlock { Villagers = [Gunther] }).Ok);
        Assert.Equal($$"""{"brain":"companion","styles":["swordAndShield"],"villagers":["{{Gunther}}"]}""", Assert.Single(g.Staged).Json);
        // the same from JSON (a blocks file's "villagerCombat" value)
        var h = Boot();
        Assert.True(BootDefinitions.For(h).DefineJson("villagerCombat", "sidekicks", $$"""
            { "villagers": ["{{Gunther}}", "{{Hannah}}"], "styles": ["swordAndShield", "dualDaggers"], }
            """).Ok);
        Assert.Equal(one.Json, Assert.Single(h.Staged).Json);
        // lowered: one document for the patches collector, keyed so kiln.content tells it from a resource patch; nothing compiled
        var r = JsonNode.Parse(BootLowering.LowerOwner(Request(f.Staged)))!.AsObject();
        Assert.True(r["ok"]!.GetValue<bool>(), (string?)r["reason"]);
        Assert.Equal(["villagerCombat/sidekicks"], r["definitions"]!.AsArray().Select(x => (string)x!));
        var doc = Assert.Single(r["docs"]!["patches"]!.AsArray())!;
        Assert.Equal("villagerCombat@sidekicks", (string?)doc["key"]);
        Assert.Equal(Gunther, (string?)doc["document"]!["villagers"]![0]);
        Assert.Empty(r["docs"]!["content"]!.AsArray());
    }

    [Fact]
    public void A_block_of_the_wrong_shape_throws_at_staging_and_names_the_member()
    {
        var d = BootDefinitions.For(Boot());
        void Bad(VillagerCombatBlock b, string part) => Assert.Contains(part, Assert.Throws<ArgumentException>(() => d.Define("bad", b)).Message);
        Bad(new VillagerCombatBlock(), "Villagers names at least one");
        Bad(new VillagerCombatBlock { Villagers = [""] }, "Villagers[0] is empty");
        Bad(new VillagerCombatBlock { Villagers = [Gunther, Gunther.ToUpperInvariant()] }, "named twice");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [] }, "Styles names at least one");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [VillagerFightStyle.Hammer, VillagerFightStyle.Hammer] }, "named twice");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [(VillagerFightStyle)9] }, "not a fight style");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Brain = "still" }, "Brain \"still\"");
        Assert.Throws<ArgumentException>(() => d.DefineJson("villagerCombat", "unknown", $$"""{ "villager": ["{{Gunther}}"] }"""));
        Assert.Throws<ArgumentException>(() => d.DefineJson("villagerCombat", "bow", $$"""{ "villagers": ["{{Gunther}}"], "styles": ["bow"] }"""));
        // every brain of the premades a villager fights with
        foreach (var brain in new[] { "companion", "vukah", "scavenger", "heavy" })
            Assert.True(d.Define("brain-" + brain, new VillagerCombatBlock { Villagers = [Gunther], Brain = brain }).Ok);
    }

    [Fact]
    public void The_companion_premade_fights_without_roaming_investigating_fleeing_calling_or_taunting()
    {
        var c = AIs.Companion;
        Assert.Equal("companion", c.Key);
        Assert.Equal("Player_Companion_Skeleton_Melee_GemOfNecromancy", c.Template);
        Assert.Contains(c, AIBlock.All);
        var off = AiLowering.Disabled(c);
        foreach (var f in new[] { EnemyFeatures.Roaming, EnemyFeatures.Investigate, EnemyFeatures.FleeHome, EnemyFeatures.CallForHelp,
                     EnemyFeatures.TriggerAlarm, EnemyFeatures.Interact, EnemyFeatures.UseTaunt, EnemyFeatures.Prowl, EnemyFeatures.IdleTurn })
            Assert.True((off & f) == f, $"{f} is off");
        Assert.True((AiLowering.Enabled(c) & EnemyFeatures.Run) == EnemyFeatures.Run, "it runs to keep up");
        Assert.Equal(EnemyFeatures.None, AiLowering.Enabled(c) & off);
    }
}
