// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Villager.GoTo with a hold and a Follow's hold (Kiln.Creatures' VillagerHolds) without a game: the spot, the
/// GoTo it sends and sends again, the end of a hold, kiln.routines' hold per villager (a spot, a Follow, or both), and
/// which states a Follow's first look wakes. What the hold does at the villager's decisions is kiln.routines' (its host
/// tests: native/services/routines/tests).</summary>
public sealed class VillagerHoldTests
{
    private sealed class Game
    {
        public long Now = 1_000_000;
        public readonly Dictionary<EntityId, WorldPosition> Positions = [];
        public readonly Dictionary<EntityId, VillagerState> States = [];
        public readonly List<(uint Npc, WorldPosition At)> GoTos = [];
        public readonly List<uint> Held = [], Released = [];
        public bool HoldTakes = true, Available = true;

        public VillagerHolds Holds() => new()
        {
            Clock = () => Now,
            PositionOf = e => Positions.TryGetValue(e, out var p) ? p : null,
            StateOf = e => States.TryGetValue(e, out var s) ? s : VillagerState.Invalid,
            SendGoTo = (npc, at) => GoTos.Add((npc, at)),
            NativeHold = npc =>
            {
                if (HoldTakes) Held.Add(npc);
                return HoldTakes;
            },
            NativeRelease = npc => Released.Add(npc),
            Available = () => Available,
            CurrentMod = () => null,
        };
    }

    private static readonly EntityId E = new(42);
    private const uint Npc = 0x672da6c9;
    private static readonly WorldPosition Spot = new(100, 20, 100);

    private static Villager V() => new(E, Npc);

    [Fact]
    public void AHoldWalksToItsSpotOnceAndHoldsTheVillagerInKilnRoutines()
    {
        var g = new Game();
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromSeconds(60));
        Assert.Equal([(Npc, Spot)], g.GoTos);
        Assert.Equal([Npc], g.Held);
        Assert.True(h.IsHeld(E));
        Assert.True(h.NativeOn(E));
    }

    [Fact]
    public void OffItsSpotItIsSentBackAtMostEveryFewSecondsAndNeverMovedOtherwise()
    {
        var g = new Game();
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromMinutes(5));
        g.GoTos.Clear();
        // the game's walk ends about 3 m short: that is on the spot
        g.Positions[E] = new WorldPosition(102.5, 20, 101.5);
        g.States[E] = VillagerState.Idle;
        for (var i = 0; i < 10; i++)
        {
            g.Now += VillagerHolds.PumpMs;
            h.Pump();
        }
        Assert.Empty(g.GoTos);
        // a neighbour called it over (12 m away): the GoTo again, then not before ResendMs has passed
        g.Positions[E] = new WorldPosition(112, 20, 100);
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal([(Npc, Spot)], g.GoTos);
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Single(g.GoTos);
        g.Now += VillagerHolds.ResendMs;
        h.Pump();
        Assert.Equal(2, g.GoTos.Count);
        // on another floor (4.5 m up) counts as off the spot too
        g.Positions[E] = new WorldPosition(100, 24.5, 100);
        g.Now += VillagerHolds.ResendMs;
        h.Pump();
        Assert.Equal(3, g.GoTos.Count);
        Assert.Single(g.Held);  // one hold all along
    }

    [Fact]
    public void TheHoldEndsWithItsTimeAndWithTheVillagersDespawn()
    {
        var g = new Game();
        var h = g.Holds();
        g.Positions[E] = Spot;
        h.Start(V(), Spot, TimeSpan.FromSeconds(10));
        g.Now += 9_000;
        h.Pump();
        Assert.True(h.IsHeld(E));
        g.Now += 2_000;
        h.Pump();
        Assert.False(h.IsHeld(E));
        Assert.Equal([Npc], g.Released);
        Assert.Equal(0, h.Count);
        // gone from the world
        var k = g.Holds();
        g.Released.Clear();
        k.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.Positions.Remove(E);
        g.Now += VillagerHolds.PumpMs;
        k.Pump();
        Assert.False(k.IsHeld(E));
        Assert.Equal([Npc], g.Released);
    }

    [Fact]
    public void AnInfiniteHoldLastsUntilItIsEnded()
    {
        var g = new Game();
        var h = g.Holds();
        g.Positions[E] = Spot;
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.Now += (long)TimeSpan.FromDays(30).TotalMilliseconds;
        h.Pump();
        Assert.True(h.IsHeld(E));
        h.End(E);
        Assert.False(h.IsHeld(E));
        Assert.Equal([Npc], g.Released);
        h.End(E);  // again: nothing
        Assert.Single(g.Released);
    }

    [Fact]
    public void AFollowAndASpotShareTheVillagersOneHold()
    {
        var g = new Game();
        var h = g.Holds();
        h.Retain(E, Npc, VillagerHolds.ForFollow);
        Assert.Equal([Npc], g.Held);
        Assert.False(h.IsHeld(E));  // IsHeld of the spot; Villager.IsHeld adds IsFollowing
        Assert.True(h.NativeOn(E));
        h.Retain(E, Npc, VillagerHolds.ForSpot);
        Assert.Single(g.Held);
        h.Drop(E, VillagerHolds.ForSpot);
        Assert.Empty(g.Released);  // the Follow still holds it
        h.Drop(E, VillagerHolds.ForFollow);
        Assert.Equal([Npc], g.Released);
        // a hold kiln.routines did not take is not released either
        g.HoldTakes = false;
        g.Released.Clear();
        h.Retain(E, Npc, VillagerHolds.ForFollow);
        h.Drop(E, VillagerHolds.ForFollow);
        Assert.Empty(g.Released);
    }

    [Fact]
    public void AWorldStopForgetsEveryHoldWithoutReleasing()
    {
        var g = new Game();
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromSeconds(30));
        h.Clear();
        Assert.False(h.IsHeld(E));
        Assert.Empty(g.Released);  // kiln.routines forgets its own holds when the world stops
    }

    [Theory]
    [InlineData(0)]
    [InlineData(-5)]
    [InlineData(90_000)]  // more than a day
    public void AHoldOutOfRangeIsABadArgument(int seconds)
    {
        var g = new Game();
        var h = g.Holds();
        Assert.Throws<ArgumentOutOfRangeException>(() => h.Start(V(), Spot, TimeSpan.FromSeconds(seconds)));
        Assert.Throws<ArgumentOutOfRangeException>(() => h.Start(V(), new WorldPosition(double.NaN, 0, 0), TimeSpan.FromSeconds(5)));
        Assert.Empty(g.GoTos);
        Assert.Empty(g.Held);
    }

    [Fact]
    public void WithoutKilnRoutinesHoldsTheCallThrowsNamingTheCapability()
    {
        var g = new Game { Available = false };
        var h = g.Holds();
        var x = Assert.Throws<KilnUnavailableException>(() => h.Start(V(), Spot, TimeSpan.FromSeconds(5)));
        Assert.Equal(Villagers.HoldCapability, x.Capability);
        Assert.Empty(g.GoTos);
    }

    [Theory]
    [InlineData(VillagerState.Sleep, false, true)]
    [InlineData(VillagerState.FindBed, false, true)]
    [InlineData(VillagerState.Sleep, true, true)]
    [InlineData(VillagerState.Sitting, true, true)]
    [InlineData(VillagerState.Interacting, true, true)]
    [InlineData(VillagerState.NpcSocializing, true, true)]
    [InlineData(VillagerState.GoToTarget, true, true)]
    [InlineData(VillagerState.Sitting, false, false)]
    [InlineData(VillagerState.Idle, true, false)]
    [InlineData(VillagerState.Roam, true, false)]
    [InlineData(VillagerState.Start, true, false)]       // the game ignores a GoTo there
    [InlineData(VillagerState.AvoidWater, true, false)]  // the game's safety states stay the game's
    [InlineData(VillagerState.WaitingCloseToPlayer, true, false)]
    public void AFollowWakesASleeperAlwaysAndABusyVillagerAtItsFirstLook(VillagerState state, bool first, bool wakes) =>
        Assert.Equal(wakes, VillagerHolds.WantsWaking(state, first));
}
