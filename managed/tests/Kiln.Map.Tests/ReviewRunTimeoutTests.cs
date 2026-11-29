// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): MapActions.Run times out on its own.
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>The 10-second answer limit is enforced at the client step, which Kiln.Map subscribed only for a menu, a click
/// handler or a view read: a mod that only calls MapActions.Run (from a chat command, a key) waited forever.</summary>
public sealed class RunTimesOutAloneTests : MapTestBase
{
    [Fact]
    public void RunStartsTheClientStepThatTimesItOut()
    {
        MapRuntime.IsClientOverride = () => true;
        _ = MapActions.Run("act", Click());
        Assert.True(MapRuntime.ClientStarted);
    }
}
