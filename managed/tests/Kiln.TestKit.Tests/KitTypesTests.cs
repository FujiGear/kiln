// SPDX-License-Identifier: MIT
// The kit's kiln.types also holds the types its own fakes lay out: since 0.2.0-dev.32.16 Kiln.Abilities reads a native
// call's ImpactVariable records through kiln.types, and the Kiln.Game beside the tests does not have that type.
using Xunit;

namespace Kiln.TestKit.Tests;

public sealed class KitTypesTests
{
    [Fact]
    public void The_natives_fakes_impact_variable_records_are_described_by_name()
    {
        using var kiln = new KilnHarness();
        kiln.Boot();
        var (size, fields) = kiln.Run(() =>
        {
            var t = TestKitTypes.TypeTable.Find("keen::ImpactVariable")!;
            return (t.Size, t.Fields.Select(f => (f.Name, f.Offset, f.Type.Size)).ToArray());
        });
        Assert.Equal(24, size);   // AbilitiesAbi.Variable
        Assert.Equal([("type", 8, 4), ("size", 12, 2), ("offsetInBytes", 14, 2)], fields);
    }

    [Fact]
    public void A_kit_type_is_added_only_where_the_type_list_lacks_it()
    {
        var text = TypesFake.WithKitTypes("kiln.game.types\nkeen::uint16\t4\t2\t0x76D64E45\t-\n");
        var names = text.Split('\n', StringSplitOptions.RemoveEmptyEntries).Skip(1).Select(l => l.Split('\t')[0]).ToArray();
        Assert.Equal(["keen::uint16", "keen::uint32", "keen::HashKey32", "keen::ImpactVariable"], names);
        Assert.Contains("keen::uint16\t4\t2\t0x76D64E45\t-\n", text);   // the list's own line, not the kit's
    }
}
