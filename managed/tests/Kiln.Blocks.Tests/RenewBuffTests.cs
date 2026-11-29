// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Abilities.RenewBuff (since 0.2.0-dev.31.34, Living Legends #31): a buff's time left set again with no gap, over
/// the renewal's seams (the buff entity, its two lifetimes, the game's applyBuff). The game's own part (applyBuffCore's
/// "ResetTime": the end is now + the buff entity's lifetime) is static RE, docs/kiln/services/abilities.md.</summary>
public sealed class RenewBuffTests
{
    private const uint Aura = 0x9887fff3;
    private static readonly EntityId Player = new(7), Buff = new(77);

    private sealed class Game
    {
        public EntityId Has = EntityId.None;
        public readonly List<string> Calls = [];

        public Abilities.BuffRenewal Renewal() => new()
        {
            FindBuff = (target, id) => target == Player && id == Aura ? Has : EntityId.None,
            ReadLifeTime = _ => 123L,
            SetLifeTime = (buff, ns) =>
            {
                Calls.Add($"lifetime {buff.Value} {ns}");
                return true;
            },
            Apply = (target, id, duration, source) =>
            {
                Calls.Add($"apply {target.Value} 0x{id:x8} {duration.TotalSeconds} {source.Value}");
                return new EntityId(500);
            },
        };
    }

    [Fact]
    public async Task A_buff_the_entity_has_gets_the_new_lifetime_before_the_games_applyBuff_renews_it()
    {
        var g = new Game { Has = Buff };
        var impact = await g.Renewal().Renew(Player, Aura, TimeSpan.FromMinutes(10), Player);
        Assert.Equal(new EntityId(500), impact);
        // the lifetime first: the game's renewal sets the end to now + the buff entity's lifetime
        Assert.Equal([$"lifetime 77 {TimeSpan.FromMinutes(10).Ticks * 100}", "apply 7 0x9887fff3 600 7"], g.Calls);
    }

    [Fact]
    public async Task A_buff_the_entity_does_not_have_is_applied()
    {
        var g = new Game();
        await g.Renewal().Renew(Player, Aura, TimeSpan.FromSeconds(90), EntityId.None);
        Assert.Equal(["apply 7 0x9887fff3 90 0"], g.Calls);
    }

    [Fact]
    public async Task A_failed_lifetime_write_stops_the_impact_and_a_failed_impact_restores_the_lifetime()
    {
        var g = new Game { Has = Buff };
        var r = g.Renewal();
        r.SetLifeTime = (_, _) => false;
        await Assert.ThrowsAsync<InvalidOperationException>(() => r.Renew(Player, Aura, TimeSpan.FromSeconds(5), Player));
        Assert.Empty(g.Calls);

        r = g.Renewal();
        r.Apply = (_, _, _, _) => throw new InvalidOperationException("impact unavailable");
        await Assert.ThrowsAsync<InvalidOperationException>(() => r.Renew(Player, Aura, TimeSpan.FromSeconds(5), Player));
        Assert.Equal(["lifetime 77 5000000000", "lifetime 77 123"], g.Calls);
    }

    [Fact]
    public async Task It_stays_finite_and_bad_arguments_fault_the_task()
    {
        var g = new Game { Has = Buff };
        var r = g.Renewal();
        await Assert.ThrowsAsync<ArgumentException>(() => r.Renew(Player, 0, TimeSpan.FromSeconds(5), EntityId.None));
        await Assert.ThrowsAsync<ArgumentException>(() => r.Renew(EntityId.None, Aura, TimeSpan.FromSeconds(5), EntityId.None));
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(() => r.Renew(Player, Aura, TimeSpan.Zero, EntityId.None));
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(() => r.Renew(Player, Aura, TimeSpan.FromSeconds(-1), EntityId.None));
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(() => r.Renew(Player, Aura, Abilities.MaxRenewal + TimeSpan.FromSeconds(1), EntityId.None));
        Assert.Empty(g.Calls);
        // the public call faults its task the same way, before it touches the game
        Assert.True(Abilities.RenewBuff(Player, 0, TimeSpan.FromSeconds(5)).IsFaulted);
        Assert.True(Abilities.RenewBuff(Player, Aura, TimeSpan.Zero).IsFaulted);
    }
}
