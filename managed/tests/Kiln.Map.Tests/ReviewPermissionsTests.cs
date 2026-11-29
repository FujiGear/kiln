// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): permission helpers have no default.
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>AllOf() of nothing allowed every player: a permission helper must never default to allowing.</summary>
public sealed class PermissionHelpersHaveNoDefaultTests : MapTestBase
{
    [Fact]
    public void AllOfAndAnyOfRefuseAnEmptyListOrANullCheck()
    {
        Assert.Throws<ArgumentException>(() => MapPermission.AllOf());
        Assert.Throws<ArgumentException>(() => MapPermission.AnyOf());
        Assert.Throws<ArgumentNullException>(() => MapPermission.AllOf(MapPermission.AnyPlayer, null!));
        Assert.Throws<ArgumentNullException>(() => MapPermission.AnyOf(null!, MapPermission.Admin));
    }
}
