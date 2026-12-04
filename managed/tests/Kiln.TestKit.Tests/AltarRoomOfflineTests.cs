// SPDX-License-Identifier: MIT
// The kit does not fake kiln.rules.base_count (0.2.0-dev.32.16): AltarClasses.Room() answers not Available with its reason
// on the tick thread and off it, never throwing, and the coverage table says so.
using Xunit;

namespace Kiln.TestKit.Tests;

public sealed class AltarRoomOfflineTests
{
    [Fact]
    public void The_altar_room_is_unavailable_offline_and_never_throws()
    {
        using var kiln = new KilnHarness();
        var room = kiln.Run(AltarClasses.Room);
        Assert.False(room.Available);
        Assert.False(kiln.Run(() => AltarClasses.UncountedAvailable));
        Assert.Equal((0, 0, 0), (room.Room, room.Total, room.Used));
        Assert.StartsWith("rules.altar_classes.uncounted is off", room.Reason);
        // off the tick thread: the same, with the reason to call it there
        var off = Task.Run(AltarClasses.Room).GetAwaiter().GetResult();
        Assert.False(off.Available);
        Assert.Contains("tick thread", off.Reason);
        Assert.Equal(CoverageKind.Unavailable, Assert.Single(Coverage.All, r => r.Capabilities.Contains("kiln.rules.base_count")).Kind);
    }
}
