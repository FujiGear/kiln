// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.31.33 (lane ll-api): the two hooks VillagerFollows gives Kiln's holds (VillagerHolds.cs): FollowEnded
// whenever a Follow ends, and Wake at each look before the walk (true: it sent a GoTo of its own, so no other this look).
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerFollowHoldTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000);
    private static readonly EntityId Player = new(7);

    private static (FakeVillagerWorld W, VillagerFollows F, Villager V, List<EntityId> Ended, List<bool> Looks) Setup(bool wakes = false)
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        w.Others[Player] = Home with { X = Home.X + 3 };
        var ended = new List<EntityId>();
        var looks = new List<bool>();
        var f = new VillagerFollows(w) { FollowEnded = ended.Add, Wake = (_, _, first) => { looks.Add(first); return wakes && first; } };
        return (w, f, v, ended, looks);
    }

    [Fact]
    public void Each_end_of_a_follow_is_told_once_and_a_stay_is_no_follow()
    {
        var (w, f, v, ended, _) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        f.Stop(v.Entity);
        Assert.Equal([v.Entity], ended);
        f.Stop(v.Entity);  // nothing left
        Assert.Single(ended);
        // a Stay in a Follow's place ends the Follow; the Stay's own end is not a Follow's
        f.Follow(v, Player, 4, 40, owner: null);
        Assert.True(f.Stay(v, owner: null));
        Assert.Equal(2, ended.Count);
        f.Stop(v.Entity);
        Assert.Equal(2, ended.Count);
        // the target gone
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others.Remove(Player);
        w.Run(f, 2);
        Assert.Equal(3, ended.Count);
        // another server world
        w.Others[Player] = Home;
        f.Follow(v, Player, 4, 40, owner: null);
        w.Session++;
        w.Run(f, 2);
        Assert.Equal(4, ended.Count);
    }

    [Fact]
    public void The_first_look_is_marked_and_a_wake_takes_the_place_of_the_walk()
    {
        var (w, f, v, _, looks) = Setup(wakes: true);
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 20 };  // far enough for a GoTo
        w.Commands.Clear();
        w.Run(f, 1);
        Assert.Equal([true], looks);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("goto"));  // the wake sent its own
        w.Run(f, 1);
        Assert.Equal([true, false], looks);
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));
        // a new Follow looks for the first time again
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 1);
        Assert.True(looks[^1]);
    }

    // Since 0.2.0-dev.31.33 (review): Villager.SetRanges / ResetRanges during a Follow. The layer written last is the one
    // the game reads, so a mod's smaller bed radius written over Kiln's widened leash would bring a far follower home.
    [Fact]
    public void A_mods_smaller_range_written_during_a_long_follow_does_not_bring_him_home()
    {
        var (w, f, v, _, _) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        for (var i = 0; i < 60; i++)
        {
            w.Others[Player] = w.Others[Player] with { X = w.Others[Player].X + 6 };
            w.Run(f, 1);
        }
        var n = w.Of(v);
        var widened = n.CopyBedRadius;
        Assert.NotNull(widened);
        // a mod's SetRanges(bed: 120) goes on top of Kiln's layer
        n.CopyBedRadius = 120;
        f.RangesChanged(v.Entity);
        Assert.Equal(widened, n.CopyBedRadius);  // Kiln's back on top
        w.Run(f, 3);
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 10, $"still with the player: {n.Position}");
        Assert.Equal(Home, n.Home);
    }

    [Fact]
    public void A_ResetRanges_during_a_follow_is_read_again_and_the_leash_widened_when_he_needs_it()
    {
        var (w, f, v, _, _) = Setup();
        var n = w.Of(v);
        n.BedRadius = 120;  // the mod's SetRanges(bed: 120) before the Follow
        f.Follow(v, Player, 4, 40, owner: null);
        for (var i = 0; i < 15; i++)
        {
            w.Others[Player] = w.Others[Player] with { X = w.Others[Player].X + 6 };
            w.Run(f, 1);
        }
        Assert.Null(n.CopyBedRadius);  // within the mod's 121 m: nothing widened
        n.BedRadius = 50;  // ResetRanges: the template's 50 m again
        f.RangesChanged(v.Entity);
        w.Run(f, 3);
        Assert.NotNull(n.CopyBedRadius);
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 10, $"still with the player: {n.Position}");
    }
}
