// SPDX-License-Identifier: MIT
// A guard order's catch-up (Guarding.cs: Command.Guard, VillagerFightOrder.Escort, pets and companions): when it is due.
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class GuardCatchUpTests
{
    private static readonly GuardOptions Escort = new() { CatchUpDistance = 40, StuckSeconds = 4 };

    [Fact]
    public void Far_behind_or_stuck_a_guard_is_caught_up()
    {
        Assert.NotNull(Guarding.CatchUpWhy(Escort, 60, busy: false, stillSinceMs: -1, now: 10_000, "state Idle", () => false));
        Assert.NotNull(Guarding.CatchUpWhy(Escort, 20, busy: false, stillSinceMs: 5_000, now: 10_000, "state Idle", () => false));
        Assert.Null(Guarding.CatchUpWhy(Escort, 20, busy: false, stillSinceMs: 8_000, now: 10_000, "state Idle", () => false));
        Assert.Null(Guarding.CatchUpWhy(Escort, 60, busy: true, stillSinceMs: -1, now: 10_000, "state Combat", () => false));
    }

    // Living Legends #34 (Sidekicks stage 2 escorts with CatchUp 40): while the player glides, falls or flies there is no
    // ground near the spot beside them, so a catch-up would put the escort in mid-air. Neither reason teleports him then;
    // the next check after the landing does.
    [Fact]
    public void No_catch_up_while_the_target_is_in_the_air()
    {
        Assert.Null(Guarding.CatchUpWhy(Escort, 120, busy: false, stillSinceMs: -1, now: 10_000, "state Guard", () => true));
        Assert.Null(Guarding.CatchUpWhy(Escort, 20, busy: false, stillSinceMs: 1_000, now: 10_000, "state Guard", () => true));
        Assert.NotNull(Guarding.CatchUpWhy(Escort, 120, busy: false, stillSinceMs: -1, now: 12_000, "state Guard", () => false));
    }

    // Kiln's own character flight (Rules.CharacterFlight, Unlimited or BuildingArea) holds the flying player in the
    // locomotion state BuildingFlying (docs/re/rules.md section 7), which kiln.players' Airborne does not count: a
    // follower caught up to a player flying that way lands in mid-air just as on a glide. Review of ll-api3.
    [Fact]
    public void A_catch_up_waits_through_a_glide_a_fall_a_flight_and_Kilns_character_flight()
    {
        static Func<PlayerStateId, bool?> Only(PlayerStateId on) => s => s == on ? true : s == PlayerStateId.Airborne ? false : null;
        Assert.True(CatchUpAir.InAir(Only(PlayerStateId.Airborne)));
        Assert.True(CatchUpAir.InAir(Only(PlayerStateId.LocomotionBuildingFlying)));
        Assert.False(CatchUpAir.InAir(Only(PlayerStateId.LocomotionWalking)));
        Assert.False(CatchUpAir.InAir(_ => null));  // nothing readable: on the ground, as before
    }

    [Fact]
    public void The_air_is_asked_only_when_a_catch_up_is_due()
    {
        var asked = 0;
        Assert.Null(Guarding.CatchUpWhy(Escort, 10, busy: false, stillSinceMs: -1, now: 10_000, "state Guard", () => ++asked > 0));
        Assert.Equal(0, asked);
    }
}
