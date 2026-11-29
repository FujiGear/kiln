// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): an answer always fits the client's read.
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>The answer's message is cut to fit the client's 512-byte read: the lane cut 250 UTF-16 units, 750 bytes of CJK
/// text, and the client dropped the whole answer (it then said "no answer from the server" after 10 s).</summary>
public sealed class AnswerFitsTheWireTests : MapTestBase
{
    [Theory]
    [InlineData('基')]  // 3 UTF-8 bytes
    [InlineData('é')]   // 2
    public async Task ALongMessageOfWideCharactersStillReachesTheClient(char c)
    {
        MapActions.Handle("act", MapPermission.AnyPlayer, _ => MapActionResult.Done(new string(c, 400)));
        T.OnRequest!(new MapActionWire(3, "modA", "act", 1, 2, null, 2, 0, null, null),
            new MapSender(new EntityId(42), "Hero", 0, null, false));
        T.RunAll();
        await Task.Yield();
        var (_, a) = Assert.Single(T.Answers);
        var w = new NetWriter();
        a.Encode(w);
        var r = new NetReader(w.ToArray());
        var back = MapAnswerWire.Decode(ref r);
        Assert.Equal(MapActionStatus.Ok, back.Result.Status);
        Assert.StartsWith(new string(c, 10), back.Message);
    }

    [Fact]
    public async Task ALongReasonOfWideCharactersStillReachesTheClient()
    {
        MapActions.Handle("act", MapPermission.Custom(_ => new string('拒', 300)), _ => MapActionResult.Done());
        T.OnRequest!(new MapActionWire(4, "modA", "act", 1, 2, null, 2, 0, null, null),
            new MapSender(new EntityId(42), "Hero", 0, null, false));
        T.RunAll();
        await Task.Yield();
        var (_, a) = Assert.Single(T.Answers);
        var w = new NetWriter();
        a.Encode(w);
        var r = new NetReader(w.ToArray());
        Assert.Equal(MapActionStatus.Refused, MapAnswerWire.Decode(ref r).Result.Status);
    }
}
