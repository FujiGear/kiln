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
        // the game's leash (since review): a home, the leash the villager reads, HoldAt's layer
        public long Session = 1;
        public WorldPosition? Home;
        public double TemplateLeash = 51;
        public double? Layer;                      // HoldAt's layer (bed radius) while on
        public double? ModOnTop;                   // a mod's SetRanges(bed) written over it
        public bool CopiesWork = true;
        public readonly List<double> Widens = [];
        public int Narrows, NarrowAlls;
        public readonly List<string> Warnings = [];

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
            Session = () => Session,
            HomeOf = _ => Home,
            LeashOf = _ => ModOnTop is { } m ? Math.Max(8, m) + 1 : Layer is { } l ? Math.Max(TemplateLeash, l + 1) : TemplateLeash,
            Widen = (_, r) =>
            {
                Widens.Add(r);
                if (!CopiesWork) return false;
                Layer = r;
                ModOnTop = null;  // Kiln's layer is the one written last now
                return true;
            },
            Narrow = _ =>
            {
                Narrows++;
                Layer = null;
                return true;
            },
            NarrowAll = () =>
            {
                NarrowAlls++;
                Layer = null;
            },
            Warn = Warnings.Add,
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

    // ---- review (0.2.0-dev.31.33): HoldAt widens the game's leash for a far spot, as Stay does ----

    private static readonly WorldPosition Home = new(0, 20, 0);

    [Fact]
    public void ASpotFartherThanTheLeashWidensHoldAtsOwnLayerAndTheEndNarrowsIt()
    {
        var g = new Game { Home = Home };
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromMinutes(5));  // 141 m from home: beyond the game's 51 m
        Assert.Equal([256.0], g.Widens);
        Assert.Equal(256.0, h.Widened(E));
        g.Positions[E] = Spot;
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Single(g.Widens);  // read, not written again
        h.End(E);
        Assert.Equal(1, g.Narrows);
        Assert.Null(g.Layer);
    }

    // Villager.SetHome (since 0.2.0-dev.31.33, ll-api2): a home set during a hold is the one its layer has to reach from.
    [Fact]
    public void AHomeSetFartherFromTheSpotDuringAHoldWidensItsLayerAgain()
    {
        var g = new Game { Home = Home };
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromMinutes(5));  // 141 m from home: 256
        g.Positions[E] = Spot;
        g.Home = Spot with { X = Spot.X + 400 };       // SetHome's write landed: 400 m from the spot
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal([256.0, 512.0], g.Widens);
        Assert.Equal(512.0, h.Widened(E));
        g.Home = Spot with { X = Spot.X - 20 };        // back near the spot: the wider layer stays until the hold ends
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal(2, g.Widens.Count);
    }

    [Fact]
    public void ASpotNearHomeWidensNothing()
    {
        var g = new Game { Home = Spot with { X = Spot.X - 20 } };
        var h = g.Holds();
        h.Start(V(), Spot, TimeSpan.FromMinutes(5));
        g.Positions[E] = Spot;
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        h.End(E);
        Assert.Empty(g.Widens);
        Assert.Equal(0, g.Narrows);
    }

    [Fact]
    public void AModsSetRangesWrittenOverHoldAtsLayerIsUndoneAtTheNextPump()
    {
        var g = new Game { Home = Home };
        var h = g.Holds();
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.Positions[E] = Spot;
        g.ModOnTop = 120;  // the layer written last is the one the game reads: 121 m, and he stands 141 m out
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal([256.0, 256.0], g.Widens);
        Assert.Null(g.ModOnTop);
    }

    [Fact]
    public void ARefusedCopyIsAskedOnceAndSaidOnce()
    {
        var g = new Game { Home = Home, CopiesWork = false };
        var h = g.Holds();
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.Positions[E] = Spot;
        for (var i = 0; i < 3; i++)
        {
            g.Now += VillagerHolds.PumpMs;
            h.Pump();
        }
        Assert.Single(g.Widens);
        Assert.Single(g.Warnings);
        Assert.True(h.IsHeld(E));  // held anyway: the game's way home may take it, which the docs say
    }

    [Fact]
    public void ItIsNotSentAgainWhileItWalksThere()
    {
        var g = new Game();
        var h = g.Holds();
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.GoTos.Clear();
        g.Positions[E] = new WorldPosition(60, 20, 60);
        g.States[E] = VillagerState.Roam;  // the game's GoTo walks in Roam
        for (var i = 0; i < 10; i++)
        {
            g.Now += VillagerHolds.PumpMs;
            h.Pump();
        }
        Assert.Empty(g.GoTos);
        g.States[E] = VillagerState.Idle;  // the walk ended short of the spot
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal([(Npc, Spot)], g.GoTos);
    }

    [Fact]
    public void AnOlderWorldsHoldsAreForgottenUnreleasedAndTheirLayersGoBeforeTheNextWorldHolds()
    {
        var g = new Game { Home = Home };
        var h = g.Holds();
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        Assert.NotNull(h.Widened(E));
        // a hosted world loaded again: the same entity id names the same villager, kiln.routines forgot its holds
        g.Session++;
        Assert.False(h.IsHeld(E));
        h.Retain(E, Npc, VillagerHolds.ForFollow);   // a Follow in the next world, before Kiln's first pump there
        Assert.Equal([Npc, Npc], g.Held);            // held again in kiln.routines
        Assert.Empty(g.Released);                    // the older world's hold was not "released" in this one
        g.Now += VillagerHolds.PumpMs;
        h.Pump();
        Assert.Equal(1, g.NarrowAlls);               // the older world's layer went
        Assert.True(h.NativeOn(E));
        // and an older world's entry alone goes at the next world's first pump
        var k = g.Holds();
        k.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        g.Session++;
        g.Now += VillagerHolds.PumpMs;
        k.Pump();
        Assert.Equal(0, k.Count);
        Assert.Equal(2, g.NarrowAlls);
        Assert.Empty(g.Released);
    }

    [Fact]
    public void AWorldStopTakesHoldAtsLayersWithTheHolds()
    {
        var g = new Game { Home = Home };
        var h = g.Holds();
        h.Start(V(), Spot, Timeout.InfiniteTimeSpan);
        h.Clear();
        Assert.Equal(1, g.NarrowAlls);
        Assert.Empty(g.Released);
    }
}
