// SPDX-License-Identifier: MIT
// PETS-2 item 1 (19d chapter 8 O2): a decorative downed body, as a mod's choice (PetDownedOutcome.Body). The combat body
// goes as for every down; an inert decorative body of the same creature lies at the anchor and is held there each step;
// it goes when the pet is revived, dismissed, re-anchored or its owner leaves; where none can be made the pet keeps its
// bodyless anchor; the bodyless anchor stays the default, and PetDowningEvent may choose the body per pet.
using Kiln;
using Xunit;

namespace Kiln.PetsTests;

public sealed class DecorTests : IDisposable
{
    private readonly RosterTests _t = new();

    public DecorTests() =>
        Assert.True(Pets.DefineAs(new PetDefinition { Id = "mod-a:lying", Creature = "game:enemy_wildbeast_wolf", Downed = new PetDownedPolicy { Outcome = PetDownedOutcome.Body } }, "mod-a").Ok);

    public void Dispose() => _t.Dispose();

    private PetSnapshot Downed(string def)
    {
        if (!_t.World.Online.ContainsKey(_t.A)) _t.World.Join(_t.A, new WorldPosition(10, 0, 10));
        var pet = _t.Grant(_t.A, def);
        Assert.True(_t.Do(PetRoster.Kind.Summon, _t.A, pet.Id).Ok);
        var body = _t.BodyOf(pet.Id);
        _t.Step(2);
        body.Health = 0;   // a lethal hit
        _t.Step(4);
        var p = _t.Roster.Get(pet.Id)!;
        Assert.Equal(PetLife.Downed, p.Life);
        Assert.False(_t.World.Bodies.ContainsKey(body.Entity));   // the combat body is gone
        return p;
    }

    [Fact]
    public void A_body_left_lying_is_a_decorative_body_at_the_anchor_held_each_step_never_the_combat_body()
    {
        var p = Downed("mod-a:lying");
        Assert.Equal(PetPresence.RecoveryAnchor, p.Presence);
        var decor = Assert.Single(_t.World.Decors);
        Assert.Equal(decor, p.DownedBody.Id.Value);
        Assert.True(p.Body.IsNone);
        Assert.Equal(p.RecoveryAnchor, _t.World.Bodies[decor].Position);
        var holds = _t.World.Holds;
        _t.Step(5);
        Assert.Equal(holds + 5, _t.World.Holds);
        Assert.Contains(_t.Names(), n => n == "Downed");
    }

    [Fact]
    public void The_decorative_body_goes_when_the_pet_is_dismissed_or_its_owner_leaves()
    {
        var p = Downed("mod-a:lying");
        var decor = p.DownedBody.Id.Value;
        Assert.True(_t.Do(PetRoster.Kind.Dismiss, _t.A, p.Id).Ok);
        _t.Step(2);
        Assert.False(_t.World.Bodies.ContainsKey(decor));
        Assert.True(_t.Roster.Get(p.Id)!.DownedBody.IsNone);
        // summoned again (its anchor next to its owner): no decorative body comes back by itself
        Assert.True(_t.Do(PetRoster.Kind.Summon, _t.A, p.Id).Ok);
        _t.Step(2);
        Assert.Single(_t.World.Decors);
        Assert.True(_t.Roster.Get(p.Id)!.DownedBody.IsNone);
    }

    [Fact]
    public void An_owner_who_leaves_takes_the_decorative_body_with_them()
    {
        var p = Downed("mod-a:lying");
        Assert.False(p.DownedBody.IsNone);
        var decor = p.DownedBody.Id.Value;
        _t.World.Leave(_t.A);
        _t.Step(3);
        Assert.False(_t.World.Bodies.ContainsKey(decor));
        Assert.Equal(PetLife.Downed, _t.Roster.Get(p.Id)!.Life);
    }

    [Fact]
    public void No_decorative_body_leaves_the_bodyless_anchor_and_the_anchor_stays_the_default()
    {
        _t.World.DecorRefusal = "SpawnRefused: off in the test";
        var refused = Downed("mod-a:lying");
        Assert.Equal(PetPresence.RecoveryAnchor, refused.Presence);
        Assert.True(refused.DownedBody.IsNone);
        _t.World.DecorRefusal = null;
        var plain = Downed("mod-a:wolf");   // the definition says nothing: Kiln's default, a bodyless anchor
        Assert.True(plain.DownedBody.IsNone);
        Assert.Empty(_t.World.Decors);
    }

    [Fact]
    public void PetDowningEvent_may_leave_a_body_lying_for_one_pet()
    {
        _t.DowningAnswer = PetDownedOutcome.Body;
        var p = Downed("mod-a:wolf");
        Assert.False(p.DownedBody.IsNone);
        Assert.Single(_t.World.Decors);
    }

    // review of PETS-2: a decorative body the world lost (another mod destroyed it, a cleanup) was forgotten without being
    // retired. Its Staging guard row, which the native guard matches by world and entity id, stayed: the next creature the
    // game gave that id was invulnerable and harmless; its broker binding and the pet-body mark Kiln.Blocks reads stayed too
    [Fact]
    public void A_decorative_body_the_world_lost_is_still_retired()
    {
        var p = Downed("mod-a:lying");
        var decor = p.DownedBody.Id.Value;
        _t.World.Bodies.Remove(decor);   // gone without Kiln
        _t.Step(2);
        Assert.True(_t.Roster.Get(p.Id)!.DownedBody.IsNone);
        Assert.Contains(_t.World.Log, l => l.StartsWith($"retire {decor} ", StringComparison.Ordinal));
        Assert.Equal(PetPresence.RecoveryAnchor, _t.Roster.Get(p.Id)!.Presence);   // the bodyless anchor stays
    }

    // review of PETS-2: a decorative body whose guard row was withdrawn (decisions.native_guards went off: every pet body is
    // retired) or whose lease the broker ended (its AI and SteeringAgent given back) was kept lying, a killable creature with
    // loot and XP or one walking off on its own program; one that died was kept as well
    [Theory]
    [InlineData("protection")]
    [InlineData("control")]
    [InlineData("dead")]
    public void A_decorative_body_that_lost_its_guard_or_its_lease_goes_and_the_pet_keeps_its_bodyless_anchor(string lost)
    {
        var p = Downed("mod-a:lying");
        var decor = p.DownedBody.Id.Value;
        var b = _t.World.Bodies[decor];
        if (lost == "protection") b.ProtectionLost = true;
        else if (lost == "control") b.ControlLost = "ControlFailed: Failed: the broker ended it";
        else b.Dead = true;
        _t.Step(2);
        var now = _t.Roster.Get(p.Id)!;
        Assert.True(now.DownedBody.IsNone);
        Assert.False(_t.World.Bodies.ContainsKey(decor));
        Assert.Equal((PetLife.Downed, PetPresence.RecoveryAnchor), (now.Life, now.Presence));
    }

    // review of PETS-2: a revive removes the decorative body just before the revived body is made; a revive that failed
    // after that (the spawn refused, the body not ready, the cost) left the pet downed as a bodyless anchor, the mod's choice
    // of a body left lying gone until its next down
    [Fact]
    public void A_revive_that_fails_after_the_decorative_body_went_lays_a_new_one_down()
    {
        var p = Downed("mod-a:lying");
        var first = p.DownedBody.Id.Value;
        _t.World.CreateRefusal = "SpawnRefused: off in the test";
        var r = _t.Do(PetRoster.Kind.Revive, _t.A, p.Id, maxStepsOverride: 600);
        Assert.False(r.Ok);
        Assert.StartsWith("SpawnRefused", r.Reason);
        var now = _t.Roster.Get(p.Id)!;
        Assert.Equal((PetLife.Downed, PetPresence.RecoveryAnchor), (now.Life, now.Presence));
        Assert.False(_t.World.Bodies.ContainsKey(first));
        Assert.False(now.DownedBody.IsNone);
        Assert.Equal(now.RecoveryAnchor, _t.World.Bodies[now.DownedBody.Id.Value].Position);
        _t.Step(3);
        Assert.False(_t.Roster.Get(p.Id)!.DownedBody.IsNone);   // held there as the first one was
        // no ground at all: NoSafeGround after the wait, and a body lies there again
        _t.World.CreateRefusal = null;
        _t.World.GroundOn = false;
        Assert.StartsWith("NoSafeGround", _t.Do(PetRoster.Kind.Revive, _t.A, p.Id, maxStepsOverride: 600).Reason);
        Assert.False(_t.Roster.Get(p.Id)!.DownedBody.IsNone);
        Assert.Equal(PetLife.Downed, _t.Roster.Get(p.Id)!.Life);
    }

    // lab r2, r3 (PETS-2) and the review's r1: the revive answered NoSafeGround with the decorative body lying at the anchor.
    // Leaving the decor's own entity out of the placement (8760db62) was not enough: the game makes a creature's parts with
    // it (the wolf's Hookshot_Pull_Entity_To_Player and Enemy_Weakspots_Wildlife_Wolf), and they stood within the keep-away of
    // every spot near the anchor; with the decor gone, the same revive placed its body (review lab r2-diag). The decor goes
    // first, and the placement waits a moment for the world to let its parts go
    [Fact]
    public void A_revive_takes_the_decorative_body_away_first_and_waits_for_its_parts_to_go()
    {
        _t.World.DecorPartsSeconds = 0.5;
        var p = Downed("mod-a:lying");
        var decor = p.DownedBody.Id;
        var r = _t.Do(PetRoster.Kind.Revive, _t.A, p.Id, maxStepsOverride: 600);
        Assert.True(r.Ok, r.Reason);
        var now = _t.Roster.Get(p.Id)!;
        Assert.Equal((PetLife.Ready, PetPresence.Live), (now.Life, now.Presence));
        Assert.True(now.DownedBody.IsNone);
        Assert.False(_t.World.Bodies.ContainsKey(decor.Value));
        var retired = _t.World.Log.FindIndex(l => l.StartsWith($"retire {decor.Value} ", StringComparison.Ordinal));
        var made = _t.World.Log.FindLastIndex(l => l.StartsWith("create ", StringComparison.Ordinal));
        Assert.True(retired >= 0 && retired < made, string.Join("; ", _t.World.Log));
    }

    // parts that never go (or no ground at all): the revive gives up after its wait, NoSafeGround, and the pet lies as before
    [Fact]
    public void A_revive_whose_spot_stays_taken_after_the_decorative_body_went_is_NoSafeGround_and_the_body_lies_again()
    {
        _t.World.DecorPartsSeconds = 3600;
        var p = Downed("mod-a:lying");
        var r = _t.Do(PetRoster.Kind.Revive, _t.A, p.Id, maxStepsOverride: 600);
        Assert.False(r.Ok);
        Assert.StartsWith("NoSafeGround", r.Reason);
        var now = _t.Roster.Get(p.Id)!;
        Assert.Equal((PetLife.Downed, PetPresence.RecoveryAnchor), (now.Life, now.Presence));
        Assert.False(now.DownedBody.IsNone);
    }
}
