// SPDX-License-Identifier: MIT
// The toast at the first main menu when mods did not start (ModStartNotice): its words for a count.
using Xunit;

namespace Kiln.ModStartNoticeTests;

public sealed class ModStartNoticeTests
{
    [Fact]
    public void One_toast_says_how_many_and_where_to_look()
    {
        Assert.Null(ModStartNotice.Text(0));
        Assert.Equal("Kiln: 1 mod did not start. See Mods in the Kiln menu, or the launcher's Play page.", ModStartNotice.Text(1));
        Assert.Equal("Kiln: 4 mods did not start. See Mods in the Kiln menu, or the launcher's Play page.", ModStartNotice.Text(4));
    }
}
