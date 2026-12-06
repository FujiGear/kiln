// SPDX-License-Identifier: MIT
using Xunit;
namespace Kiln.Blocks.Tests;
public sealed class BuffItemTests
{
    [Fact]
    public async Task InvalidRequestsRefuseBeforeServicesOrGameCalls()
    {
        var target = new EntityId(7);
        var buff = Guid.NewGuid();
        await Assert.ThrowsAsync<ArgumentException>(() => Abilities.ApplyBuffWithItem(EntityId.None, buff, 1));
        await Assert.ThrowsAsync<ArgumentException>(() => Abilities.ApplyBuffWithItem(target, Guid.Empty, 1));
        await Assert.ThrowsAsync<ArgumentException>(() => Abilities.ApplyBuffWithItem(target, buff, 0));
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(() => Abilities.ApplyBuffWithItem(target, buff, 1, TimeSpan.FromTicks(-1)));
        await Assert.ThrowsAsync<OverflowException>(() => Abilities.ApplyBuffWithItem(target, buff, 1, TimeSpan.MaxValue));
    }
}
