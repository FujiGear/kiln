// SPDX-License-Identifier: MIT
// A game hosting its world whose world the pause menu stopped (Ugano27, 0.2.0-dev.32.16): the creative menu's presses wait
// for the world and run when it resumes, the last press of each control, in order; none is refused for the host, and a
// remote player's caps are what they were. These tests use only what 0.2.0-dev.32.16 had (red there: its inbox capped the
// host at 4 waiting requests, so the menu's own polls filled it and every press after them was refused and lost).
using System.Reflection;
using System.Runtime.Loader;
using Kiln.TestKit;
using Xunit;

namespace Kiln.Rules.Tests;

public sealed class CreativePauseTests
{
    private static readonly EntityId Host = new(7), Remote = new(8);

    private static CreativeRequest Effect(uint id, bool on) => new(CreativeAsk.Effect, Item: id, Count: on ? 1 : 0);

    private static List<CreativeRequest> Drain(CreativeInbox q)
    {
        var list = new List<CreativeRequest>();
        while (q.TryDequeue(out var e)) list.Add(e.Req);
        return list;
    }

    [Fact]
    public void TheHostsRequestsWaitOnePerControl_TheLastPressOfEachInTheOrderOfThoseLastPresses()
    {
        var q = new CreativeInbox();
        CreativeRequest state = new(CreativeAsk.State), mining = Effect(10, false), noFall = Effect(12, false);
        // the menu opened while the world was stopped: its state poll, then a poll every 2 s
        for (var i = 0; i < 5; i++) Assert.True(q.Enqueue(Host, state, true, at: 0));
        Assert.True(q.Enqueue(Host, mining, true, at: 0));
        Assert.True(q.Enqueue(Host, noFall, true, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Time, Value: 12), true, at: 0));
        Assert.True(q.Enqueue(Host, Effect(10, true), true, at: 0));   // mining switched back on: it takes the first one's place
        Assert.True(q.Enqueue(Host, state, true, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Time, Value: 6), true, at: 0));
        Assert.Equal(4, q.Count);
        Assert.Equal([noFall, Effect(10, true), state, new(CreativeAsk.Time, Value: 6)], Drain(q));
    }

    [Fact]
    public void TheHostHasNoRemoteCaps_AndARemotePlayersCapsAreUnchanged()
    {
        var q = new CreativeInbox();
        // every control at once, in the same millisecond: more than 4 waiting and more than the remote rate allows per poll
        var presses = CreativeEffects.All.Select(e => Effect(e.Id, false))
            .Concat([new CreativeRequest(CreativeAsk.Creative, Count: 1), new(CreativeAsk.Flight, Count: 1), new(CreativeAsk.Time, Value: 9),
                     new(CreativeAsk.Cycle, Count: 1), new(CreativeAsk.State), new(CreativeAsk.Catalog, Count: 0), new(CreativeAsk.Found)])
            .ToArray();
        foreach (var r in presses) Assert.True(q.Enqueue(Host, r, true, at: 0), r.ToString());
        // a remote player: 4 waiting, as before
        for (var i = 0; i < 4; i++) Assert.True(q.Enqueue(Remote, new(CreativeAsk.State), false, at: 0));
        Assert.False(q.Enqueue(Remote, new(CreativeAsk.State), false, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Backpack), true, at: 0));  // the host still is not
        Assert.Equal(presses.Length + 1 + 4, q.Count);
        var order = Drain(q);
        var enabledFirst = presses.Where(r => r.Kind == CreativeAsk.Creative).Concat(presses.Where(r => r.Kind != CreativeAsk.Creative));
        Assert.Equal(enabledFirst.Append(new(CreativeAsk.Backpack)).Concat(Enumerable.Repeat(new CreativeRequest(CreativeAsk.State), 4)), order);
        // a remote player's found items twice within 2 s: still refused
        Assert.True(q.Enqueue(Remote, new(CreativeAsk.Found), false, at: 10_000));
        Assert.True(q.TryDequeue(out _));
        Assert.False(q.Enqueue(Remote, new(CreativeAsk.Found), false, at: 11_999));
    }

    [Fact]
    public void ASliderPickKeepsAskingForItsAnswer_WhenTheGamesQuietResyncFollowsIt()
    {
        var q = new CreativeInbox();
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Boost, Count: 1, Value: 20), true, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Boost, Count: 0, Value: 20), true, at: 0));
        Assert.Equal([new CreativeRequest(CreativeAsk.Boost, Count: 1, Value: 20)], Drain(q));
    }

    [Fact]
    public void ARepeatedEnableStillPrecedesThePowersThatNeedIt()
    {
        var q = new CreativeInbox();
        CreativeRequest enable = new(CreativeAsk.Creative, Count: 1), power = Effect(10, false);
        Assert.True(q.Enqueue(Host, enable, true, at: 0));
        Assert.True(q.Enqueue(Host, power, true, at: 1));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.Creative, Count: 0), true, at: 2));
        Assert.True(q.Enqueue(Host, enable, true, at: 3));
        Assert.Equal([enable, power], Drain(q));
    }

    [Fact]
    public void RemoteRateAndGlobalCapsStillApplyEvenWithTheHostsQueuePresent()
    {
        var q = new CreativeInbox();
        Assert.True(q.Enqueue(Host, new(CreativeAsk.State), true, at: 0));
        for (var i = 0; i < 64; i++)
        {
            Assert.True(q.Enqueue(Remote, new(CreativeAsk.State), false, at: 0));
            if (i == 0) Assert.True(q.TryDequeue(out _)); // host
            Assert.True(q.TryDequeue(out _));
        }
        Assert.False(q.Enqueue(Remote, new(CreativeAsk.State), false, at: 999));
        Assert.True(q.Enqueue(Remote, new(CreativeAsk.State), false, at: 1000));
        q.Clear();
        for (uint p = 100; p < 132; p++)
            for (var i = 0; i < 4; i++) Assert.True(q.Enqueue(new(p), new(CreativeAsk.State), false, at: 0));
        Assert.False(q.Enqueue(new(132), new(CreativeAsk.State), false, at: 0));
        Assert.True(q.Enqueue(Host, new(CreativeAsk.State), true, at: 0));
    }

    // ---- a hosted world, paused: the presses run when it steps again ----

    private sealed class Isolated() : AssemblyLoadContext(isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName name) => name.Name!.StartsWith("Kiln.", StringComparison.Ordinal)
            ? LoadFromAssemblyPath(Path.Combine(Path.GetDirectoryName(typeof(CreativePauseTests).Assembly.Location)!, name.Name + ".dll"))
            : null;
    }

    internal static void InIsolation(Type scenario, string name)
    {
        var context = new Isolated();
        try
        {
            context.LoadFromAssemblyPath(typeof(CreativePauseTests).Assembly.Location)
                .GetType(scenario.FullName!)!.GetMethod("Run")!.Invoke(null, [name]);
        }
        catch (TargetInvocationException e) { Assert.Fail("[FAIL] " + e.InnerException!.ToString().ReplaceLineEndings(" ")); }
        finally { context.Unload(); }
    }

    [Fact]
    public void PressesMadeWhileTheHostedWorldIsPausedApplyWhenItResumes() => InIsolation(typeof(CreativePauseScenario), "presses");
}

public static class CreativePauseScenario
{
    public static void Run(string scenario)
    {
        using var k = new KilnHarness();
        var host = k.Players.Join("SyntheticHost", rights: PlayerPermissions.KickBan);
        k.Step();
        // the synthetic hosting-client, native-rule and network tables of the other creative lifecycle tests; no real game
        var environment = typeof(UnlimitedFlightScenario).GetNestedType("Environment", BindingFlags.NonPublic)!;
        using var env = (IDisposable)Activator.CreateInstance(environment, [host.Entity, uint.MaxValue, ClientState.Hosting])!;
        Assert.True(k.Run(() => Creative.Set(host.Entity, true)).Ok);
        k.Step(6);
        Assert.True(CreativeMenu.SupportsEffects);  // the host's own menu has the server half's state
        bool On(string effect) => k.Run(() => Creative.Effects(host.Entity)).Single(e => e.Name == effect).Requested;
        Assert.True(On("mining") && On("invulnerability") && On("stamina"));

        // The world stops (no step from here on). The menu opens: its state and catalogue, a state poll every 2 s; then the
        // player's presses, one switch changed twice.
        CreativeRequest[] asks =
        [
            new(CreativeAsk.State), new(CreativeAsk.Catalog, Count: 0), new(CreativeAsk.State), new(CreativeAsk.State),
            CreativeMenu.EffectRequest("mining", false), new(CreativeAsk.State), CreativeMenu.EffectRequest("invulnerability", false),
            CreativeMenu.EffectRequest("mining", true), CreativeMenu.EffectRequest("stamina", false), new(CreativeAsk.State),
            CreativeMenu.EffectRequest("mining", false),
        ];
        for (var i = 0; i < asks.Length; i++) Assert.True(CreativeNet.Ask(asks[i]), $"ask {i + 1} ({asks[i].Kind}) was refused");
        Assert.True(On("mining") && On("invulnerability") && On("stamina"));  // nothing ran: the world is stopped

        // the player resumes: one step runs them all
        k.Step();
        Assert.False(On("mining"));
        Assert.False(On("invulnerability"));
        Assert.False(On("stamina"));
        k.Step(4);
        Assert.False(On("mining"));
    }
}
