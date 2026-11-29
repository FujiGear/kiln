// SPDX-License-Identifier: MIT
// RegistryRows.Parse, Kiln's reader of registry.json's rows (dev.32 G3), on a report it does not expect: Refresh parses on a
// ThreadPool worker, where an exception would end the game's process, so a row of another shape is no row and a body that
// is not a report is null (review-gate-g3).
using Kiln;
using Xunit;

namespace Kiln.ItemsTests;

public sealed class RegistryRowsTests
{
    [Fact]
    public void A_row_of_another_shape_is_left_out_and_never_throws()
    {
        var rows = RegistryRows.Parse("""{"generation":2,"fields":[{"registry":5,"id":"game:a","field":"maxStack","result":1},{"registry":"items","id":["x"],"field":"maxStack","result":1},{"registry":"items","id":"game:b","field":{"p":1},"result":1},{"registry":"items","id":"game:c","field":"maxStack","result":7}],"truncated":{"fields":"many"}}""", 2);
        Assert.NotNull(rows);
        Assert.Equal(["game:c"], rows!.Ids("items"));
        Assert.Equal(2ul, rows.Generation);
        Assert.True(rows.Complete);
        var odd = RegistryRows.Parse("""{"generation":"three","fields":{"not":"a list"}}""", 3)!;
        Assert.Equal(3ul, odd.Generation);
        Assert.Equal(0, odd.Count);
        Assert.Null(RegistryRows.Parse("[1, 2]", 1));
    }
}
