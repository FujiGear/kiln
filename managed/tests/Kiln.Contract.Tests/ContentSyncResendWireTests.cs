// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Contract.Tests;

/// <summary>EMBER #2: the client's request for the parts of a content state it lacks (kiln:content message 2), on the wire.</summary>
public sealed class ContentSyncResendWireTests
{
    [Fact]
    public void The_resend_request_reads_back_and_bounds_its_part_list()
    {
        var w = new NetWriter();
        new ContentSync.ResendMsg(0x81ff0037, 7, [2, 3, 4, 5, 6]).Encode(w);
        var r = new NetReader(w.ToArray());
        var m = ContentSync.ResendMsg.Decode(ref r);
        Assert.Equal(0x81ff0037u, m.StateId);
        Assert.Equal(7, m.Parts);
        Assert.Equal(new ushort[] { 2, 3, 4, 5, 6 }, m.Missing);

        var bad = new NetWriter().UInt32(1).UInt16(2).VarUInt(ContentSync.MaxParts + 1UL);
        Assert.Throws<NetFormatException>(() =>
        {
            var br = new NetReader(bad.ToArray());
            ContentSync.ResendMsg.Decode(ref br);
        });
        Assert.Equal("3-7", ContentSync.Ranges([2, 3, 4, 5, 6]));
        Assert.Equal("1, 3-4, 9", ContentSync.Ranges([8, 0, 2, 3]));
    }
}
