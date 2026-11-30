// SPDX-License-Identifier: MIT
using Kiln;
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerHoldEventTests
{
    [Fact]
    public void An_unreachable_event_carries_the_owner_and_both_positions_as_read_only_evidence()
    {
        var v = new Villager(new EntityId(42), 17);
        var owner = new ModInfo("test.holder", "Holder", "1.0.0", "no-such-folder");
        var spot = new WorldPosition(100, 80, 100);
        var at = new WorldPosition(100, 30, 100);
        var ev = new VillagerHoldUnreachableEvent(v, spot, at, VillagerHoldUnreachableReason.NoGround, 3, owner);
        Assert.IsAssignableFrom<KilnEvent>(ev);
        Assert.Same(v, ev.Villager);
        Assert.Same(owner, ev.Owner);
        Assert.Equal(spot, ev.Spot);
        Assert.Equal(at, ev.At);
        Assert.Equal(3, ev.Attempts);
        Assert.Equal(VillagerHoldUnreachableReason.NoGround, ev.Reason);
        foreach (var name in new[] { "Villager", "Owner", "Spot", "At", "Attempts", "Reason" })
            Assert.Null(typeof(VillagerHoldUnreachableEvent).GetProperty(name)!.SetMethod);
        Assert.Null(typeof(VillagerHoldUnreachableEvent).GetProperty("Return"));
    }

    [Fact]
    public void An_unreachable_event_is_server_tick_thread_only_and_logs_its_evidence()
    {
        var type = typeof(VillagerHoldUnreachableEvent);
        Assert.True(Attribute.IsDefined(type, typeof(ServerOnlyAttribute)));
        Assert.True(Attribute.IsDefined(type, typeof(TickThreadOnlyAttribute)));
        var ev = new VillagerHoldUnreachableEvent(new Villager(new EntityId(42), 17), new WorldPosition(1, 46, 2),
            new WorldPosition(1, 0, 2), VillagerHoldUnreachableReason.NoGround, 3, null);
        Assert.Null(ev.Owner);
        Assert.Contains("NoGround", ev.ToString());
        Assert.Contains("3 attempts", ev.ToString());
        Assert.Contains(ev.Spot.ToString(), ev.ToString());
        Assert.Contains(ev.At.ToString(), ev.ToString());
    }
}
