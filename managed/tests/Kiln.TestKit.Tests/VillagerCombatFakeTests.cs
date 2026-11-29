// SPDX-License-Identifier: MIT
// The kit's fake game side of villager combat (Fakes/VillagerCombat/): Kiln.Creatures' own VillagerCombat runs on it, as a
// mod's test would use it. What the real game side does is managed/tests/Kiln.Blocks.Tests/VillagerFightTests.cs and the
// native host suites.
using Xunit;

namespace Kiln.TestKit.Tests;

public sealed class VillagerCombatFakeTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000);
    private static readonly EntityId Player = new(1);

    [Fact]
    public void AnEscortSwitchesTheBrainsAndStandGivesThemBack()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var vc = kiln.VillagerCombat;
        var gunther = vc.AddVillager(Home);
        var plain = vc.AddVillager(Home, combatBody: false);
        vc.AddPlayer(Player, Home with { X = 1003 }, level: 20);
        var changes = new List<VillagerCombatChangedEvent>();
        kiln.Run(() => Events.On<VillagerCombatChangedEvent>(changes.Add));
        Assert.True(kiln.Run(() => VillagerCombat.Available));
        Assert.False(kiln.Run(() => VillagerCombat.CanFight(plain)));
        Assert.Equal(VillagerCombatRefusal.NotCombatReady,
            kiln.Run(() => VillagerCombat.Fight(plain, new VillagerFightOrder.Escort(Player))).Refusal);
        var r = kiln.Run(() => VillagerCombat.Fight(gunther, new VillagerFightOrder.Escort(Player)));
        Assert.True(r.Ok, r.Reason);
        Assert.True(vc.WorkerSkipped(gunther));
        Assert.True(vc.BrainOn(gunther));
        Assert.Equal(VillagerCombatMode.Fighting, vc.GuardMode(gunther));
        Assert.Contains(vc.Calls, c => c.Contains("level 20"));
        Assert.Equal(VillagerCombatMode.Fighting, kiln.Run(() => VillagerCombat.Get(gunther))!.Mode);
        // the player leaves: he stands down at the next pump
        vc.RemovePlayer(Player);
        kiln.Step(20);
        Assert.False(vc.BrainOn(gunther));
        Assert.False(vc.WorkerSkipped(gunther));
        Assert.Equal(VillagerCombatMode.Civilian, vc.GuardMode(gunther));
        Assert.Null(kiln.Run(() => VillagerCombat.Get(gunther)));
        Assert.Equal(VillagerCombatChange.PlayerLeft, changes[^1].Reason);
    }

    [Fact]
    public void ADowningLastsItsPolicysTimeOnTheVirtualClock()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var vc = kiln.VillagerCombat;
        var hannah = vc.AddVillager(Home, health: 2000);
        var policy = new VillagerDownedPolicy { Duration = TimeSpan.FromSeconds(2), Then = VillagerDownedOutcome.Recover };
        Assert.True(kiln.Run(() => VillagerCombat.Fight(hannah, new VillagerFightOrder.Hold(Home), new VillagerFightOptions { Downed = policy })).Ok);
        var downing = new List<VillagerDowningEvent>();
        var up = new List<VillagerRecoveredEvent>();
        kiln.Run(() => Events.On<VillagerDowningEvent>(downing.Add));
        kiln.Run(() => Events.On<VillagerRecoveredEvent>(up.Add));
        vc.Down(hannah);
        Assert.Single(downing);
        Assert.Equal(VillagerCombatMode.Downed, kiln.Run(() => VillagerCombat.Get(hannah))!.Mode);
        Assert.False(vc.BrainOn(hannah));
        Assert.True(vc.WorkerSkipped(hannah));  // he lies where he fell
        kiln.Step(25);  // about a second
        Assert.Empty(up);
        kiln.Step(40);  // past two seconds
        var u = Assert.Single(up);
        Assert.Equal(VillagerDownedOutcome.Recover, u.Outcome);
        Assert.Equal(500, vc.Health(hannah));
        Assert.True(vc.BrainOn(hannah));
        Assert.Equal(VillagerCombatMode.Fighting, kiln.Run(() => VillagerCombat.Get(hannah))!.Mode);
    }

    [Fact]
    public void AWatchFightsWhenAHostileComesNear()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var vc = kiln.VillagerCombat;
        var oscar = vc.AddVillager(Home);
        Assert.True(kiln.Run(() => VillagerCombat.Fight(oscar, new VillagerFightOrder.Watch(Home, 20))).Ok);
        kiln.Step(30);
        Assert.False(vc.BrainOn(oscar));
        var vukah = vc.AddHostile(Home with { X = 1010 });
        kiln.Step(30);
        Assert.True(vc.BrainOn(oscar));
        Assert.Equal(VillagerCombatMode.Fighting, kiln.Run(() => VillagerCombat.Get(oscar))!.Mode);
        vc.Kill(vukah);
        kiln.Step(400);  // past the 10 s calm (40.8 ms a step)
        Assert.False(vc.BrainOn(oscar));
        Assert.Equal(VillagerCombatMode.Civilian, kiln.Run(() => VillagerCombat.Get(oscar))!.Mode);
        vc.SetUnavailable("offline in this test");
        Assert.Equal(VillagerCombatRefusal.Unavailable,
            kiln.Run(() => VillagerCombat.Fight(vc.AddVillager(Home), new VillagerFightOrder.Hold(Home))).Refusal);
    }

    [Fact]
    public void AStyleWithoutMovesThatLandIsRefusedAsInTheBuild()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var vc = kiln.VillagerCombat;
        var gunther = vc.AddVillager(Home);
        var r = kiln.Run(() => VillagerCombat.Fight(gunther, new VillagerFightOrder.Hold(Home),
            new VillagerFightOptions { Style = VillagerFightStyle.Greatsword }));
        Assert.Equal(VillagerCombatRefusal.NotCombatReady, r.Refusal);
        Assert.Contains("weapon tag", r.Reason);
        Assert.False(vc.WorkerSkipped(gunther));
        Assert.Null(kiln.Run(() => VillagerCombat.Get(gunther)));
        Assert.True(kiln.Run(() => VillagerCombat.Fight(gunther, new VillagerFightOrder.Hold(Home),
            new VillagerFightOptions { Style = VillagerFightStyle.DualDaggers })).Ok);
        Assert.Equal(VillagerFightStyle.DualDaggers, kiln.Run(() => VillagerCombat.Get(gunther))!.Style);
    }
}
