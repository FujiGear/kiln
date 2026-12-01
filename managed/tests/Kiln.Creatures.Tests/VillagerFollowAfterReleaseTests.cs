// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32.3 (Living Legends, Marshall: #49 step 11 and B4 of #51): "Come with me" from a Wait far from home. The
// mod calls Release() (HoldAt's leash layer comes off at once) and then Follow(); the Follow widened the leash only at its
// first pump, so a game step in between saw the game's 51 m leash and took the villager home, and that first pump then
// found him far away and caught up at once (landing 1.5 m beside the player) instead of letting him walk. The Follow (and a
// Stay) now widens the leash for where he stands when it starts.
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerFollowAfterReleaseTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000);
    private static readonly EntityId Player = new(7);

    private static (FakeVillagerWorld W, VillagerFollows F, Villager V) WaitingFarFromHome()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home);
        var n = w.Of(v);
        n.Position = Home with { X = Home.X + 300 };  // a Wait 300 m from home
        n.CopyBedRadius = 512;                        // the hold's widened leash
        w.Others[Player] = n.Position with { X = n.Position.X + 30 };
        return (w, new VillagerFollows(w), v);
    }

    [Fact]
    public void A_follow_started_right_after_a_release_walks_and_no_step_takes_him_home()
    {
        var (w, f, v) = WaitingFarFromHome();
        var n = w.Of(v);
        var waitedAt = n.Position;
        n.CopyBedRadius = null;  // Release(): the hold's layer is gone at once
        f.Follow(v, Player, 4, 40, owner: null);
        w.Step();                // the game's step before the Follow's first pump
        Assert.Equal(waitedAt, n.Position);
        w.Run(f, 3);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("teleport"));
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 10, $"walked to the player: {n.Position}");
        Assert.Equal(Home, n.Home);
    }

    [Fact]
    public void A_stay_started_right_after_a_release_keeps_him_where_he_stands()
    {
        var (w, f, v) = WaitingFarFromHome();
        var n = w.Of(v);
        var waitedAt = n.Position;
        n.CopyBedRadius = null;
        Assert.True(f.Stay(v, owner: null));
        w.Step();
        Assert.Equal(waitedAt, n.Position);
        w.Run(f, 3);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("teleport"));
        Assert.True(n.Position.DistanceTo(waitedAt) < 5);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void An_older_worlds_leash_is_dropped_before_a_new_follow_or_stay_reads_it(bool stay)
    {
        var (w, f, v) = WaitingFarFromHome();
        // Kiln's native template copy can outlive a server world and be reused for the same entity/template.
        w.Of(v).CopyBedRadius = null;
        f.Follow(v, Player, 4, 40, owner: null);
        Assert.NotNull(w.Of(v).CopyBedRadius);
        w.Session++;
        var at = w.Of(v).Position;
        if (stay) Assert.True(f.Stay(v, owner: null));
        else f.Follow(v, Player, 4, 40, owner: null);
        f.Pump();  // dropping old layers here must not remove the new entry's only leash
        w.Step();
        Assert.True(w.Of(v).Position.DistanceTo(at) < 40, "the first step must not take him home");
        Assert.NotNull(w.Of(v).CopyBedRadius);
    }

    [Fact]
    public void A_refused_copy_at_the_start_is_asked_again_at_the_pump()
    {
        // the start's widening is a try: a refusal there (no copy now) leaves the pump's own (which warns once) to decide
        var (w, f, v) = WaitingFarFromHome();
        var n = w.Of(v);
        n.CopyBedRadius = null;
        w.CopiesWork = false;
        f.Follow(v, Player, 4, 40, owner: null);
        Assert.Empty(w.Warnings);
        w.CopiesWork = true;
        w.Run(f, 1);
        Assert.NotNull(n.CopyBedRadius);
        Assert.Empty(w.Warnings);
    }
}
