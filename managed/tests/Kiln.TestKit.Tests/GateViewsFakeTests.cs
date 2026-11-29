// SPDX-License-Identifier: MIT
// INT3: the kit's kiln.gate (Fakes/Gate/) and kiln.registry.view (Fakes/RegistryViews/) in a KilnHarness: a mod's Gate writes
// land at the next step in order, a hold applies at every step and clamps a write, a refusal carries its reason; a mod's
// RegistryViews reads come from the entries the test adds.
#pragma warning disable KILNX031, KILNX032
using Kiln.Registry;
using Xunit;

namespace Kiln.TestKit.Tests;

public sealed class GateViewsFakeTests
{
    private sealed class GateMod : Mod;

    private static readonly GateField<int> Health = new("creatureState", "health");
    private static readonly GateField<int> MaxStack = new("items", "maxStack", GateSpace.Definitions);

    [Fact]
    public void A_mods_gate_write_lands_at_the_next_step_and_a_hold_clamps_it()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<GateMod>(new ModManifest("gate-kit"));
        kiln.Step();
        var wolf = GateKey.Of(new EntityRef(new EntityId(4711), 3));
        kiln.Gate.Set(Health, wolf, 100);
        Assert.Equal(100, kiln.As(mod, () => Gate.Read(Health, wolf)));
        var t = kiln.As(mod, () => Gate.Write(Health, wolf, 25, GateOp.Add));
        Assert.Equal(GateOutcome.Queued, kiln.As(mod, () => t.Poll()).Outcome);
        kiln.Step();
        Assert.Equal(125, kiln.Gate.Get(Health, wolf));
        Assert.Equal(GateOutcome.Applied, kiln.As(mod, () => t.Poll()).Outcome);
        var w = Assert.Single(kiln.Gate.Writes);
        Assert.Equal(("creatureState.health", GateOp.Add, 25L), (w.Field, w.Op, w.Value.Integer));

        // a max hold of 110: the field stays there, and a later write above it is clamped
        var hold = kiln.As(mod, () => Gate.Hold(Health, wolf, GateHoldKind.Max, 110));
        kiln.Step();
        Assert.Equal(110, kiln.Gate.Get(Health, wolf));
        var t2 = kiln.As(mod, () => Gate.Write(Health, wolf, 500));
        kiln.Step();
        Assert.Equal(110, kiln.Gate.Get(Health, wolf));
        Assert.Equal(GateOutcome.Clamped, kiln.As(mod, () => t2.Poll()).Outcome);
        Assert.Single(kiln.Gate.Holds);
        kiln.As(mod, () => hold.Dispose());
        Assert.Empty(kiln.Gate.Holds);

        // a definitions id is its own key; a refused field says why
        var wood = GateKey.Id("game:wood");
        kiln.As(mod, () => Gate.Write(MaxStack, wood, 200));
        kiln.Step();
        Assert.Equal(200, kiln.Gate.Get(MaxStack, wood));
        Assert.Null(kiln.Gate.Get(MaxStack, GateKey.Id("game:stone")));
        kiln.Gate.Refuse(Health, "gate:unmapped: not on this build");
        var t3 = kiln.As(mod, () => Gate.Write(Health, GateKey.Of(new EntityRef(new EntityId(9), 1)), 1));
        Assert.Equal(GateOutcome.Refused, kiln.As(mod, () => t3.Poll()).Outcome);
        Assert.Contains(Coverage.All, r => r.Area.StartsWith("Kiln.Gate", StringComparison.Ordinal) && r.Kind == CoverageKind.RecordingFake);
    }

    [Fact]
    public void A_mods_registry_views_read_the_entries_the_test_added()
    {
        using var kiln = new KilnHarness();
        var mod = kiln.Load<GateMod>(new ModManifest("views-kit"));
        kiln.Step();
        kiln.Views
            .Add("quest", "game:quest_main", new { xpReward = 50, kind = "main", rewardItems = new[] { new { item = "game:wood", count = 2 } } })
            .Add("quest", "game:quest_side", new { xpReward = 40, kind = "side" });
        Assert.True(kiln.As(mod, () => RegistryViews.Available));
        var quest = kiln.As(mod, () => RegistryViews.Find("quest"))!;
        Assert.NotNull(quest);
        Assert.Equal(["game:quest_main", "game:quest_side"], kiln.As(mod, () => quest.Select("*").Select(i => i.Value).ToArray()));
        Assert.Equal(["game:quest_side"], kiln.As(mod, () => quest.Select("game:quest_s*").Select(i => i.Value).ToArray()));
        Assert.True(kiln.As(mod, () => quest.TryRead(new RegistryId("game:quest_main"), "xpReward", out var xp, out _) && xp!.GetValue<int>() == 50));
        Assert.True(kiln.As(mod, () => quest.TryRead(new RegistryId("game:quest_main"), "rewardItems[0].item", out var item, out _) &&
                                       item!.GetValue<string>() == "game:wood"));
        Assert.False(kiln.As(mod, () => quest.TryRead(new RegistryId("game:quest_side"), "rewardItems", out _, out var why) || why.Length == 0));
        Assert.True(kiln.Views.Calls > 0);
    }
}
