// SPDX-License-Identifier: MIT
// 0.2.0-dev.32 (G14): the control folder's gate commands, which kilnctl gate show asks while the server runs: one field's
// journal for one key (kiln.gate journal_json) and the Gate's report, relayed as JSON; a refusal says why.
using Xunit;

namespace Kiln.Host.Tests;

public sealed class GateCommandTests
{
    private static readonly Func<(int, string?)> NoReport = () => (-1, null);

    [Fact]
    public void GateShowRelaysOneFieldsJournal()
    {
        string? asked = null;
        var (ok, message, json) = GateProbe.Command("gate show creatureState[e:12.3].health".Split(' '),
            r => { asked = r; return (0, "{\"base\":100,\"last\":80}"); }, NoReport);
        Assert.True(ok);
        Assert.Equal("creatureState[e:12.3].health", asked);
        Assert.Equal("{\"base\":100,\"last\":80}", json);
        Assert.Contains("creatureState[e:12.3].health", message);
    }

    [Theory]
    [InlineData(-1, "not running")]
    [InlineData(2, "no such registry")]
    [InlineData(3, "gives no journal")]
    public void GateShowSaysWhyThereIsNoJournal(int rc, string why)
    {
        var (ok, message, json) = GateProbe.Command(["gate", "show", "worldState[world].time"], _ => (rc, null), NoReport);
        Assert.False(ok);
        Assert.Null(json);
        Assert.Contains(why, message);
    }

    [Fact]
    public void GateReportRelaysTheGatesReport()
    {
        var (ok, _, json) = GateProbe.Command(["gate", "report"], _ => (-1, null), () => (0, "{\"format\":1}"));
        Assert.True(ok);
        Assert.Equal("{\"format\":1}", json);
        Assert.False(GateProbe.Command(["gate", "report"], _ => (-1, null), NoReport).Ok);
    }

    [Fact]
    public void AnotherGateWordIsRefused() =>
        Assert.Throws<ArgumentException>(() => GateProbe.Command(["gate", "holds"], _ => (0, "{}"), NoReport));
}
