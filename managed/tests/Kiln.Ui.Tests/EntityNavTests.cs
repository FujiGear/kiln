// SPDX-License-Identifier: MIT
// Ui.OpenEntityScreenSession (0.2.0-dev.32.16, kiln#181) over a fake kiln.ui.entityscreens v3 table: the layouts, the
// availability guard, the argument checks before kiln-core is asked, the session's begin and its open through nav_switch,
// Kiln's own bounds as results, the events (shown, a pick, the end) raised as the mod, a switch to another survivor and
// to a station in the same session, new entries, the end by the mod, unload, the labels in the game's new language.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Xunit;
using Kiln;
using FakeUi = Kiln.FakeUi;

namespace EntityNavTestSuite;

/// <summary>The fake kiln.ui.entityscreens v3 table: sessions, sets, switches and ends recorded; events and done() called
/// by the test as kiln-core's UI tick would.</summary>
internal static unsafe class FakeEntityNav
{
    public static UiEntityScreens.Table* Table;
    public static uint Version = 3;
    public static int BeginRc, SetRc, SwitchRc, EndRc;
    public static uint Available = 1, Open;
    public static string Reason = "";
    public static ulong NextSession = 40, NextRequest = 90;
    public static readonly List<(ulong Owner, uint Target, uint Screen, string[] Labels, uint Selected, nint Events, nint User, ulong Id)> Begins = [];
    public static readonly List<(ulong Owner, ulong Session, string[] Labels, uint Selected)> Sets = [];
    public static readonly List<(ulong Owner, ulong Session, uint Target, uint Screen, ulong Id, nint Done, nint User)> Switches = [];
    public static readonly List<(ulong Owner, ulong Session)> Ends = [];
    public static readonly List<(ulong Owner, ulong Id)> Cancels = [];

    public static void Install()
    {
        Table = (UiEntityScreens.Table*)NativeMemory.AllocZeroed((nuint)sizeof(UiEntityScreens.Table));
        *Table = new()
        {
            Header = new() { Size = (uint)sizeof(UiEntityScreens.Table), Version = Version }, GetStatus = &Status, Request = &Request,
            Cancel = &Cancel, Link = &Link, Answer = &Answer, NavStatus = &NavStatus, NavBegin = &NavBegin, NavSet = &NavSet,
            NavSwitch = &NavSwitch, NavEnd = &NavEnd,
        };
        FakeUi.FakeUiTable.Other[UiEntityScreens.Service] = (nint)Table;
    }

    public static void Reset()
    {
        (Version, BeginRc, SetRc, SwitchRc, EndRc, Available, Open, Reason, NextSession, NextRequest) = (3, 0, 0, 0, 0, 1, 0, "", 40, 90);
        Begins.Clear();
        Sets.Clear();
        Switches.Clear();
        Ends.Clear();
        Cancels.Clear();
    }

    public static void Free()
    {
        FakeUi.FakeUiTable.Other.Remove(UiEntityScreens.Service);
        NativeMemory.Free(Table);
        Table = null;
    }

    private static string[] Labels(UiEntityNav.NativeNav* nav)
    {
        var labels = new string[nav->Count];
        for (var i = 0; i < labels.Length; i++) labels[i] = Marshal.PtrToStringUTF8((nint)nav->Labels[i]) ?? "<null>";
        return labels;
    }

    private static void Put(byte* to, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        var n = Math.Min(bytes.Length, UiEntityScreens.ReasonBytes - 1);
        for (var i = 0; i < n; i++) to[i] = bytes[i];
        to[n] = 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(UiEntityScreens.NativeStatus* s)
    {
        (s->Available, s->Screens, s->Pending) = (1, (1u << 1) | (1u << 2), 0);
        s->Reason[0] = 0;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Request(ulong owner, uint target, uint screen, delegate* unmanaged[Cdecl]<UiEntityScreens.Result*, void*, void> done,
        void* user, ulong* id)
    {
        *id = ++NextRequest;
        Switches.Add((owner, 0, target, screen, *id, (nint)done, (nint)user));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Cancel(ulong owner, ulong id)
    {
        Cancels.Add((owner, id));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Link(delegate* unmanaged[Cdecl]<ulong, uint, uint, void*, uint> ask, void* user) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Answer(ulong id, uint why, byte* reason) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NavStatus(UiEntityNav.NativeStatus* s)
    {
        if (s->Size < sizeof(UiEntityNav.NativeStatus)) return UiEntityScreens.InvalidArgument;
        (s->Available, s->Screens, s->Open) = (Available, Available != 0 ? (1u << 1) | (1u << 2) : 0, Open);
        Put(s->Reason, Available != 0 ? "" : Reason);
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NavBegin(ulong owner, uint target, uint screen, UiEntityNav.NativeNav* nav,
        delegate* unmanaged[Cdecl]<UiEntityNav.NativeEvent*, void*, void> events, void* user, ulong* session)
    {
        *session = 0;
        if (nav->Size != sizeof(UiEntityNav.NativeNav)) return UiEntityScreens.InvalidArgument;
        if (BeginRc != 0) return BeginRc;
        if (Available == 0) return UiEntityScreens.ErrUnavailable;
        *session = ++NextSession;
        Begins.Add((owner, target, screen, Labels(nav), nav->Selected, (nint)events, (nint)user, *session));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NavSet(ulong owner, ulong session, UiEntityNav.NativeNav* nav)
    {
        if (SetRc != 0) return SetRc;
        Sets.Add((owner, session, Labels(nav), nav->Selected));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NavSwitch(ulong owner, ulong session, uint target, uint screen,
        delegate* unmanaged[Cdecl]<UiEntityScreens.Result*, void*, void> done, void* user, ulong* id)
    {
        *id = 0;
        if (SwitchRc != 0) return SwitchRc;
        *id = ++NextRequest;
        Switches.Add((owner, session, target, screen, *id, (nint)done, (nint)user));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NavEnd(ulong owner, ulong session)
    {
        Ends.Add((owner, session));
        return EndRc;
    }

    /// <summary>kiln-core's done() for a switch (the last by default).</summary>
    public static void Done(uint status, uint why = 0, string reason = "", int index = -1)
    {
        var r = Switches[index < 0 ? Switches.Count - 1 : index];
        UiEntityScreens.Result result = default;
        (result.Size, result.Status, result.Id, result.Target, result.Screen, result.Why) =
            ((uint)sizeof(UiEntityScreens.Result), status, r.Id, r.Target, r.Screen, why);
        Put(result.Reason, reason);
        ((delegate* unmanaged[Cdecl]<UiEntityScreens.Result*, void*, void>)r.Done)(&result, (void*)r.User);
    }

    /// <summary>kiln-core's event of the session begun last (or <paramref name="index"/>).</summary>
    public static void Event(uint kind, uint target, uint screen, uint selected = 0, uint why = 0, string reason = "", int index = -1)
    {
        var b = Begins[index < 0 ? Begins.Count - 1 : index];
        UiEntityNav.NativeEvent e = default;
        (e.Size, e.Kind, e.Session, e.Target, e.Screen, e.Selected, e.Why) =
            ((uint)sizeof(UiEntityNav.NativeEvent), kind, b.Id, target, screen, selected, why);
        Put(e.Reason, reason);
        ((delegate* unmanaged[Cdecl]<UiEntityNav.NativeEvent*, void*, void>)b.Events)(&e, (void*)b.User);
    }
}

[Collection(FakeUi.UiSerial.Name)]
public sealed class EntityNavTests : IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private static CancellationToken Ct => TestContext.Current.CancellationToken;
    private static readonly EntityId Npc = new(500), Npc2 = new(501), Station = new(600);

    public EntityNavTests()
    {
        FakeUi.FakeUiTable.Install();
        Backend.Current = new FakeUi.FakeUiTable.Backend();
        UiNative.ResetForTests();
        FakeEntityNav.Reset();
        FakeEntityNav.Install();
        UiEntityScreens.ResetForTests();
        UiEntityNav.ResetForTests();
        UiKeyDispatch.ResetForTests();
    }

    public void Dispose()
    {
        UiEntityNav.ResetForTests();
        UiEntityScreens.ResetForTests();
        UiKeyDispatch.ResetForTests();
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeEntityNav.Free();
        FakeUi.FakeUiTable.Free();
    }

    private static ModContext Mod(string id, ulong owner) =>
        HostAccess.CreateContext(new ModInfo(id, id, "1.0.0", Path.GetTempPath()), owner, Path.GetTempPath());

    private static T As<T>(ModContext mod, Func<T> f)
    {
        var previous = HostAccess.Current;
        HostAccess.Current = mod;
        try { return f(); }
        finally { HostAccess.Current = previous; }
    }

    private static EntityScreenNavEntry[] Survivors(int n, string prefix = "Survivor ") =>
        Enumerable.Range(1, n).Select(i => new EntityScreenNavEntry($"{prefix}{i}")).ToArray();

    private static async Task<EntityScreenSession> OpenAsync(ModContext mod, int n = 10, int selected = 0)
    {
        var task = As(mod, () => Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(n), selected, Ct));
        FakeEntityNav.Done(UiEntityScreens.Opened);
        UiKeyDispatch.Drain();
        var r = await task;
        Assert.True(r.Ok, r.Reason);
        return r.Session!;
    }

    [Fact]
    public void AbiLayoutsMatchTheNativeHeader()
    {
        Assert.Equal((208, 24, 224, 88), (Unsafe.SizeOf<UiEntityNav.NativeStatus>(), Unsafe.SizeOf<UiEntityNav.NativeNav>(),
            Unsafe.SizeOf<UiEntityNav.NativeEvent>(), Unsafe.SizeOf<UiEntityScreens.Table>()));
        Assert.Equal((48, 56, 64, 72, 80, 48), (Marshal.OffsetOf<UiEntityScreens.Table>(nameof(UiEntityScreens.Table.NavStatus)).ToInt32(),
            Marshal.OffsetOf<UiEntityScreens.Table>(nameof(UiEntityScreens.Table.NavBegin)).ToInt32(),
            Marshal.OffsetOf<UiEntityScreens.Table>(nameof(UiEntityScreens.Table.NavSet)).ToInt32(),
            Marshal.OffsetOf<UiEntityScreens.Table>(nameof(UiEntityScreens.Table.NavSwitch)).ToInt32(),
            Marshal.OffsetOf<UiEntityScreens.Table>(nameof(UiEntityScreens.Table.NavEnd)).ToInt32(), UiEntityScreens.V2Size));
        Assert.Equal((12, 16), (Marshal.OffsetOf<UiEntityNav.NativeStatus>(nameof(UiEntityNav.NativeStatus.Open)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeStatus>(nameof(UiEntityNav.NativeStatus.Reason)).ToInt32()));
        Assert.Equal((8, 16), (Marshal.OffsetOf<UiEntityNav.NativeNav>(nameof(UiEntityNav.NativeNav.Selected)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeNav>(nameof(UiEntityNav.NativeNav.Labels)).ToInt32()));
        Assert.Equal((8, 16, 20, 24, 28, 32), (Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Session)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Target)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Screen)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Selected)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Why)).ToInt32(),
            Marshal.OffsetOf<UiEntityNav.NativeEvent>(nameof(UiEntityNav.NativeEvent.Reason)).ToInt32()));
        // the header's numbers: KILN_UI_ENTITY_NAV_END_* and the bounds
        Assert.Equal(new[] { 0, 1, 2, 3, 4, 5, 6 }, Enum.GetValues<EntityScreenNavEnd>().Select(v => (int)v));
        Assert.Equal((10, 128, 120), (UiEntityNav.MaxEntries, UiEntityNav.LabelBytes, UiEntityNav.WaitFrames));
    }

    [Fact]
    public void TheGuardIsKilnCoresAnswer()
    {
        Assert.True(Ui.EntityScreenNavAvailable);
        Assert.Equal("", Ui.EntityScreenNavUnavailableReason);
        FakeEntityNav.Available = 0;
        FakeEntityNav.Reason = "an entity screen's navigation bar is not measured on this game build";
        Assert.False(Ui.EntityScreenNavAvailable);
        Assert.Equal(FakeEntityNav.Reason, Ui.EntityScreenNavUnavailableReason);
        var e = Assert.Throws<KilnUnavailableException>(() =>
        {
            _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct);
        });
        Assert.Equal(Ui.EntityScreenNavCapability, e.Capability);
    }

    [Fact]
    public unsafe void AnOlderKilnCoreHasNoSessions()
    {
        FakeEntityNav.Free();
        FakeEntityNav.Version = 2;
        FakeEntityNav.Install();
        UiEntityScreens.ResetForTests();
        Assert.False(Ui.EntityScreenNavAvailable);
        Assert.Equal(UiEntityNav.NoService, Ui.EntityScreenNavUnavailableReason);
        Assert.Throws<KilnUnavailableException>(() =>
        {
            _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct);
        });
        Assert.True(UiEntityScreens.T2 != null);  // v2 still serves Ui.OpenEntityScreen
        Assert.Empty(FakeEntityNav.Begins);
    }

    [Fact]
    public void ArgumentsAreCheckedBeforeKilnIsAsked()
    {
        var three = Survivors(3);
        Assert.Throws<ArgumentException>(() => { _ = Ui.OpenEntityScreenSession(EntityId.None, EntityScreenKind.NpcCrafting, three, 0, Ct); });
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.StorageChest, three, 0, Ct); });
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = Ui.OpenEntityScreenSession(Npc, (EntityScreenKind)9, three, 0, Ct); });
        Assert.Throws<ArgumentNullException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, null!, 0, Ct); });
        Assert.Throws<ArgumentNullException>(() =>
        {
            _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, [three[0], null!], 0, Ct);
        });
        Assert.Throws<ArgumentException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, [], 0, Ct); });
        Assert.Throws<ArgumentException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(UiEntityNav.MaxEntries + 1), 0, Ct); });
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, three, 3, Ct); });
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, three, -1, Ct); });
        foreach (var bad in new UiText[] { "", new string('x', 129), "a\0b", UiText.Of(("en", "Ok"), ("de", "")) })
            Assert.Throws<ArgumentException>(() =>
            {
                _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, [new EntityScreenNavEntry(bad)], 0, Ct);
            });
        var twice = Assert.Throws<ArgumentException>(() =>
        {
            _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting,
                [new EntityScreenNavEntry("Anna"), new EntityScreenNavEntry("Anna")], 0, Ct);
        });
        Assert.Contains("Anna", twice.Message);
        Assert.Throws<ArgumentNullException>(() => new EntityScreenNavEntry(null!));
        Assert.Empty(FakeEntityNav.Begins);
        Assert.Empty(FakeEntityNav.Switches);
        // the longest label is taken
        Assert.Null(UiEntityNav.LabelProblem(new string('y', 128)));
        Assert.Equal("Wing", new EntityScreenNavEntry("Wing").DisplayName);
    }

    [Fact]
    public async Task ASessionBeginsThenOpensItsScreenThroughIt()
    {
        var mod = Mod("warehouse", 321);
        try
        {
            var task = As(mod, () => Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(10), 2, Ct));
            var b = FakeEntityNav.Begins.Single();
            Assert.Equal((321ul, 500u, 1u, 2u), (b.Owner, b.Target, b.Screen, b.Selected));
            Assert.Equal(Enumerable.Range(1, 10).Select(i => $"Survivor {i}"), b.Labels);
            var s = FakeEntityNav.Switches.Single();
            Assert.Equal((321ul, b.Id, 500u, 1u), (s.Owner, s.Session, s.Target, s.Screen));
            Assert.False(task.IsCompleted);
            FakeEntityNav.Event(UiEntityNav.Shown, 500, 1, 2);  // kiln-core: the screen came up
            FakeEntityNav.Done(UiEntityScreens.Opened);
            UiKeyDispatch.Drain();
            var r = await task;
            Assert.True(r.Ok && r.Open.Opened);
            Assert.Null(r.Reason);
            Assert.IsAssignableFrom<IKilnResult>(r);
            var session = r.Session!;
            Assert.Equal((Npc, EntityScreenKind.NpcCrafting, 2, true, true, EntityScreenNavEnd.None),
                (session.Target, session.Screen, session.Selected, session.IsOpen, session.IsShown, session.EndReason));
            Assert.Equal(10, session.Entries.Count);
            Assert.Equal("navigation session over NpcCrafting of " + Npc, session.DisplayName);
            Assert.Equal(1, UiEntityNav.Count);
            Assert.Empty(FakeEntityNav.Ends);
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task AScreenThatDoesNotOpenLeavesNoSession()
    {
        var task = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct);
        var id = FakeEntityNav.Begins.Single().Id;
        FakeEntityNav.Done(UiEntityScreens.NotOpened, 5, "the entity is not in this client's world");
        UiKeyDispatch.Drain();
        var r = await task;
        Assert.False(r.Ok);
        Assert.Null(r.Session);
        Assert.Equal(EntityScreenRefusal.TargetGone, r.Open.Refusal);
        Assert.Equal("the entity is not in this client's world", r.Reason);
        Assert.Equal(id, FakeEntityNav.Ends.Single().Session);  // kiln-core's session ended too
        Assert.Equal(0, UiEntityNav.Count);
        FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 4, "the mod ended the session");  // ignored
    }

    [Fact]
    public async Task KilnsOwnBoundsAreResults()
    {
        FakeEntityNav.BeginRc = UiEntityScreens.BufferTooSmall;
        FakeEntityNav.Open = 1;
        var busy = await Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct);
        Assert.Equal((false, EntityScreenRefusal.Busy), (busy.Ok, busy.Open.Refusal));
        Assert.Contains("another navigation session is open", busy.Reason);
        FakeEntityNav.Open = 0;
        var budget = await Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct);
        Assert.Contains("text budget", budget.Reason);
        Assert.Empty(FakeEntityNav.Switches);
        FakeEntityNav.BeginRc = UiEntityScreens.ErrUnavailable;
        Assert.Throws<KilnUnavailableException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct); });
        FakeEntityNav.BeginRc = UiEntityScreens.Revoked;
        Assert.Throws<InvalidOperationException>(() => { _ = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, Ct); });
        Assert.Equal(0, UiEntityNav.Count);
    }

    [Fact]
    public async Task EventsComeAsTheModAndEndedIsTheLast()
    {
        var mod = Mod("events", 77);
        try
        {
            var session = await OpenAsync(mod);
            List<string> seen = [];
            session.SelectionChanged += s => seen.Add($"pick {s.Selected} by {ModContext.CurrentMod?.Info.Id}");
            session.Ended += s => seen.Add($"end {s.EndReason}");
            FakeEntityNav.Event(UiEntityNav.Selected, 500, 1, 4);
            Assert.Equal(4, session.Selected);
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 4, 1, "the screen closed");
            FakeEntityNav.Event(UiEntityNav.Selected, 500, 1, 5);  // after the end: ignored
            Assert.Equal(["pick 4 by events", "end Closed"], seen);
            Assert.Equal((false, EntityScreenNavEnd.Closed, "the screen closed", 4),
                (session.IsOpen, session.EndReason, session.EndMessage, session.Selected));
            Assert.Throws<InvalidOperationException>(() => { _ = session.SwitchTo(Npc2, EntityScreenKind.NpcCrafting, Ct); });
            Assert.Throws<InvalidOperationException>(() => session.SetEntries(Survivors(2)));
            Assert.Equal(0, UiEntityNav.Count);
            // a handler that throws is logged, the others still run
            var other = await OpenAsync(mod);
            var ran = 0;
            other.SelectionChanged += _ => throw new InvalidOperationException("a mod's handler bug");
            other.SelectionChanged += _ => ran++;
            FakeEntityNav.Event(UiEntityNav.Selected, 500, 1, 1);
            Assert.Equal(1, ran);
            // every native end reason maps; one a newer kiln-core adds reads as Closed
            Assert.Equal(new[] { EntityScreenNavEnd.Closed, EntityScreenNavEnd.NotShown, EntityScreenNavEnd.WorldChanged,
                EntityScreenNavEnd.ByMod, EntityScreenNavEnd.Unavailable, EntityScreenNavEnd.Failed, EntityScreenNavEnd.Closed },
                new uint[] { 1, 2, 3, 4, 5, 6, 42 }.Select(UiEntityNav.EndOf));
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task ASwitchKeepsTheSession()
    {
        var mod = Mod("switch", 88);
        try
        {
            var session = await OpenAsync(mod);
            var sessionId = FakeEntityNav.Begins.Single().Id;
            Task<EntityScreenOpenResult>? to2 = null;
            session.SelectionChanged += s => to2 = s.SwitchTo(Npc2, EntityScreenKind.NpcCrafting, Ct);  // from the event
            FakeEntityNav.Event(UiEntityNav.Selected, 500, 1, 1);
            Assert.NotNull(to2);
            var sw = FakeEntityNav.Switches[^1];
            Assert.Equal((88ul, sessionId, 501u, 1u), (sw.Owner, sw.Session, sw.Target, sw.Screen));
            FakeEntityNav.Done(UiEntityScreens.Opened);
            UiKeyDispatch.Drain();
            Assert.True((await to2!).Opened);
            FakeEntityNav.Event(UiEntityNav.Selected, 501, 1, 2);
            Assert.Equal((Npc2, EntityScreenKind.NpcCrafting, 2, true), (session.Target, session.Screen, session.Selected, session.IsOpen));
            // to a station's screen
            var toStation = session.SwitchTo(Station, EntityScreenKind.StationCrafting, Ct);
            Assert.Equal((600u, 2u, sessionId), (FakeEntityNav.Switches[^1].Target, FakeEntityNav.Switches[^1].Screen, FakeEntityNav.Switches[^1].Session));
            FakeEntityNav.Done(UiEntityScreens.Opened);
            UiKeyDispatch.Drain();
            Assert.True((await toStation).Opened);
            Assert.Throws<ArgumentOutOfRangeException>(() => { _ = session.SwitchTo(Station, EntityScreenKind.Factory, Ct); });
            FakeEntityNav.SwitchRc = UiEntityScreens.NotFound;  // ended in kiln-core meanwhile
            Assert.Throws<InvalidOperationException>(() => { _ = session.SwitchTo(Npc, EntityScreenKind.NpcCrafting, Ct); });
            Assert.Empty(FakeEntityNav.Ends);
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task BackDuringQueuedSwitchKeepsTheNativeEndEvenWhenTheModEndsMeanwhile()
    {
        var mod = Mod("back-race", 89);
        try
        {
            var session = await OpenAsync(mod);
            var ends = 0;
            session.Ended += _ => ends++;
            var switching = session.SwitchTo(Npc2, EntityScreenKind.NpcCrafting, Ct);
            FakeEntityNav.EndRc = UiEntityScreens.NotFound;  // native closed already, its UI-tick event still pending
            session.End();
            FakeEntityNav.Done(UiEntityScreens.NotOpened, 7, "the navigation session's screen closed");
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 1, "the screen closed");
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 1, "the screen closed");
            UiKeyDispatch.Drain();
            var result = await switching;
            Assert.Equal((false, EntityScreenRefusal.Replaced), (result.Opened, result.Refusal));
            Assert.Contains("closed", result.Reason);
            Assert.Equal((1, EntityScreenNavEnd.Closed, false), (ends, session.EndReason, session.IsOpen));
            Assert.Equal(0, UiEntityNav.Count);
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task NewEntriesAndTheGamesLanguage()
    {
        var mod = Mod("entries", 99);
        try
        {
            var session = await OpenAsync(mod, 3);
            var wings = new[]
            {
                new EntityScreenNavEntry(UiText.Of(("en", "North"), ("de", "Nord"))),
                new EntityScreenNavEntry(UiText.Of(("en", "South"), ("de", "Süd"))),
            };
            session.SetEntries(wings, 1);
            var set = FakeEntityNav.Sets.Single();
            Assert.Equal((99ul, FakeEntityNav.Begins.Single().Id, 1u), (set.Owner, set.Session, set.Selected));
            Assert.Equal(["North", "South"], set.Labels);
            Assert.Equal((2, 1), (session.Entries.Count, session.Selected));
            UiEntityNav.LanguageChanged("de-de");
            Assert.Equal(["Nord", "Süd"], FakeEntityNav.Sets[^1].Labels);
            Assert.Equal(1u, FakeEntityNav.Sets[^1].Selected);
            // two labels the same in the new language: kept as they were
            session.SetEntries([new EntityScreenNavEntry(UiText.Of(("en", "A"), ("de", "X"))),
                new EntityScreenNavEntry(UiText.Of(("en", "B"), ("de", "X")))]);
            var sets = FakeEntityNav.Sets.Count;
            UiEntityNav.LanguageChanged("de-de");
            Assert.Equal(sets, FakeEntityNav.Sets.Count);
            FakeEntityNav.SetRc = UiEntityScreens.BufferTooSmall;
            Assert.Throws<InvalidOperationException>(() => session.SetEntries(Survivors(2)));
            FakeEntityNav.SetRc = UiEntityScreens.NotFound;
            Assert.Throws<InvalidOperationException>(() => session.SetEntries(Survivors(2)));
            Assert.Throws<ArgumentOutOfRangeException>(() => session.SetEntries(Survivors(2), 2));
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task EndByTheModAndUnload()
    {
        var mod = Mod("ending", 55);
        try
        {
            var session = await OpenAsync(mod);
            var ended = 0;
            session.Ended += _ => ended++;
            session.End();
            Assert.False(session.IsOpen);
            Assert.Equal(EntityScreenNavEnd.None, session.EndReason);  // kiln-core's ENDED comes after the next UI frame
            session.Dispose();  // nothing more
            Assert.Single(FakeEntityNav.Ends);
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 4, "the mod ended the session");
            Assert.Equal((1, EntityScreenNavEnd.ByMod), (ended, session.EndReason));
            // native ended first: its pending event, not the mod's end, supplies the reason
            var gone = await OpenAsync(mod);
            FakeEntityNav.EndRc = UiEntityScreens.NotFound;
            gone.End();
            Assert.Equal(EntityScreenNavEnd.None, gone.EndReason);
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 1, "the screen closed");
            Assert.Equal(EntityScreenNavEnd.Closed, gone.EndReason);
            FakeEntityNav.EndRc = 0;
            // unload: kiln-core's session ends, no event runs for the unloading mod
            var last = await OpenAsync(mod);
            var lastEnded = 0;
            last.Ended += _ => lastEnded++;
            var ends = FakeEntityNav.Ends.Count;
            mod.Retire();
            Assert.Equal(ends + 1, FakeEntityNav.Ends.Count);
            Assert.Equal((false, EntityScreenNavEnd.ByMod, "the mod unloaded"), (last.IsOpen, last.EndReason, last.EndMessage));
            FakeEntityNav.Event(UiEntityNav.Ended, 500, 1, 0, 4, "the mod ended the session");
            Assert.Equal(0, lastEnded);
            Assert.Equal(0, UiEntityNav.Count);
        }
        finally { mod.Retire(); }
    }

    [Fact]
    public async Task CancellationBeforeTheScreenShowedEndsTheSession()
    {
        using var cts = new CancellationTokenSource();
        var task = Ui.OpenEntityScreenSession(Npc, EntityScreenKind.NpcCrafting, Survivors(3), 0, cts.Token);
        var id = FakeEntityNav.Begins.Single().Id;
        await cts.CancelAsync();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => task);
        Assert.Equal(id, FakeEntityNav.Ends.Single().Session);
        Assert.Single(FakeEntityNav.Cancels);
        Assert.Equal(0, UiEntityNav.Count);
    }
}
