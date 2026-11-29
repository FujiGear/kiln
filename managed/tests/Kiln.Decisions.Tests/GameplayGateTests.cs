// SPDX-License-Identifier: MIT
// Kiln.Gameplay's decisions on the Gate (lane G9, owner decision D4; review of G9): Kiln.Gameplay subscribes to
// kiln.gameplay once with owner 0, so the native dispatch counted a mod's cancel of a gameplay event for nobody. The cancel
// is now told to kiln.gate's event_write (event:Gameplay[event].<kind>) for the mod whose handler made it, from inside
// kiln.gameplay's dispatch: the new Cancel(), the base CancelableEvent.Cancel() and the Canceled setter alike.
using Kiln;
using Xunit;
using N = Kiln.GameplayNative;

namespace Kiln.DecisionsTests;

public sealed unsafe class GameplayGateTests : IDisposable
{
    private readonly ModContext? _outer = ModContext.CurrentMod;
    private readonly IKilnBackend _backend = Backend.Current;
    private readonly List<(string Ref, ulong Owner, double Value)> _told = [];

    private sealed class TickBackend : IKilnBackend  // this thread is the tick thread; no native service
    {
        public string Version => "0.0.0";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) { }
        public nint Service(string name, uint minVersion) => 0;
    }

    public GameplayGateTests()
    {
        Backend.Current = new TickBackend();
        Events.Reset();
        GameplayGate.Observe = (r, o, v) => _told.Add((r, o, v));
    }

    public void Dispose()
    {
        GameplayGate.Observe = null;
        Events.Reset();
        ModContext.CurrentMod = _outer;
        Backend.Current = _backend;
    }

    private static ModContext Mod(string id, ulong owner) =>
        HostAccess.CreateContext(new ModInfo(id, id, "1.0.0", Path.GetTempPath()), owner, Path.GetTempPath());

    private static N.Event Native(uint kind) =>
        new() { Size = (uint)sizeof(N.Event), Kind = kind, Flags = N.FCancelable, Actor = 7, Target = 9, Id = 3, Amount = 1 };

    [Fact]
    public void A_mods_cancel_of_a_craft_is_counted_for_that_mod()
    {
        ModContext.CurrentMod = Mod("no-crafting", 4801);
        using var sub = Events.On<CraftEvent>(e => e.Cancel());
        ModContext.CurrentMod = null;
        var e = Native(N.Craft);
        Assert.Equal(N.Cancel, Gameplay.Dispatch(&e));
        var told = Assert.Single(_told);
        Assert.Equal(("event:Gameplay[event].craft", 4801ul, 1.0), told);
    }

    [Fact]
    public void The_Canceled_setter_of_a_loot_is_counted_for_its_mod()
    {
        ModContext.CurrentMod = Mod("locked-chests", 4802);
        using var sub = Events.On<LootEvent>(e => e.Canceled = true);
        ModContext.CurrentMod = null;
        var e = Native(N.Loot);
        Assert.Equal(N.Cancel, Gameplay.Dispatch(&e));
        Assert.Equal(("event:Gameplay[event].loot", 4802ul, 1.0), Assert.Single(_told));
    }

    // review of INT3a: 31.33's protection events (Kilnwarden's deck-out) are gameplay decisions like the others: a mod's
    // cancel of an item transfer, a container action or a Flame Altar action is counted for that mod (it was counted for
    // nobody). Told as Gameplay's Verdict tells it (its subscriptions need kiln.gameplay.protect's rows, which this test has not)
    [Fact]
    public void A_mods_cancel_of_31_33s_protection_events_is_counted_for_that_mod()
    {
        var events = new (uint Kind, CancelableEvent Event, string Field)[]
        {
            (N.Transfer, new ContainerTransferEvent(), "transfer"),
            (N.ContainerOp, new ContainerActionEvent(), "containerOp"),
            (N.Altar, new AltarActionEvent(), "altar"),
        };
        foreach (var (kind, ev, _) in events)
        {
            var e = Native(kind);
            ev.Canceled = true;
            ev.CanceledByOwner = 4806;  // the dispatcher's: the mod whose handler canceled it
            GameplayGate.Canceled(&e, ev);
        }
        Assert.Equal([.. events.Select(x => ("event:Gameplay[event]." + x.Field, 4806ul, 1.0))], _told);
    }

    [Fact]
    public void An_event_no_handler_changed_is_not_counted()
    {
        ModContext.CurrentMod = Mod("watcher", 4803);
        using var sub = Events.On<CraftEvent>(_ => { });
        ModContext.CurrentMod = null;
        var e = Native(N.Craft);
        Assert.Equal(N.Keep, Gameplay.Dispatch(&e));
        Assert.Empty(_told);
    }

    [Fact]
    public void A_cancel_a_later_handler_takes_back_is_not_counted()
    {
        ModContext.CurrentMod = Mod("first", 4804);
        using var a = Events.On<CraftEvent>(e => e.Cancel(), EventPriority.High);
        ModContext.CurrentMod = Mod("second", 4805);
        using var b = Events.On<CraftEvent>(e => e.Canceled = false, EventPriority.Low, receiveCanceled: true);
        ModContext.CurrentMod = null;
        var e = Native(N.Craft);
        Assert.Equal(N.Keep, Gameplay.Dispatch(&e));
        Assert.Empty(_told);
    }
}
