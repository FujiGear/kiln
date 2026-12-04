// SPDX-License-Identifier: MIT
// A game hosting its world: one kiln.log line when the hosted server world stops stepping (the pause menu of a world hosted
// offline) and one when it steps again (since 0.2.0-dev.32.17; Ugano27's report could not tell the two apart).
using Kiln.Host;
using Xunit;
using Assert = Xunit.Assert;

namespace Kiln.Host.Tests;

public sealed class HostedPauseTests
{
    private const string Paused = "lifecycle: hosted world paused at step ";

    [Fact]
    public void One_line_when_the_hosted_world_stops_and_one_when_it_steps_again()
    {
        var lines = new List<string>();
        var p = new HostedPause();
        p.Frame(5_000, lines.Add);           // no step yet (the world is loading): nothing to say
        p.Stepped(1, 10_000, lines.Add);
        p.Frame(10_999, lines.Add);          // a hitch under a second is no pause
        Assert.Empty(lines);
        p.Frame(11_000, lines.Add);
        p.Frame(11_016, lines.Add);
        p.Frame(60_000, lines.Add);          // every UI frame while paused: still the one line
        Assert.Equal([Paused + "1 (no step for 1000 ms; the pause menu of a world hosted offline stops it)"], lines);
        Assert.True(p.Paused);
        p.Stepped(2, 72_500, lines.Add);
        p.Stepped(3, 72_516, lines.Add);
        Assert.Equal(["lifecycle: hosted world resumed at step 2 after 62.5 s"], lines.Skip(1));
        Assert.False(p.Paused);
        // paused again: one more pair
        p.Frame(73_400, lines.Add);
        p.Frame(73_516, lines.Add);
        p.Frame(73_532, lines.Add);
        p.Stepped(4, 79_016, lines.Add);
        Assert.Equal(4, lines.Count);
        Assert.StartsWith(Paused + "3 ", lines[2], StringComparison.Ordinal);
        Assert.Equal("lifecycle: hosted world resumed at step 4 after 6.5 s", lines[3]);
    }

    [Fact]
    public void A_new_world_starts_without_a_resume_line()
    {
        var lines = new List<string>();
        var p = new HostedPause();
        p.Stepped(100, 1_000, lines.Add);
        p.Frame(5_000, lines.Add);
        Assert.Single(lines);
        p.Reset();                            // the world ended (or a new one starts)
        Assert.False(p.Paused);
        p.Frame(9_000, lines.Add);            // no step of the new world yet
        p.Stepped(1, 20_000, lines.Add);      // its first step: no "resumed"
        Assert.Single(lines);
    }
}
