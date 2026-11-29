// SPDX-License-Identifier: MIT
// Villager.Follow and Stay never move the villager's home (Living Legends, Marshall: a follower lost his bed). Over
// FakeVillagerWorld, which plays the game's Reset, leash and bed upkeep.
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerFollowTests
{
    private static readonly WorldPosition Home = new(1000, 50, 1000), Bed = new(1004, 50, 1003);
    private static readonly EntityId Player = new(7);

    private static (FakeVillagerWorld W, VillagerFollows F, Villager V) Setup()
    {
        var w = new FakeVillagerWorld();
        var v = w.Add(2001, Home, Bed);
        w.Others[Player] = Home with { X = Home.X + 3 };
        return (w, new VillagerFollows(w), v);
    }

    private static void Walk(FakeVillagerWorld w, VillagerFollows f, WorldPosition to, double metresPerSecond = 6)
    {
        while (true)
        {
            var at = w.Others[Player];
            var d = at.DistanceTo(to);
            if (d < 1) return;
            var k = Math.Min(1, metresPerSecond / d);
            w.Others[Player] = new WorldPosition(at.X + (to.X - at.X) * k, at.Y + (to.Y - at.Y) * k, at.Z + (to.Z - at.Z) * k);
            w.Run(f, 1);
        }
    }

    [Fact]
    public void A_catch_up_moves_the_villager_and_never_his_home()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 300 };  // fast travel
        w.Run(f, 2);
        var n = w.Of(v);
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 3, $"caught up: {n.Position}");
        Assert.Equal(Home, n.Home);
        Assert.Equal(Bed, n.Bed);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
    }

    [Fact]
    public void A_long_follow_keeps_the_bed_and_the_leash_does_not_pull_him_home()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 1200, Z = Home.Z + 400 });
        var n = w.Of(v);
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 10, $"still with the player: {n.Position}, player {w.Others[Player]}");
        Assert.Equal(Home, n.Home);
        Assert.Equal(Bed, n.Bed);
        Assert.NotNull(n.CopyBedRadius);
        Assert.True(n.Copies == 1, $"one private copy, widened in place: {n.Copies}");
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
    }

    // Villager.SetHome (since 0.2.0-dev.31.33, Living Legends #26): a home set while he follows is the one his leash is
    // measured from; Kiln widens it from there, and the game does not pull him off to the new home.
    [Fact]
    public void A_home_set_while_following_is_the_one_the_leash_is_measured_from()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 3);
        var n = w.Of(v);
        Assert.Null(n.CopyBedRadius);  // at home: nothing to widen
        var newHome = Home with { X = Home.X + 300 };
        n.Home = newHome;  // SetHome's tracked write landed
        n.Bed = null;      // and a bed far from it is the game's to drop; not what this test is about
        w.Run(f, 5);
        Assert.True(n.Position.DistanceTo(w.Others[Player]) < 10, $"still with the player: {n.Position}");
        Assert.Equal(newHome, n.Home);
        Assert.True(n.CopyBedRadius >= 300, $"the leash reaches from the new home: {n.CopyBedRadius}");
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
    }

    [Fact]
    public void Within_the_base_no_copy_is_made()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 20 });
        Walk(w, f, Home with { Z = Home.Z - 15 });
        Assert.Null(w.Of(v).CopyBedRadius);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("widen"));
    }

    [Fact]
    public void StopFollowing_drops_the_copy_and_the_game_takes_him_home_with_his_bed()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 500 });
        f.Stop(v.Entity);
        w.Run(f, 2);
        var n = w.Of(v);
        Assert.Null(n.CopyBedRadius);
        Assert.Equal(Home, n.Home);
        Assert.Equal(Home, n.Position);  // the game's leash
        Assert.Equal(Bed, n.Bed);
        Assert.False(f.IsFollowing(v.Entity));
    }

    [Fact]
    public void Stay_holds_him_where_he_stands_without_moving_home()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 30 });
        var spot = w.Of(v).Position;
        Assert.True(f.Stay(v, owner: null));
        Assert.False(f.IsFollowing(v.Entity));
        // his routine walks him off: Kiln walks him back
        w.Of(v).Position = spot with { X = spot.X + 9 };
        w.Run(f, 2);
        var n = w.Of(v);
        Assert.True(n.Position.DistanceTo(spot) <= 4, $"back at the spot: {n.Position}, spot {spot}");
        Assert.Equal(Home, n.Home);
        Assert.Equal(Bed, n.Bed);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
    }

    [Fact]
    public void Stay_far_from_home_keeps_him_there_and_keeps_the_bed_until_it_ends()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 400 });
        f.Stay(v, owner: null);
        var spot = w.Of(v).Position;
        w.Others[Player] = Home;  // the player goes home; he waits
        w.Run(f, 30);
        var n = w.Of(v);
        Assert.True(n.Position.DistanceTo(spot) <= 4, $"waits at {spot}: {n.Position}");
        Assert.Equal(Home, n.Home);
        Assert.Equal(Bed, n.Bed);
        f.Stop(v.Entity);
        w.Run(f, 1);
        Assert.Null(n.CopyBedRadius);
        Assert.Equal(Home, n.Position);
    }

    [Fact]
    public void Stay_again_at_the_same_spot_sends_nothing_new()
    {
        var (w, f, v) = Setup();
        Assert.True(f.Stay(v, owner: null));
        var sent = w.Commands.Count;
        w.Run(f, 2);
        // Living Legends' job loop calls Stay every 2 s while he stands within 3 m of the station
        w.Of(v).Position = Home with { X = Home.X + 1.5 };
        Assert.False(f.Stay(v, owner: null));
        w.Run(f, 2);
        Assert.Equal(sent, w.Commands.Count);
    }

    [Fact]
    public void Stay_then_StopFollowing_never_changes_home()
    {
        var (w, f, v) = Setup();
        w.Of(v).Position = Home with { X = Home.X + 12 };
        f.Stay(v, owner: null);
        w.Run(f, 3);
        f.Stop(v.Entity);
        w.Run(f, 3);
        Assert.Equal(Home, w.Of(v).Home);
        Assert.Equal(Bed, w.Of(v).Bed);
        Assert.Equal(0, f.Count);
    }

    [Fact]
    public void A_save_and_reload_while_following_keep_the_home_and_the_old_follow_ends()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 600 });
        // the save: what the game writes
        var saved = (w.Of(v).Home, w.Of(v).Bed);
        Assert.Equal((Home, (WorldPosition?)Bed), saved);
        // the reload: a new server world; entity ids are new, and 2001 is now someone else (no copy, no follow)
        w.Session++;
        var other = w.Add(2001, new WorldPosition(3000, 60, 3000));
        w.Others[Player] = new WorldPosition(3100, 60, 3000);
        var sent = w.Commands.Count;
        w.Run(f, 3);
        // nothing for the new 2001; Kiln's layers of the old world go (kiln.creatures' copies outlive a world)
        Assert.Equal(["narrow-all"], w.Commands.Skip(sent));
        Assert.Equal(0, f.Count);
        Assert.Equal(new WorldPosition(3000, 60, 3000), w.Of(other).Home);
    }

    [Fact]
    public void A_despawned_villager_ends_his_follow_and_his_copy()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 300 });
        Assert.NotNull(w.Of(v).CopyBedRadius);
        w.Npcs.Remove(v.Entity);
        w.Run(f, 1);
        Assert.Equal(0, f.Count);
        Assert.Contains($"narrow {v.Entity.Value}", w.Commands);
    }

    [Fact]
    public void A_despawned_target_ends_the_follow_and_the_copy()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 300 });
        w.Others.Remove(Player);
        w.Run(f, 1);
        Assert.Equal(0, f.Count);
        Assert.Null(w.Of(v).CopyBedRadius);
    }

    [Fact]
    public void The_mod_unloading_ends_its_follows_and_stays_only()
    {
        var (w, f, v) = Setup();
        var u = w.Add(2002, Home with { Z = Home.Z + 5 });
        object modA = new(), modB = new();
        f.Follow(v, Player, 4, 40, modA);
        f.Stay(u, modB);
        Walk(w, f, Home with { X = Home.X + 300 });
        f.Retire(modA);
        Assert.False(f.IsFollowing(v.Entity));
        Assert.Null(w.Of(v).CopyBedRadius);
        Assert.Equal(1, f.Count);
    }

    [Fact]
    public void A_stay_alone_ends_when_its_mod_unloads()
    {
        // Living Legends' job loop: Stay at a station, no Follow before it
        var (w, f, v) = Setup();
        object mod = new();
        w.Of(v).Position = Home with { X = Home.X + 40 };  // a station 40 m out: his leash is widened while he works
        Assert.True(f.Stay(v, mod));
        w.Run(f, 2);
        Assert.NotNull(w.Of(v).CopyBedRadius);
        w.Unload(mod);
        Assert.Equal(0, f.Count);
        Assert.Null(w.Of(v).CopyBedRadius);
        // nobody holds him any more: his routine walks him off and Kiln sends nothing
        var sent = w.Commands.Count;
        w.Of(v).Position = Home with { X = Home.X + 31 };
        w.Run(f, 3);
        Assert.Equal(sent, w.Commands.Count);
    }

    [Fact]
    public void A_follow_ends_when_its_mod_unloads()
    {
        var (w, f, v) = Setup();
        object mod = new();
        f.Follow(v, Player, 4, 40, mod);
        Walk(w, f, Home with { X = Home.X + 300 });
        w.Unload(mod);
        Assert.False(f.IsFollowing(v.Entity));
        Assert.Null(w.Of(v).CopyBedRadius);
    }

    [Fact]
    public void A_hosted_world_closing_off_the_tick_leaves_no_layer_for_the_next_world()
    {
        var (w, f, v) = Setup();
        object mod = new();
        f.Follow(v, Player, 4, 40, mod);
        Walk(w, f, Home with { X = Home.X + 300 });
        Assert.NotNull(w.Of(v).CopyBedRadius);
        // the hosted world closes: the mod unloads on the destroying thread, where kiln.creatures refuses the narrow
        w.NarrowWorks = false;
        w.Unload(mod);
        Assert.Equal(0, f.Count);
        // the same world is loaded again: the same villager gets the same entity id, and reads the layer left behind
        w.NextWorld();
        w.NarrowWorks = true;
        var again = w.AddInNextWorld(2001, Home, Bed);
        Assert.NotNull(w.Of(again).CopyBedRadius);
        w.Run(f, 1);
        Assert.Contains("narrow-all", w.Commands);
        Assert.Null(w.Of(again).CopyBedRadius);
    }

    [Fact]
    public void A_follow_still_running_when_the_world_closes_leaves_no_layer_for_the_next_world()
    {
        // a mod that stays loaded across hosted worlds (side "both"), or a follow without a mod: nothing ends it
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 300 });
        w.NextWorld();
        var again = w.AddInNextWorld(2001, Home, Bed);
        Assert.NotNull(w.Of(again).CopyBedRadius);
        w.Run(f, 1);
        Assert.Equal(0, f.Count);
        Assert.Null(w.Of(again).CopyBedRadius);
    }

    [Fact]
    public void A_refused_narrow_in_a_running_world_is_done_on_the_tick_and_spares_the_other_followers()
    {
        var (w, f, v) = Setup();
        var u = w.Add(2002, Home with { Z = Home.Z + 5 });
        f.Follow(v, Player, 4, 40, owner: null);
        f.Follow(u, Player, 4, 40, owner: null);
        Walk(w, f, Home with { X = Home.X + 300 });
        Assert.NotNull(w.Of(u).CopyBedRadius);
        w.NarrowWorks = false;
        f.Stop(v.Entity);
        Assert.NotNull(w.Of(v).CopyBedRadius);
        w.NarrowWorks = true;
        w.Run(f, 1);
        Assert.Null(w.Of(v).CopyBedRadius);
        Assert.NotNull(w.Of(u).CopyBedRadius);
        Assert.DoesNotContain("narrow-all", w.Commands);
        Assert.True(f.IsFollowing(u.Entity));
    }

    [Fact]
    public void One_teleport_at_a_time()
    {
        var (w, f, v) = Setup();
        w.TeleportSteps = 4;  // FindGround waits for the destination
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 300 };
        w.Run(f, 1);
        w.Run(f, 1);
        Assert.Single(w.Commands, c => c.StartsWith("teleport"));
    }

    [Fact]
    public void Without_a_copy_he_follows_within_his_leash_and_is_never_teleported_out_of_it()
    {
        var (w, f, v) = Setup();
        w.CopiesWork = false;
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 300 };
        w.Run(f, 5);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("teleport") || c.StartsWith("reset"));
        Assert.Equal(Home, w.Of(v).Home);
        Assert.Equal(Bed, w.Of(v).Bed);
        Assert.Single(w.Warnings);
    }

    [Fact]
    public void Without_the_engine_teleport_he_walks()
    {
        var (w, f, v) = Setup();
        w.TeleportWorks = false;
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 45 };
        w.Run(f, 1);
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("reset"));
    }

    // Living Legends #34 (Marshall): on a long glide the follower fell more than 40 m behind, the catch-up put him beside
    // the player in mid-air (the engine's ground search finds nothing within its 10 m), he fell, fell behind and was
    // teleported again, over and over. The catch-up waits while the target is in the air and goes once it has landed.
    [Fact]
    public void The_catch_up_waits_while_the_target_is_in_the_air_and_goes_once_it_lands()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 1);
        w.Airborne.Add(Player);
        var air = Home with { X = Home.X + 120, Y = Home.Y + 90 };  // a glide far off and high up
        w.Others[Player] = air;
        w.Run(f, 5);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("teleport"));
        Assert.Contains(w.Commands, c => c.StartsWith("goto"));  // he walks after the player meanwhile
        // (the fake's walk arrives at once, in the air; that his leash keeps him out there is the next test's)
        var landed = Home with { X = Home.X + 160 };
        w.Others[Player] = landed;
        w.Airborne.Remove(Player);
        w.Run(f, 2);
        Assert.Single(w.Commands, c => c.StartsWith("teleport"));
        Assert.True(w.Of(v).Position.DistanceTo(landed) < 3, $"caught up on landing: {w.Of(v).Position}");
        Assert.Equal(Home, w.Of(v).Home);
    }

    // Review of ll-api3: while the catch-up waits he walks after the player with a GoTo, and the player can be farther
    // out than his leash (51 m from home for the game's villagers). The leash has to reach there, as it does for the
    // catch-up, or the game takes him home.
    [Fact]
    public void While_the_catch_up_waits_his_leash_reaches_the_player_and_the_game_never_takes_him_home()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        w.Run(f, 1);
        w.Airborne.Add(Player);
        w.Others[Player] = Home with { X = Home.X + 120, Y = Home.Y + 8 };  // a low glide, far out
        w.Run(f, 3);
        Assert.DoesNotContain(w.Commands, c => c.StartsWith("teleport"));
        Assert.True(w.Of(v).Position.DistanceTo(Home) > 51, $"he walked out after the player: {w.Of(v).Position}");
        Assert.Equal(Home, w.Of(v).Home);
        Assert.Equal(Bed, w.Of(v).Bed);
    }

    // A target whose state cannot be read (not a player, or kiln.players unavailable) is caught up as before.
    [Fact]
    public void A_target_not_known_to_be_in_the_air_is_caught_up_at_once()
    {
        var (w, f, v) = Setup();
        f.Follow(v, Player, 4, 40, owner: null);
        w.Others[Player] = Home with { X = Home.X + 300 };
        w.Run(f, 1);
        Assert.Single(w.Commands, c => c.StartsWith("teleport"));
    }
}
