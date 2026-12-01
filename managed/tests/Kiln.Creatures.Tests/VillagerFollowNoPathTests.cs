// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32.3 (Living Legends #50): Follow when the target is out of reach (a bridge, a ladder, a platform the
// player jumped to). The game's walk to a point it has no path to ends where he stands, and its roam then took him toward
// home (kiln.routines' KILN_ROUTINES_HOLD_NO_ROAM stops that: he stands); the gap never reached the 40 m catch-up. Now a
// follower who makes no headway while the target is farther than his start distance is caught up after
// VillagerFollowOptions.NoPathCatchUp (6 s), whatever the distance; mods keep their CatchUp.
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerFollowNoPathTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000);
    private static readonly EntityId Player = new(7);

    private static (FakeVillagerWorld W, VillagerFollows F, Villager V) Setup(double playerAt = 20)
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        w.Others[Player] = Home with { X = Home.X + playerAt };
        return (w, new VillagerFollows(w), v);
    }

    private static int Teleports(FakeVillagerWorld w) => w.Commands.Count(c => c.StartsWith("teleport"));

    [Fact]
    public void A_follower_with_no_path_to_the_target_is_caught_up_after_the_no_path_time()
    {
        var (w, f, v) = Setup();
        w.Of(v).NoPath = true;  // the player stands on a bridge 20 m off: every walk ends where he is
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 5);
        Assert.Equal(0, Teleports(w));
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));  // he was sent, and stood
        w.Run(f, 3);
        Assert.Equal(1, Teleports(w));
        Assert.True(w.Of(v).Position.DistanceTo(w.Others[Player]) < 3, $"beside the player: {w.Of(v).Position}");
        Assert.Equal(Home, w.Of(v).Home);
        // beside the player now (within his distance): nothing more
        w.Run(f, 10);
        Assert.Equal(1, Teleports(w));
    }

    [Theory]
    [InlineData(1.0, 0)]
    [InlineData(0.999, 1)]
    public void One_metre_is_headway_and_only_less_than_one_metre_is_a_stall(double progress, int catches)
    {
        var (w, f, v) = Setup();
        w.Of(v).NoPath = true;
        f.Follow(v, Player, 4, 40, owner: null);
        f.Pump();
        w.Of(v).Position = Home with { X = Home.X + progress };
        w.NowMs = VillagerFollows.NoPathCatchUpMs;
        f.Pump();
        Assert.Equal(catches, Teleports(w));
    }

    [Fact]
    public void A_follower_who_walks_is_never_caught_up_before_his_catch_up_distance()
    {
        var (w, f, v) = Setup(10);
        f.Follow(v, Player, 4, 40, owner: null);
        for (var i = 0; i < 20; i++)
        {
            w.Others[Player] = w.Others[Player] with { X = w.Others[Player].X + 3 };  // walks off, he walks after
            w.Run(f, 1);
        }
        Assert.Equal(0, Teleports(w));
        Assert.True(w.Of(v).Position.DistanceTo(w.Others[Player]) < 10, $"with the player: {w.Of(v).Position}");
    }

    [Fact]
    public void Standing_near_the_target_or_waiting_for_a_talk_or_a_landing_is_no_missing_path()
    {
        // within the start distance: he stands by, never caught up
        var (w, f, v) = Setup(5);
        w.Of(v).NoPath = true;
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 12);
        Assert.Equal(0, Teleports(w));

        // a player talking to him (WaitingCloseToPlayer): the game holds him there; the time starts once that ends
        (w, f, v) = Setup();
        w.Of(v).NoPath = true;
        w.Of(v).State = VillagerState.WaitingCloseToPlayer;
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 10);
        Assert.Equal(0, Teleports(w));
        w.Of(v).State = VillagerState.Idle;
        w.Run(f, 5);
        Assert.Equal(0, Teleports(w));
        w.Run(f, 3);
        Assert.Equal(1, Teleports(w));

        // the target in the air: as for the catch-up, after it lands
        (w, f, v) = Setup();
        w.Of(v).NoPath = true;
        w.Airborne.Add(Player);
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 10);
        Assert.Equal(0, Teleports(w));
        w.Airborne.Clear();
        w.Run(f, 8);
        Assert.Equal(1, Teleports(w));
    }

    [Fact]
    public void A_no_path_time_of_zero_never_catches_up_and_the_default_is_six_seconds()
    {
        var (w, f, v) = Setup();
        w.Of(v).NoPath = true;
        f.Follow(v, Player, 4, 40, owner: null, noPathMs: 0);
        w.Run(f, 20);
        Assert.Equal(0, Teleports(w));
        Assert.Equal(VillagerFollows.NoPathCatchUpMs, (long)VillagerFollowOptions.Default.NoPathCatchUp.TotalMilliseconds);
        Assert.Equal(TimeSpan.FromSeconds(6), new VillagerFollowOptions().NoPathCatchUp);
    }

    [Fact]
    public void A_follows_hold_asks_kiln_routines_for_no_roam_when_it_takes_it()
    {
        var held = new List<uint>();
        var e = new EntityId(42);
        VillagerHolds Holds(uint takes) => new()
        {
            NativeHold = _ => { held.Add(0); return true; },
            NativeHoldWith = (_, flags) => { held.Add(flags); return (flags & ~takes) == 0; },
            NativeRelease = _ => { },
            NativeFlags = () => takes,
            Available = () => true,
            CurrentMod = () => null,
            Session = () => 1,
        };
        Holds(VillagerHolds.SkipWorker | VillagerHolds.GetUp | VillagerHolds.NoRoam).Retain(e, 1, VillagerHolds.ForFollow);
        Assert.Equal(VillagerHolds.GetUp | VillagerHolds.NoRoam, held[^1]);
        Holds(VillagerHolds.SkipWorker | VillagerHolds.GetUp | VillagerHolds.NoRoam).Retain(e, 1, VillagerHolds.ForSpot);
        Assert.Equal(0u, held[^1]);  // a HoldAt is unchanged
    }
}
