// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32.3 (Living Legends #51): the game's base adoption (a villager more than 150 m from home inside a player
// base takes his position as home, at every update) only meets villagers Kiln took that far. Follow, HoldAt (a Wait) and
// Stay ask kiln.routines to keep the home (KILN_ROUTINES_HOLD_KEEP_HOME; a Stay's hold is PASSIVE: it decides nothing), a
// mod can let the game re-home him (VillagerFollowOptions.KeepHome, VillagerHoldOptions.KeepHome), and a mod's own SetHome
// is the home kept from then on (the native side keeps the home each update starts with).
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerKeepHomeTests
{
    private const uint All = VillagerHolds.SkipWorker | VillagerHolds.GetUp | VillagerHolds.NoRoam | VillagerHolds.KeepHome |
                             VillagerHolds.Passive;
    private static readonly EntityId E = new(42);
    private const uint Npc = 0x672da6c9;

    private static (VillagerHolds H, List<uint> Held, List<uint> Released) Holds(uint takes)
    {
        var held = new List<uint>();
        var released = new List<uint>();
        var h = new VillagerHolds
        {
            NativeHold = _ => { held.Add(0); return true; },
            NativeHoldWith = (_, flags) => { held.Add(flags); return (flags & ~takes) == 0; },
            NativeRelease = n => released.Add(n),
            NativeFlags = () => takes,
            Available = () => true,
            CurrentMod = () => null,
            Session = () => 1,
        };
        return (h, held, released);
    }

    [Fact]
    public void Follow_HoldAt_and_Stay_keep_the_home_by_default_and_a_mod_can_say_no()
    {
        var (h, held, released) = Holds(All);
        h.Retain(E, Npc, VillagerHolds.ForFollow);
        Assert.Equal(VillagerHolds.GetUp | VillagerHolds.NoRoam | VillagerHolds.KeepHome, held[^1]);
        Assert.True(h.KeepsHome(E));
        h.Drop(E, VillagerHolds.ForFollow);
        h.Retain(E, Npc, VillagerHolds.ForFollow, keepHome: false);  // FollowWith(.. KeepHome = false)
        Assert.Equal(VillagerHolds.GetUp | VillagerHolds.NoRoam, held[^1]);
        Assert.False(h.KeepsHome(E));
        h.Drop(E, VillagerHolds.ForFollow);

        h.Retain(E, Npc, VillagerHolds.ForSpot);  // HoldAt: a Wait
        Assert.Equal(VillagerHolds.KeepHome, held[^1]);
        h.Drop(E, VillagerHolds.ForSpot);
        h.Retain(E, Npc, VillagerHolds.ForSpot, keepHome: false);  // HoldAtWith(.. KeepHome = false): a plain hold
        Assert.Equal(0u, held[^1]);
        h.Drop(E, VillagerHolds.ForSpot);

        h.Retain(E, Npc, VillagerHolds.ForStay);  // Stay: a passive hold that only keeps the home
        Assert.Equal(VillagerHolds.KeepHome | VillagerHolds.Passive, held[^1]);
        Assert.True(h.KeepsHome(E));
        var count = held.Count;
        h.Drop(E, VillagerHolds.ForStay);
        Assert.Equal([Npc, Npc, Npc, Npc, Npc], released);
        // a Stay that lets the game re-home him holds nothing at all (his routine and the game decide, as before)
        h.Retain(E, Npc, VillagerHolds.ForStay, keepHome: false);
        Assert.Equal(count, held.Count);
        Assert.False(h.KeepsHome(E));
        h.Drop(E, VillagerHolds.ForStay);
        Assert.Equal(5, released.Count);
    }

    [Theory]
    [InlineData(VillagerHolds.ForFollow, true)]
    [InlineData(VillagerHolds.ForSpot, true)]
    [InlineData(VillagerHolds.ForStay, false)]
    public void Losing_the_optional_home_hook_during_the_first_hold_preserves_other_hold_behaviour(int reason, bool active)
    {
        var takes = All;
        var (h, held, _) = Holds(All);
        h.NativeFlags = () => takes;
        h.NativeHoldWith = (_, flags) =>
        {
            held.Add(flags);
            // ready() installs hooks on the first hold. A failed adoption link lowers only the home flags before
            // validating this call's flags, which the managed caller read just before ready().
            takes &= ~(VillagerHolds.KeepHome | VillagerHolds.Passive);
            return (flags & ~takes) == 0;
        };
        h.Retain(E, Npc, reason);
        Assert.Equal(active, h.NativeOn(E));
        Assert.False(h.KeepsHome(E));
        if (active) Assert.Equal(reason == VillagerHolds.ForFollow ? VillagerHolds.GetUp | VillagerHolds.NoRoam : 0u, held[^1]);
        else Assert.Single(held);  // a failed PASSIVE hold must not turn into an active Idle hold
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void A_stay_does_not_make_a_fights_worker_hold_passive(bool stayFirst)
    {
        var (h, held, _) = Holds(All);
        // Match kiln.routines: PASSIVE is legal only with KEEP_HOME and no other flag.
        h.NativeHoldWith = (_, flags) =>
        {
            held.Add(flags);
            return (flags & VillagerHolds.Passive) == 0 || flags == (VillagerHolds.Passive | VillagerHolds.KeepHome);
        };
        h.Retain(E, Npc, stayFirst ? VillagerHolds.ForStay : VillagerHolds.ForFight);
        h.Retain(E, Npc, stayFirst ? VillagerHolds.ForFight : VillagerHolds.ForStay);
        Assert.True(h.SkipsWorker(E));
        Assert.True(h.KeepsHome(E));
        Assert.Equal(VillagerHolds.SkipWorker | VillagerHolds.KeepHome, held[^1]);
        h.Drop(E, VillagerHolds.ForFight);
        Assert.False(h.SkipsWorker(E));
        Assert.Equal(VillagerHolds.Passive | VillagerHolds.KeepHome, held[^1]);
    }

    [Fact]
    public void A_build_without_routines_keep_home_holds_as_before()
    {
        var (h, held, _) = Holds(VillagerHolds.SkipWorker | VillagerHolds.GetUp | VillagerHolds.NoRoam);
        h.Retain(E, Npc, VillagerHolds.ForFollow);
        Assert.Equal(VillagerHolds.GetUp | VillagerHolds.NoRoam, held[^1]);
        h.Drop(E, VillagerHolds.ForFollow);
        h.Retain(E, Npc, VillagerHolds.ForSpot);
        Assert.Equal(0u, held[^1]);
        h.Drop(E, VillagerHolds.ForSpot);
        var count = held.Count;
        h.Retain(E, Npc, VillagerHolds.ForStay);  // no passive hold here: a Stay holds nothing natively
        Assert.Equal(count, held.Count);
        Assert.False(h.KeepsHome(E));
    }

    [Fact]
    public void The_end_of_a_stay_is_told_once_and_a_follow_is_no_stay()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, new WorldPosition(1000, 50, 1000));
        var player = new EntityId(7);
        w.Others[player] = new WorldPosition(1003, 50, 1000);
        var ended = new List<EntityId>();
        var f = new VillagerFollows(w) { StayEnded = ended.Add };
        Assert.True(f.Stay(v, owner: null));
        Assert.True(f.IsStaying(v.Entity));
        f.Stop(v.Entity);
        Assert.Equal([v.Entity], ended);
        Assert.True(f.Stay(v, owner: null));
        f.Follow(v, player, 4, 40, owner: null);  // a Follow in the Stay's place
        Assert.Equal(2, ended.Count);
        Assert.False(f.IsStaying(v.Entity));
        f.Stop(v.Entity);
        Assert.Equal(2, ended.Count);
    }

    [Fact]
    public void A_mods_SetHome_during_a_follow_is_the_home_from_then_on()
    {
        // Kiln writes no home of its own: the Follow measures his leash from the mod's new home and sends no Reset, and
        // kiln.routines keeps the home each update starts with (the mod's, from the update after its write)
        var w = new FakeVillagerWorld();
        var home = new WorldPosition(1000, 50, 1000);
        var v = w.Add(2001, home);
        var player = new EntityId(7);
        w.Others[player] = home with { X = home.X + 3 };
        var f = new VillagerFollows(w);
        f.Follow(v, player, 4, 40, owner: null);
        for (var i = 0; i < 30; i++)
        {
            w.Others[player] = w.Others[player] with { X = w.Others[player].X + 6 };
            w.Run(f, 1);
        }
        var moved = w.Others[player] with { Z = w.Others[player].Z + 2 };
        w.Of(v).Home = moved;  // Villager.SetHome, landed
        w.Run(f, 3);
        Assert.Equal(moved, w.Of(v).Home);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
        Assert.True(w.Of(v).Position.DistanceTo(w.Others[player]) < 10);
    }

    [Fact]
    public void The_options_keep_the_home_by_default()
    {
        Assert.True(VillagerFollowOptions.Default.KeepHome);
        Assert.True(new VillagerFollowOptions().KeepHome);
        Assert.True(VillagerHoldOptions.Default.KeepHome);
        Assert.False(new VillagerHoldOptions { KeepHome = false }.KeepHome);
    }
}
