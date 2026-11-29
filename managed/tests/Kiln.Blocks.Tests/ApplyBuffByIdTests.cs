// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Abilities.ApplyBuff by the game's buff id (since mod API 0.2.30; Living Legends' "Rested" 0xcdbe9c80): the
/// game's applyBuff only hashes the reference, so Kiln passes 16 bytes with the id's hash, as RemoveBuff(uint) does. The
/// buff itself runs in a lab (mods/tests/abilities-test).</summary>
public sealed class ApplyBuffByIdTests
{
    [Theory]
    [InlineData(0xcdbe9c80u)]  // Rested
    [InlineData(0x339519bdu)]  // the healing potion's heal over time
    [InlineData(0xffffffffu)]
    public void TheReferenceKilnPassesHashesToTheId(uint id)
    {
        var g = Abilities.BuffRefOf(id);
        Assert.Equal(id, Abilities.IdOf(g));
        Assert.Equal(g, Abilities.BuffRefOf(id));  // made once per id
    }

    [Fact]
    public async Task BadArgumentsComeBackAsTheGuidOverloadsDo()
    {
        // as ApplyBuff(target, Guid): the task faults, the call does not throw
        await Assert.ThrowsAsync<ArgumentException>(() => Abilities.ApplyBuff(new EntityId(5), 0u, TimeSpan.FromSeconds(60)));
        await Assert.ThrowsAsync<ArgumentException>(() => Abilities.ApplyBuff(EntityId.None, 0xcdbe9c80u));
        var t = Abilities.ApplyBuff(EntityId.None, 0xcdbe9c80u, TimeSpan.FromSeconds(60), new EntityId(9));
        Assert.True(t.IsFaulted);
    }

    [Fact]
    public void TheIdOverloadIsChosenForAGameIdConstantAndASmallLiteral()
    {
        // GameBuffs.Ids.X are const uint; a uint literal and a small int literal both pick the id overload, never the GUID one
        const uint rested = 0xcdbe9c80;
        Task<EntityId> a = Abilities.ApplyBuff(EntityId.None, rested);
        Task<EntityId> b = Abilities.ApplyBuff(EntityId.None, 5, TimeSpan.FromSeconds(1));
        Assert.True(a.IsFaulted && b.IsFaulted);
    }
}
