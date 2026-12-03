// SPDX-License-Identifier: MIT
// No Kiln.Game beside these tests: the kit's kiln.types answers as a build without a type table, yet still names the
// ImpactVariable records its natives fake lays out, which Kiln.Abilities reads by name since 0.2.0-dev.32.16.
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.AbilitiesTests;

public sealed class KitTypesWithoutGameTests
{
    [Fact]
    public void Without_a_Kiln_Game_the_kit_names_its_impact_variable_records_and_lists_no_types()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var (size, available, count) = kiln.Run(() => (GameTypes.Find("keen::ImpactVariable")?.Size ?? 0, GameTypes.Available, GameTypes.Count));
        Assert.Equal(24, size);
        Assert.False(available);
        Assert.Equal(0, count);
    }
}
