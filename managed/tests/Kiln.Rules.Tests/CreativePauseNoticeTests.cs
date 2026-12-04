// SPDX-License-Identifier: MIT
// What the creative menu says and kiln.log writes about a hosted world the pause menu stopped (since 0.2.0-dev.32.17): the
// paused line, a refusal on every send, and the log lines of a request's way (not queued, merged, handled, dropped).
using System.Reflection;
using Kiln.TestKit;
using Xunit;

namespace Kiln.Rules.Tests;

public sealed class CreativePauseNoticeTests
{
    private static readonly EntityId Host = new(7), Remote = new(8);

    [Fact]
    public void ARequestOfTheSameControlSaysItTookTheWaitingOnesPlace_OnlyForTheHost()
    {
        var q = new CreativeInbox();
        CreativeRequest give = new(CreativeAsk.Give, Item: 0x1234, Count: 1), other = new(CreativeAsk.Give, Item: 0x5678, Count: 5);
        Assert.Equal(CreativeQueued.Queued, q.Offer(Host, give, true, null, 0));
        Assert.Equal(CreativeQueued.Merged, q.Offer(Host, other, true, null, 0));  // the server gives one take at a time anyway
        Assert.Equal(CreativeQueued.Queued, q.Offer(Remote, give, false, null, 0));
        Assert.Equal(CreativeQueued.Queued, q.Offer(Remote, other, false, null, 0));
        Assert.Equal(CreativeQueued.Invalid, q.Offer(Host, new(CreativeAsk.Effect, Item: 999, Count: 1), true, null, 0));
        Assert.True(q.TryDequeue(out var first));
        Assert.Equal((Host, other, true), (first.Player, first.Req, first.Local));
        Assert.Equal(2, q.Count);  // the remote player's two takes: a remote player's requests never merge
    }

    [Fact]
    public void ClearingSaysHowManyOfTheHostsPressesItDropped()
    {
        var q = new CreativeInbox();
        Assert.True(q.Enqueue(Host, new(CreativeAsk.State), true, at: 0));            // a poll: not a press
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Effect, Item: 10, Count: 0), true, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Boost, Count: 0, Value: 5), true, at: 0));  // a quiet resync: a poll
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Time, Value: 6), true, at: 0));
        Assert.True(q.Enqueue(Remote, new(CreativeAsk.Time, Value: 6), false, at: 0));
        Assert.Equal(2, q.Clear());
        Assert.Equal(0, q.Count);
        Assert.Equal(0, q.Clear());
    }

    [Fact]
    public void ThePausedLineShowsOnlyWhileTheWorldIsStopped()
    {
        Assert.Null(CreativeMenu.PausedLine(false));
        Assert.Equal("The game is paused: this applies when you resume.", CreativeMenu.PausedLine(true));
        Assert.False(CreativeNet.HostWorldStopped);  // not hosting: never paused here, whatever the tick's age
    }

    [Fact]
    public void TheMenuShowsWhyARequestDidNotGo_AndKilnLogSaysItOncePerKindEachTimeTheMenuOpens()
    {
        var lines = new List<(LogLevel Level, string Text)>();
        var sink = CreativeNet.LogSink;
        CreativeNet.LogSink = (level, text) => lines.Add((level, text));
        try
        {
            CreativeNet.MenuOpened(null);
            Assert.Equal([(LogLevel.Info, "creative menu opened: no state yet, joined or no world")], lines);
            CreativeRequest unknown = new(CreativeAsk.Effect, Item: 999, Count: 1);
            Assert.False(CreativeMenu.Send(unknown));
            Assert.Equal(("This server cannot do that (it needs a newer Kiln).", false), CreativeMenu.Reply);
            Assert.False(CreativeMenu.Send(unknown));
            Assert.Equal(2, lines.Count);
            Assert.Equal((LogLevel.Warn, "creative menu: Effect #999 on not queued: not a known power (hosting no)"), lines[1]);
            // another kind is a line of its own; the same kind again after the menu opens again too
            Assert.False(CreativeNet.Ask(new(CreativeAsk.Boost, Count: 1, Value: 99)));
            Assert.Equal("creative menu: Boost x99 not queued: not a strength 1 to 50 (hosting no)", lines[^1].Text);
            CreativeNet.MenuOpened(null);
            Assert.False(CreativeMenu.Send(unknown));
            Assert.Equal(5, lines.Count);
            Assert.Equal(lines[1], lines[^1]);
        }
        finally
        {
            CreativeNet.LogSink = sink;
            CreativeMenu.OnDisconnected();
        }
    }

    [Theory]
    [InlineData("notice")]
    [InlineData("player-changed")]
    [InlineData("stale-switch")]
    [InlineData("enable-order")]
    [InlineData("remote-permission")]
    [InlineData("slow-tick")]
    [InlineData("boost-revert")]
    [InlineData("boost-resync")]
    public void AHostedWorldStoppedByThePauseMenu(string scenario) => CreativePauseTests.InIsolation(typeof(CreativePauseNoticeScenario), scenario);
}

public static class CreativePauseNoticeScenario
{
    public static void Run(string scenario)
    {
        var now = 1_000_000L;
        CreativeNet.Clock = () => now;
        using var k = new KilnHarness();
        var host = k.Players.Join("SyntheticHost", rights: PlayerPermissions.KickBan);
        k.Step();
        var environment = typeof(UnlimitedFlightScenario).GetNestedType("Environment", BindingFlags.NonPublic)!;
        var env = (IDisposable)Activator.CreateInstance(environment, [host.Entity, uint.MaxValue, ClientState.Hosting])!;
        try
        {
            Assert.True(k.Run(() => Creative.Set(host.Entity, true)).Ok);
            k.Step(6);
            bool On(string effect) => k.Run(() => Creative.Effects(host.Entity)).Single(e => e.Name == effect).Requested;
            var state = k.Run(() => CreativeServer.StateOf(host.Entity));
            Assert.False(CreativeNet.HostWorldStopped);
            Assert.Null(CreativeMenu.PausedLine(CreativeNet.HostWorldStopped));
            CreativeNet.MenuOpened(state);
            Assert.Single(k.FindLogs("creative menu opened: creative on"));
            Assert.Single(k.FindLogs("hosting, world stepping"));

            if (scenario == "remote-permission")
            {
                var remote = k.Players.Join("UnprivilegedRemote");
                Assert.True(CreativeTools.HasPermission(host.Entity));
                Assert.False(CreativeTools.HasPermission(remote.Entity));
                k.Run(() => CreativeServer.Handle(remote.Entity, CreativeMenu.CreativeModeRequest(true), local: false));
                Assert.False(k.Run(() => Creative.IsOn(remote.Entity)));
                Assert.Single(k.FindLogs("asked Creative on: refused: You may not use /creative."));
                return;
            }
            if (scenario == "slow-tick")
            {
                // A connected co-op player does not pause the world. Even a save/stall over the heuristic's threshold
                // must only affect the notice: no request runs on a UI frame, and none is duplicated on the next step.
                k.Players.Join("Remote");
                now += 2_000;
                Assert.True(CreativeNet.HostWorldStopped);
                Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", false)));
                Assert.True(On("mining"));
                k.Step();
                Assert.False(CreativeNet.HostWorldStopped);
                Assert.False(On("mining"));
                k.Step(4);
                Assert.Single(k.FindLogs("asked Effect mining off: ok"));
                return;
            }
            if (scenario == "enable-order")
            {
                Assert.True(k.Run(() => Creative.Set(host.Entity, false)).Ok);
                now += CreativeNet.StoppedMs + 1;
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(true)));
                Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", false)));
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(false)));
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(true)));
                k.Step();
                Assert.True(k.Run(() => Creative.IsOn(host.Entity)));
                Assert.False(On("mining"));
                Assert.Empty(k.FindLogs("asked Effect mining off: refused"));
                return;
            }
            if (scenario is "boost-revert" or "boost-resync")
            {
                CreativeBoost.Clock = () => now;
                Assert.Null(CreativeBoost.Set(20));
                if (scenario == "boost-revert") Assert.Null(CreativeBoost.Set(1));
                now += CreativeBoost.RetryMs + 1;
                CreativeBoost.Tick(); // quiet resync coalesces with the pick, retaining its answer
                k.Step(4);
                var wanted = scenario == "boost-revert" ? 1 : 20;
                Assert.Equal(wanted, CreativeBoost.Server!.Value.Strength);
                Assert.Single(k.FindLogs("asked Boost"));
                Assert.Single(k.FindLogs($"asked Boost x{wanted}: ok"));
                return;
            }
            if (scenario == "stale-switch")
            {
                const BindingFlags flags = BindingFlags.NonPublic | BindingFlags.Static;
                var switches = (Dictionary<string, (bool Want, long At)>)typeof(CreativeMenu).GetField("PendingEffects", flags)!.GetValue(null)!;
                // An already applied press left a timestamp in the menu. A later pause must not revive it.
                switches["mining"] = (false, 0);
                typeof(CreativeMenu).GetMethod("KeepPending", flags)!.Invoke(null, [now]);
                bool Shown() => CreativeText.Shown(true, switches.TryGetValue("mining", out var p) ? p : null, now);
                void Frame() => typeof(CreativeMenu).GetMethod("KeepPending", flags)!.Invoke(null, [now]);
                Assert.True(Shown());
                Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", false)));
                now += 20_000; // no intervening menu frames: the waiting press must still show
                Frame();
                Assert.False(Shown());
                Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", !Shown())));
                Frame();
                Assert.True(Shown()); // pressed twice: a final explicit on, not two inverse operations
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(false)));
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(true)));
                k.Step();
                Frame();
                Assert.True(On("mining"));
                Assert.Empty(switches);
                Assert.Null(typeof(CreativeMenu).GetField("_pendingMode", flags)!.GetValue(null));
                Assert.Single(k.FindLogs("asked Effect mining on: ok"));
                Assert.Single(k.FindLogs("asked Creative on: ok"));
                return;
            }

            // the pause menu stops the world: no step from here
            now += CreativeNet.StoppedMs + 1;
            Assert.True(CreativeNet.HostWorldStopped);
            Assert.Equal("The game is paused: this applies when you resume.", CreativeMenu.PausedLine(CreativeNet.HostWorldStopped));
            CreativeNet.MenuOpened(state);
            Assert.Single(k.FindLogs($"hosting, world stopped {CreativeNet.StoppedMs + 1} ms (the requests wait for it)"));
            Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", false)));
            Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", true)));
            Assert.True(CreativeMenu.Send(CreativeMenu.EffectRequest("mining", false)));
            for (var i = 0; i < 10; i++) Assert.True(CreativeNet.Ask(new(CreativeAsk.State)));

            if (scenario == "player-changed")
            {
                // another character of this game hosts now (a reload into another save, the entity id reused or not)
                var other = k.Players.Join("OtherHost", rights: PlayerPermissions.KickBan);
                env.Dispose();
                env = (IDisposable)Activator.CreateInstance(environment, [other.Entity, uint.MaxValue, ClientState.Hosting])!;
                k.Step();
                Assert.Single(k.FindLogs("creative menu: Effect mining off dropped: the host's player changed"));
                Assert.Empty(k.FindLogs("asked Effect mining"));
                Assert.True(On("mining"));
                // a press of the new host's, then the world closes before it steps
                now += CreativeNet.StoppedMs + 1;
                Assert.True(CreativeMenu.Send(CreativeMenu.CreativeModeRequest(true)));
                CreativeNet.WorldClosed();
                Assert.Single(k.FindLogs("creative menu: 1 request(s) of the host's dropped: the world closed before it ran them"));
                Assert.Empty(k.FindLogs("not queued"));
                return;
            }

            // two takes while paused: the second takes the first one's place, and the menu says only the last applies
            Assert.True(CreativeMenu.Send(new(CreativeAsk.Give, Item: 0x1234, Count: 1)));
            Assert.True(CreativeMenu.Send(new(CreativeAsk.Give, Item: 0x1234, Count: 2)));
            Assert.Equal(("The game is paused: only your last take applies when you resume.", true), CreativeMenu.Reply);
            Assert.Empty(k.FindLogs("not queued"));
            Assert.True(On("mining"));

            // five seconds later the player resumes
            now += 4699;
            k.Step();
            Assert.False(CreativeNet.HostWorldStopped);
            Assert.Null(CreativeMenu.PausedLine(CreativeNet.HostWorldStopped));
            Assert.False(On("mining"));
            var asked = Assert.Single(k.FindLogs("asked Effect mining"));
            Assert.Contains("SyntheticHost asked Effect mining off: ok", asked.Text, StringComparison.Ordinal);
            Assert.EndsWith("(queued 4699 ms)", asked.Text, StringComparison.Ordinal);
            Assert.Empty(k.FindLogs("not queued"));
            Assert.Empty(k.FindLogs("dropped"));
            // a refused request says so too, with the server's reply
            now += 10;
            Assert.True(CreativeMenu.Send(new(CreativeAsk.Cycle, Count: 99)));
            k.Step();
            Assert.Single(k.FindLogs("SyntheticHost asked Cycle 99: refused: unknown cycle (queued 0 ms)"));
            Assert.Equal(("unknown cycle", false), CreativeMenu.Reply);
        }
        finally
        {
            env.Dispose();
        }
    }
}
