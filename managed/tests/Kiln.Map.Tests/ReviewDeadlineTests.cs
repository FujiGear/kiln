// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): a handler knows how long the client still waits.
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>The client gives up after 10 s, but FindGroundAsync's own default was 10 s too, and the sample's teleport
/// chained two of them: the client said "no answer from the server" while the server still moved the player later. A
/// handler now reads the time the client still waits (<see cref="MapActionRequest.TimeLeft"/>), and FindGroundAsync's
/// default is that.</summary>
public sealed class HandlersKnowTheClientsDeadlineTests : MapTestBase
{
    [Fact]
    public async Task TimeLeftCountsDownFromTheRequestWithAMargin()
    {
        TimeSpan? left = null, later = null;
        MapActions.Handle("act", MapPermission.AnyPlayer, r =>
        {
            T.NowMs = 1000 + 2000;
            left = r.TimeLeft;
            T.NowMs = 1000 + 60_000;
            later = r.TimeLeft;
            return MapActionResult.Done();
        });
        var ok = await MapActionServer.Serve(new MapActionWire(1, "modA", "act", 1, 2, null, 2, 0, null, null),
            new MapSender(new EntityId(42), "Hero", 0, null, false), 1000);
        Assert.True(ok.Ok);
        Assert.Equal(TimeSpan.FromMilliseconds(MapActionClient.TimeoutMs - MapActionServer.DeadlineMarginMs - 2000), left);
        Assert.Equal(TimeSpan.Zero, later);
    }

    [Fact]
    public void ARequestKilnDidNotServeHasTheWholeLimit()
    {
        var r = new MapActionRequest("a", "modA", new EntityId(1), "x", 0, default, null, null);
        Assert.Equal(TimeSpan.FromMilliseconds(MapActionClient.TimeoutMs), r.TimeLeft);
    }
}
