// SPDX-License-Identifier: MIT
// ImpactStartingEvent's cancel told to the Gate's event writer (lane G10, D4) for the mod that made it, however it made it:
// the new ImpactStartingEvent.Cancel(), the base CancelableEvent.Cancel() a mod built before it calls, or the Canceled
// setter (review of G10: the last two were told with no owner, so the Gate never counted them).
using Kiln;
using Xunit;

namespace Kiln.AbilitiesTests;

public sealed unsafe class ImpactStartingGateTests : IDisposable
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

    public ImpactStartingGateTests()
    {
        Backend.Current = new TickBackend();
        Events.Reset();
        GateEvents.Observe = (r, o, v) => _told.Add((r, o, v));
    }

    public void Dispose()
    {
        GateEvents.Observe = null;
        Events.Reset();
        ModContext.CurrentMod = _outer;
        Backend.Current = _backend;
    }

    private static ModContext Mod(string id, ulong owner) =>
        HostAccess.CreateContext(new ModInfo(id, id, "1.0.0", Path.GetTempPath()), owner, Path.GetTempPath());

    private ulong CancelTold(Action<ImpactStartingEvent> handler, ulong owner)
    {
        ModContext.CurrentMod = Mod("canceller" + owner, owner);
        using var sub = Events.On(handler);
        ModContext.CurrentMod = null;
        long record = 0;  // the event's native record (the dispatch's context)
        var ev = Events.Post(new ImpactStartingEvent(default, 7, &record));
        Assert.True(ev.Canceled);
        ev.TellCancel();
        var cancel = Assert.Single(_told, t => t.Ref == GateEvents.StartingCancel);
        _told.Clear();
        return cancel.Owner;
    }

    [Fact]
    public void The_new_Cancel_is_told_for_its_mod() => Assert.Equal(4711ul, CancelTold(e => e.Cancel(), 4711));

    [Fact]
    public void The_base_Cancel_of_a_mod_built_before_it_is_told_for_its_mod() =>
        Assert.Equal(4712ul, CancelTold(e => ((CancelableEvent)e).Cancel(), 4712));

    [Fact]
    public void The_Canceled_setter_is_told_for_its_mod() => Assert.Equal(4713ul, CancelTold(e => e.Canceled = true, 4713));

    [Fact]
    public void A_cancel_taken_back_by_a_later_handler_is_not_told()
    {
        ModContext.CurrentMod = Mod("first", 4714);
        using var a = Events.On<ImpactStartingEvent>(e => e.Cancel(), EventPriority.High);
        ModContext.CurrentMod = Mod("second", 4715);
        using var b = Events.On<ImpactStartingEvent>(e => e.Canceled = false, EventPriority.Low, receiveCanceled: true);
        ModContext.CurrentMod = null;
        long record = 0;
        var ev = Events.Post(new ImpactStartingEvent(default, 7, &record));
        ev.TellCancel();
        Assert.False(ev.Canceled);
        Assert.DoesNotContain(_told, t => t.Ref == GateEvents.StartingCancel);
    }
}
