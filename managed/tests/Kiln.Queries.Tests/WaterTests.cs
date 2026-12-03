// SPDX-License-Identifier: MIT
// Queries.WaterAt / WaterDepth / WaterArea (since 0.2.0-dev.32.13) on the test kit's kiln.queries, which has no water
// member: the numbers are checked first, then the row names itself; the mirror is the header's records.
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace QueriesTests;

public sealed unsafe class WaterTests
{
    private static readonly WorldPosition A = new(1000, 40, 2000);

    [Fact]
    public void The_mirror_is_the_headers_records()
    {
        Assert.Equal(40, sizeof(QueriesNative.WaterRequest));
        Assert.Equal(48, sizeof(QueriesNative.WaterResult));
        Assert.Equal(80, sizeof(QueriesNative.TableWater));
    }

    [Fact]
    public void Without_the_water_member_the_numbers_are_checked_and_then_the_row_names_itself()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        Assert.False(kiln.Run(() => Queries.WaterAvailable));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterAt(new WorldPosition(double.NaN, 0, 0))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterAt(new WorldPosition(0, 3e9, 0))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterDepth(A, -1)));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterDepth(A, Queries.MaxWaterRise + 0.5)));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 100, 1)));  // 201 x 201 points
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 10, 0)));
        // grids whose point count overflows a long: 2^32 a side (its square wraps to 0), and more than a long holds
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 1 - Math.Pow(2, -32), Math.Pow(2, -31))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 1, 1e-19)));
        Assert.Equal("queries.water", Assert.Throws<KilnUnavailableException>(() => kiln.Run(() => Queries.WaterAt(A))).Capability);
        Assert.Equal("queries.water", Assert.Throws<KilnUnavailableException>(() => kiln.Run(() => Queries.WaterArea(A, 4, 2))).Capability);
    }
}
