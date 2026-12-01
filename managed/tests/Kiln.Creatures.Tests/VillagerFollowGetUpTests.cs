// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32.3 (Living Legends #48): Follow on a villager asleep in his bed. Kiln's GoTo took him out of Sleep where
// he lay (the bed's sleep slot) and skipped the game's FinishTask, whose teleport puts him beside the bed: he stood on the bed
// and never followed. His Follow's hold now has kiln.routines finish his Sleep the game's way (KILN_ROUTINES_HOLD_GET_UP),
// and the Follow sends him nothing while he gets up (VillagerFollows.GettingUp), at most VillagerFollows.GetUpMs.
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerFollowGetUpTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000);
    private static readonly EntityId Player = new(7);

    [Fact]
    public void A_follower_getting_up_gets_no_goto_and_no_catch_up_until_he_is_up()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        w.Others[Player] = Home with { X = Home.X + 60 };  // beyond the 40 m catch-up
        var gettingUp = true;
        var wakes = 0;
        var f = new VillagerFollows(w)
        {
            GettingUp = _ => gettingUp,
            Wake = (_, _, _) => { wakes++; return false; },
        };
        f.Follow(v, Player, 4, 40, owner: null);
        w.Commands.Clear();
        w.Run(f, 3);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("goto") || c.StartsWith("teleport"));
        Assert.Equal(0, wakes);
        Assert.Equal(Home, w.Of(v).Position);
        // up (FinishTask put him beside the bed, the hold stands him in Idle): the Follow goes on as ever
        gettingUp = false;
        w.Run(f, 2);
        Assert.Contains(w.Commands, c => c.StartsWith("teleport"));
        Assert.True(w.Of(v).Position.DistanceTo(w.Others[Player]) < 10, $"with the player: {w.Of(v).Position}");
        Assert.Equal(Home, w.Of(v).Home);
    }

    [Fact]
    public void A_follower_who_never_gets_up_is_woken_with_the_goto_after_the_wait()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        w.Others[Player] = Home with { X = Home.X + 20 };
        var woken = new List<bool>();
        var f = new VillagerFollows(w)
        {
            GettingUp = _ => true,  // a kiln.routines that did not get him up
            Wake = (vv, to, first) =>
            {
                woken.Add(first);
                w.GoTo(vv, to);
                return true;
            },
        };
        f.Follow(v, Player, 4, 40, owner: null);
        w.Commands.Clear();
        var seconds = (int)(VillagerFollows.GetUpMs / 1000);
        w.Run(f, seconds - 1);
        Assert.Empty(woken);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("goto"));
        w.Run(f, 2);
        Assert.NotEmpty(woken);  // the old wake: a GoTo toward the target
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));
    }

    [Fact]
    public void A_stay_and_a_follower_who_is_not_getting_up_are_not_held_back()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        w.Others[Player] = Home with { X = Home.X + 20 };
        var asked = 0;
        var f = new VillagerFollows(w) { GettingUp = _ => { asked++; return false; } };
        f.Follow(v, Player, 4, 40, owner: null);
        w.Commands.Clear();
        w.Run(f, 1);
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));
        Assert.True(asked > 0);
        // a Stay is no Follow: it is never asked
        asked = 0;
        Assert.True(f.Stay(v, owner: null));
        w.Run(f, 2);
        Assert.Equal(0, asked);
    }

    [Fact]
    public void A_follows_hold_asks_kiln_routines_to_get_him_up_when_it_takes_the_flag()
    {
        var held = new List<(uint Npc, uint Flags)>();
        var e = new EntityId(42);
        const uint npc = 0x672da6c9;
        VillagerHolds Holds(uint takes) => new()
        {
            NativeHold = n => { held.Add((n, 0)); return true; },
            NativeHoldWith = (n, flags) => { held.Add((n, flags)); return (flags & ~takes) == 0; },
            NativeRelease = _ => { },
            NativeFlags = () => takes,
            Available = () => true,
            CurrentMod = () => null,
            Session = () => 1,
        };
        var h = Holds(VillagerHolds.SkipWorker | VillagerHolds.GetUp);
        h.Retain(e, npc, VillagerHolds.ForFollow);
        Assert.Equal((npc, VillagerHolds.GetUp), held[^1]);
        Assert.True(h.GetsUp(e));
        // a fight under the Follow: both flags; the fight ends, the Follow's hold keeps getting him up
        h.Retain(e, npc, VillagerHolds.ForFight);
        Assert.Equal((npc, VillagerHolds.SkipWorker | VillagerHolds.GetUp), held[^1]);
        h.Drop(e, VillagerHolds.ForFight);
        Assert.Equal((npc, VillagerHolds.GetUp), held[^1]);
        Assert.True(h.GetsUp(e));
        // a HoldAt's spot alone: no flag (its GoTo is sent at once; unchanged)
        var spot = Holds(VillagerHolds.SkipWorker | VillagerHolds.GetUp);
        spot.Retain(e, npc, VillagerHolds.ForSpot);
        Assert.Equal((npc, 0u), held[^1]);
        Assert.False(spot.GetsUp(e));
        // an older kiln.routines that takes no GET_UP: the Follow's hold as before, and the Follow wakes him with its GoTo
        var old = Holds(VillagerHolds.SkipWorker);
        old.Retain(e, npc, VillagerHolds.ForFollow);
        Assert.Equal((npc, 0u), held[^1]);
        Assert.False(old.GetsUp(e));
    }
}
