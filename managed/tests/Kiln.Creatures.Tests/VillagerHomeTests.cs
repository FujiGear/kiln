// SPDX-License-Identifier: MIT
// Villager.SetHome (since 0.2.0-dev.31.33, Living Legends #26): the home is saved with the world and the game takes the
// villager there when he is past his leash, so a place that is no place in the world is refused before anything else.
using Kiln;
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerHomeTests
{
    private static readonly Villager V = new(new EntityId(2034), 0xabc00001u);

    [Theory]
    [InlineData(double.NaN, 100, 100)]
    [InlineData(100, double.PositiveInfinity, 100)]
    [InlineData(0, 0, 0)]                // the game's "no home"
    [InlineData(-600, 100, 100)]         // west of the world (beyond its 512 m margin)
    [InlineData(100, 100, 10_800)]       // south of it
    [InlineData(100, 3_100, 100)]        // above it
    [InlineData(100, -600, 100)]         // below its voxels
    [InlineData(1e30, 100, 100)]         // a float that saturates
    public void A_home_that_is_no_place_in_the_world_is_refused(double x, double y, double z) =>
        Assert.Throws<ArgumentException>(() => { _ = V.SetHome(new WorldPosition(x, y, z)); });  // thrown by the call, not the task
}
