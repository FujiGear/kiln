// SPDX-License-Identifier: MIT
// TAME-2: refunds held for an owner who left (TamingDefinition.HoldRefundsSeconds, the mod's opt-in). An escrow or a
// refund-on-fail attempt whose owner is not in game when it ends holds its refunds instead of submitting them into a
// session that is gone; once the same character is in game again in the same world they are given back into that
// session's inventories (ItemCosts.Refund to the holder of now), at most once each. The hold runs out, and a world change
// forfeits it. Without the opt-in nothing changes (the refund is tried at once and refused for the old session).
using Kiln;
using Xunit;
using static Kiln.TamingTests.TamingFixture;

namespace Kiln.TamingTests;

public sealed class TamingHeldRefundTests
{
    private static TamingDefinition Escrow(double hold = 120) =>
        Def(new FeedStep(Bait, 1), new FeedStep(Bait, 1)) with { Refund = TamingRefundPolicy.Escrow, HoldRefundsSeconds = hold };

    // A fed one bait, then left the server: the attempt fails OwnerLeft at the next tick
    private static (TamingFixture F, TamingProgress P) PaidThenLeft(TamingDefinition d)
    {
        var f = new TamingFixture().With(d);
        var p = f.Begin().Progress!;
        var r = f.Advance(p, f.Stack(Bait));
        Assert.True(r.Ok, r.Reason);
        f.World.Owners.Remove(f.A);
        f.Tick();
        Assert.Equal(TamingState.Failed, f.Engine.Inspect(p.Id)!.State);
        return (f, p);
    }

    // the same person and character, back with a new session entity
    private static TamingOwner Back(TamingFixture f, PlayerRef? who = null)
    {
        var p = (who ?? f.A) with { Entity = new EntityRef(new EntityId(40), 9) };
        var o = new TamingOwner(p, p.Entity, 77, new WorldPosition(0, 0, 0));
        f.World.Back.Add(o);
        return o;
    }

    [Fact]
    public void An_escrow_refund_of_an_owner_who_left_is_held_and_given_into_their_new_session_once()
    {
        var (f, p) = PaidThenLeft(Escrow());
        Assert.Empty(f.Costs.Refunds);                      // nothing submitted into the session that is gone
        Assert.Equal(1, f.Engine.HeldRefunds);
        var held = Assert.Single(f.Engine.Inspect(p.Id)!.Refunds);
        Assert.True(held.Held);
        Assert.Null(held.Refund);
        var failed = Assert.Single(f.Events.OfType<TamingFailedEvent>());
        Assert.Equal("OwnerLeft", failed.Cause);
        Assert.True(Assert.Single(failed.After.Refunds).Held);

        f.Pass(5);                                          // still away: nothing
        Assert.Empty(f.Costs.RefundsTo);
        var back = Back(f);
        f.Pass(1);
        var to = Assert.Single(f.Costs.RefundsTo);
        Assert.Equal((held.Paid, back.Entity, TamingEngine.HeldRefundId(held.Paid.RequestId)), (to.Paid, to.Holder, to.Request));
        f.Tick();
        var returned = Assert.Single(f.Events.OfType<TamingRefundsReturnedEvent>());
        Assert.Equal((p.Id, back.Player.Entity), (returned.Attempt, returned.Owner.Entity));
        Assert.True(Assert.Single(returned.Refunds).Refund!.Committed);
        Assert.Equal(0, f.Engine.HeldRefunds);
        var after = Assert.Single(f.Engine.Inspect(p.Id)!.Refunds);
        Assert.False(after.Held);
        Assert.True(after.Refund!.Committed);
        f.Pass(5);
        Assert.Single(f.Costs.RefundsTo);                   // given once
    }

    [Fact]
    public void Without_the_opt_in_a_refund_of_an_owner_who_left_is_tried_at_once_and_nothing_is_held()
    {
        var (f, _) = PaidThenLeft(Escrow(hold: 0));
        Assert.Single(f.Costs.Refunds);                     // as before: kiln.item_costs refuses it for the old session
        Assert.Equal(0, f.Engine.HeldRefunds);
        Back(f);
        f.Pass(5);
        Assert.Empty(f.Costs.RefundsTo);
    }

    [Fact]
    public void A_refund_refused_because_the_owner_left_on_its_way_is_held_too()
    {
        // A cancels in game; the escrow refund goes out and comes back refused for their session (they left meanwhile)
        var f = new TamingFixture();
        var engine = new TamingEngine(f.World, new StaleRefunds((paid, id) => new CostReceipt(paid.Item, paid.Taken, 0, false)
        {
            RequestId = id, RefundOf = paid.RequestId, Kind = CostKind.StackRefund, Refusal = CostRefusal.StaleSession, Reason = "the owner is not in game",
        })) { Tell = f.Events.Add, Ask = ev => ev };
        engine.Define(Escrow(), "mod-a");
        var q = engine.Begin(f.A, f.Dog, "mod-a:wolf", Guid.NewGuid()).Progress!;
        Assert.True(Done(engine.Advance(f.A, q.Id, Token(q), f.Stack(Bait))).Ok);
        q = engine.Inspect(q.Id)!;
        var cancel = Done(engine.Cancel(f.A, q.Id, Token(q)));
        Assert.True(cancel.Ok, cancel.Reason);
        Assert.Equal(1, engine.HeldRefunds);
        Assert.True(Assert.Single(engine.Inspect(q.Id)!.Refunds).Held);
    }

    private sealed class StaleRefunds(Func<CostReceipt, Guid, CostReceipt> answer) : ITamingCosts
    {
        private readonly FakeTamingCosts _inner = new();
        public Task<CostReceipt> Take(ItemSelection selection, int count, Guid requestId) => _inner.Take(selection, count, requestId);
        public Task<CostReceipt> Wear(ItemSelection selection, int wear, Guid requestId, bool allowBreak) => _inner.Wear(selection, wear, requestId, allowBreak);
        public Task<CostReceipt> Refund(CostReceipt paid, Guid requestId) => Task.FromResult(answer(paid, requestId));
        public Task<CostReceipt> RefundTo(CostReceipt paid, EntityRef holder, Guid requestId) => _inner.RefundTo(paid, holder, requestId);
        public IReadOnlyList<InventorySlot> Slots(EntityRef owner) => [];
    }

    [Fact]
    public void A_held_refund_runs_out_and_a_new_world_forfeits_it()
    {
        var (f, p) = PaidThenLeft(Escrow(hold: 10));
        f.Pass(11);
        var lost = Assert.Single(f.Events.OfType<TamingRefundsForfeitedEvent>());
        Assert.Equal(("Expired", p.Id), (lost.Cause, lost.Attempt));
        Assert.Single(lost.Paid);
        Back(f);
        f.Pass(1);
        Assert.Empty(f.Costs.RefundsTo);

        var (g, _) = PaidThenLeft(Escrow());
        g.World.WorldEpoch = 2;
        Back(g);
        g.Tick();
        Assert.Equal("WorldEnded", Assert.Single(g.Events.OfType<TamingRefundsForfeitedEvent>()).Cause);
        Assert.Empty(g.Costs.RefundsTo);
    }

    [Fact]
    public void A_held_refund_goes_only_to_the_same_character_never_another_one_of_the_account()
    {
        var (f, _) = PaidThenLeft(Escrow());
        Back(f, f.A with { CharacterId = Guid.NewGuid() });  // the same Steam account, another character
        f.Pass(1);
        Assert.Empty(f.Costs.RefundsTo);
        Assert.Equal(1, f.Engine.HeldRefunds);
    }

    [Fact]
    public void A_full_inventory_keeps_the_refund_held_and_it_is_tried_again()
    {
        var (f, _) = PaidThenLeft(Escrow());
        var tries = 0;
        f.Costs.RefundToAnswer = (paid, holder, id) => ++tries == 1
            ? new CostReceipt(paid.Item, paid.Taken, 0, false) { RequestId = id, RefundOf = paid.RequestId, Kind = CostKind.StackRefund, Refusal = CostRefusal.NoRoom }
            : new CostReceipt(paid.Item, paid.Taken, paid.Taken, true) { RequestId = id, RefundOf = paid.RequestId, Kind = CostKind.StackRefund };
        Back(f);
        f.Pass(1);
        f.Tick();
        Assert.Equal(1, f.Engine.HeldRefunds);
        Assert.Empty(f.Events.OfType<TamingRefundsReturnedEvent>());
        f.Pass(1);
        f.Tick();
        Assert.Equal(2, f.Costs.RefundsTo.Count);
        Assert.Single(f.Events.OfType<TamingRefundsReturnedEvent>());
        Assert.Equal(0, f.Engine.HeldRefunds);
    }

    [Theory]
    [InlineData(-1)]
    [InlineData(86401)]
    [InlineData(double.NaN)]
    public void A_hold_outside_0_to_86400_seconds_is_refused(double hold) =>
        Assert.Throws<ArgumentException>(() => TamingEngine.Validate(Escrow(hold)));
}
