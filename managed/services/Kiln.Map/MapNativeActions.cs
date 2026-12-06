// SPDX-License-Identifier: MIT
// The native action registry shares Kiln.Map's authenticated server entry point, not a second request protocol.
using System.Collections.Concurrent;
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
namespace Kiln;

internal sealed record NativeMapAction(ulong Owner, string Mod, string Id, string DisplayName, uint HoldMs);
internal static unsafe class MapNativeActions
{
    [StructLayout(LayoutKind.Sequential)]
    internal struct Str { public byte* Ptr; public nuint Len; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Declaration { public uint Size, HoldMs; public ulong Owner; public Str Mod, Id, DisplayName; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Request { public uint Size, Player; public ulong Account; public double X, Z; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public nint Set, Remove;
        public delegate* unmanaged[Cdecl]<delegate* unmanaged[Cdecl]<Declaration*, void*, void>, void*, ulong*, int> Visit;
        public delegate* unmanaged[Cdecl]<ulong, Str, Request*, int> Dispatch;
    }
    internal static Func<(ulong Revision, IReadOnlyList<NativeMapAction> Actions)>? SnapshotOverride;
    internal static Func<NativeMapAction, MapSender, double, double, int>? DispatchOverride;
    private static Table* T => Services.Get<Table>("kiln.map.actions", 1);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Visit(Declaration* d, void* user)
    {
        // No managed exception crosses the C ABI. A failed copy invalidates the whole snapshot.
        var state = (CopyState)GCHandle.FromIntPtr((nint)user).Target!;
        try
        {
            if (d == null || d->Size < sizeof(Declaration)) { state.Failed = true; return; }
            static string Text(Str s) => s.Len == 0 ? "" : Encoding.UTF8.GetString(s.Ptr, checked((int)s.Len));
            state.Actions.Add(new(d->Owner, $"native-map:{d->Owner:x}", Text(d->Id), Text(d->DisplayName), d->HoldMs));
        }
        catch { state.Failed = true; }
    }
    private sealed class CopyState { public readonly List<NativeMapAction> Actions = []; public bool Failed; }
    internal static (ulong Revision, IReadOnlyList<NativeMapAction> Actions) Snapshot()
    {
        if (SnapshotOverride is { } o) return o();
        var t = T;
        if (t == null || t->Visit == null) return (0, []);
        var state = new CopyState();
        var handle = GCHandle.Alloc(state);
        try
        {
            ulong rev = 0;
            return t->Visit(&Visit, (void*)GCHandle.ToIntPtr(handle), &rev) == 0 && !state.Failed ? (rev, state.Actions) : (0, []);
        }
        finally { handle.Free(); }
    }
    [StructLayout(LayoutKind.Explicit, Size = 200)]
    private struct UiStatus { [FieldOffset(0)] public uint Size; [FieldOffset(9)] public byte Capturing; }
    [StructLayout(LayoutKind.Sequential)]
    private struct UiPrefix { public ServiceHeader Header; public delegate* unmanaged[Cdecl]<UiStatus*, int> Status; }
    internal static bool Captured()
    {
        var t = Services.Get<UiPrefix>("kiln.ui", 1);
        UiStatus s = new() { Size = (uint)sizeof(UiStatus) };
        return t != null && t->Status != null && t->Status(&s) == 0 && s.Capturing != 0;
    }
    internal static MapActionResult? Serve(MapActionWire w, MapSender from)
    {
        var (_, actions) = Snapshot();
        var a = actions.FirstOrDefault(a => a.Mod == w.Mod && a.Id == w.Action);
        if (a is null) return null;
        if (!double.IsFinite(w.X) || !double.IsFinite(w.Z)) return MapActionResult.Refuse("the map position is not finite");
        int rc;
        if (DispatchOverride is { } dispatch) rc = dispatch(a, from, w.X, w.Z);
        else
        {
            var t = T;
            if (t == null || t->Dispatch == null) return MapActionResult.Fail("native map actions are unavailable");
            var id = Encoding.UTF8.GetBytes(a.Id);
            Request r = new() { Size = (uint)sizeof(Request), Player = from.Player.Value, Account = from.AccountId, X = w.X, Z = w.Z };
            fixed (byte* p = id) rc = t->Dispatch(a.Owner, new Str { Ptr = p, Len = (nuint)id.Length }, &r);
        }
        return rc == 0 ? MapActionResult.Done() : MapActionResult.Fail($"native map action refused ({rc})");
    }
}

// One declaration per message, with ordered revision assembly; an empty final message clears the list. There is no
// declaration-count limit. Labels are presentation only and cut to the wire's 512-byte field, never callback ids.
internal sealed record NativeMapActionsWire(ulong Revision, uint Index, bool Last, string Mod, string Id, string Label, uint HoldMs)
{
    internal void Encode(NetWriter w) => w.UInt64(Revision).UInt32(Index).Bool(Last).String(Mod).String(Id).String(Label).UInt32(HoldMs);
    internal static NativeMapActionsWire Decode(ref NetReader r) => new(r.UInt64(), r.UInt32(), r.Bool(), r.String(64), r.String(48), r.String(512), r.UInt32());
}
internal static class NativeMapActionsRuntime
{
    private static NetChannel? _channel;
    private static bool _started;
    private static readonly ConcurrentQueue<Action> ServerQueue = new();
    internal static void PostServer(Action work) => ServerQueue.Enqueue(work);
    private static readonly Dictionary<NetPeer, ulong> Sent = new();
    private static ulong _revision;
    private static readonly List<NativeMapAction> Pending = [];
    internal static IReadOnlyList<NativeMapAction> Received = [];
    internal static void Start()
    {
        if (!_started)
        {
            _started = true;
            ServiceTick.Add("kiln.map native actions", static (in TickInfo _) => Tick());
            Events.On<ServerStoppingEvent>(_ => { Sent.Clear(); ServerQueue.Clear(); Clear(); });
        }
        if (_channel is not null || !Network.Available) return;
        _channel = Network.Channel("kiln:map.actions", "1", required: false);
        _channel.Register<NativeMapActionsWire>(1, static (m, w) => m.Encode(w), static (ref NetReader r) => NativeMapActionsWire.Decode(ref r),
            (m, _) => Receive(m), NetDirection.ToClient);
        Network.Disconnected += _ => Clear();

    }
    internal static void DrainServer()
    {
        while (ServerQueue.TryDequeue(out var work))
            try { work(); } catch (Exception e) { MapCalls.Log(LogLevel.Error, $"native map action failed: {e.Message}"); }
    }
    internal static void Tick()
    {
        if (!Lifecycle.IsServerRunning) return;
        DrainServer();
        if (_channel is null) return;
        var (revision, actions) = MapNativeActions.Snapshot();
        if (revision == 0) return;
        if (actions.Count > 0 && MapRuntime.Transport.IsHosting) MapRuntime.EnsureClient();
        foreach (var p in Sent.Keys.Where(p => !Network.Peers.Contains(p)).ToArray()) Sent.Remove(p);
        foreach (var p in Network.Peers)
        {
            if (p.State != NetPeerState.Ready || !p.HasChannel("kiln:map.actions") || Sent.GetValueOrDefault(p) == revision) continue;
            var ok = true;
            for (var i = 0; i <= actions.Count && ok; i++)
            {
                var a = i < actions.Count ? actions[i] : null;
                ok = _channel.SendTo(p, new NativeMapActionsWire(revision, (uint)i, i == actions.Count,
                    a?.Mod ?? "", a?.Id ?? "", MapActionServer.Fit(a?.DisplayName, 512), a?.HoldMs ?? 0));
            }
            if (ok) Sent[p] = revision;
        }
    }
    internal static void Receive(NativeMapActionsWire w)
    {
        if (w.Index == 0) { _revision = w.Revision; Pending.Clear(); }
        if (w.Revision != _revision || w.Index != Pending.Count) { Pending.Clear(); _revision = 0; return; }
        if (w.Last) { Received = Pending.ToArray(); MapActionHold.Cancel(); if (Received.Count > 0) MapRuntime.EnsureClient(); return; }
        Pending.Add(new(0, w.Mod, w.Id, w.Label, w.HoldMs));
    }
    internal static void Clear() { Pending.Clear(); Received = []; _revision = 0; MapActionHold.Cancel(); }
    internal static (ulong Revision, NativeMapAction? Action) First()
    {
        if (!MapRuntime.Transport.IsHosting) return (0, Received.FirstOrDefault()); // Receive/Clear cancels on replacement
        var (revision, actions) = MapNativeActions.Snapshot();
        return (revision, actions.FirstOrDefault());
    }
}

// Owner input delivers releases and synthetic Ended events even after focus/world loss. Capture and map/session loss
// cancel without firing; the owned release still goes to this listener, never to the game.
internal static class MapActionHold
{
    private static readonly object Lock = new();
    private static (NativeMapAction Action, MapClick Click, long At, ulong Revision)? _hold;
    private static long _epoch;
    internal static void Cancel() { lock (Lock) { _hold = null; ++_epoch; } }
    internal static bool Input(KeyPress k)
    {
        lock (Lock)
        {
            if (k.Ended != KeyOwnEnd.None || k.Captured || k.TextInput || k.Leaked) { Cancel(); return false; }
            if (k.VirtualKey == 1 && !k.Down && k.Owned) { Step(MapNativeActions.Captured()); _hold = null; return true; }
            if (_hold is not null && k.Down && k.VirtualKey is 2 or 0x1b) { _hold = null; return true; }
            if (_hold is not null && k.VirtualKey is >= 0x100 and <= 0x103) return true;
            if (!k.Down || k.Owned || k.Repeat || k.VirtualKey != 1 || (k.Mods & KeyMods.Shift) == 0) return false;
            if (MapPopup.IsOpen || MapControl.TakesPresses()) return false;
            var (revision, a) = NativeMapActionsRuntime.First();
            if (a is null) return false;
            var view = MapRuntime.CurrentView();
            var pixel = k.Position ?? ClientArea.Cursor();
            if (view is null || view.Data.AgeMs > 120 || pixel is not { } p || !view.TryScreenToWorld(p, out var world)) return false;
            _hold = (a, new MapClick(MapButton.Left, k.Mods, p, world, null, view), MapRuntime.Transport.NowMs, revision);
            return true;
        }
    }
    internal static void Step(bool captured = false)
    {
        lock (Lock)
        {
            if (captured) { Cancel(); return; } // also invalidate a completion waiting in PostClient
            if (_hold is not { } h) return;
            var view = MapRuntime.CurrentView();
            if (view is null || view.Data.AgeMs > 120 || view.Data.Session != h.Click.View.Data.Session || view.Data.Generation != h.Click.View.Data.Generation)
            { Cancel(); return; }
            Finish(MapRuntime.Transport.NowMs);
        }
    }
    internal static void Draw(RenderFrameEvent frame)
    {
        Step(frame.Capturing);
        lock (Lock)
        {
            if (_hold is not { } h) return;
            var view = MapRuntime.CurrentView();
            if (view is null) return;
            var at = view.WorldToScreen(h.Click.Position);
            var elapsed = Math.Max(0, MapRuntime.Transport.NowMs - h.At);
            var progress = h.Action.HoldMs == 0 ? 1f : Math.Clamp((float)elapsed / h.Action.HoldMs, 0, 1);
            var radius = 18 * frame.Scale;
            frame.Draw.Circle(at.X, at.Y, radius, Color.White.WithAlpha(80), 2 * frame.Scale);
            Span<Vector2> arc = stackalloc Vector2[65];
            var count = Math.Max(2, (int)(64 * progress) + 1);
            for (var i = 0; i < count; ++i)
            {
                var angle = -MathF.PI / 2 + MathF.Tau * progress * i / (count - 1);
                arc[i] = at + new Vector2(MathF.Cos(angle), MathF.Sin(angle)) * radius;
            }
            frame.Draw.Polyline(arc[..count], Color.White, 3 * frame.Scale);
        }
    }
    private static void Finish(long now)
    {
        if (_hold is not { } h || now < h.At || now - h.At < h.Action.HoldMs) return;
        _hold = null;
        var epoch = _epoch;
        MapRuntime.Transport.PostClient(() =>
        {
            var view = MapRuntime.CurrentView();
            lock (Lock)
            {
                if (epoch != _epoch || MapNativeActions.Captured() || MapPopup.IsOpen || view is null || view.Data.AgeMs > 120 ||
                    view.Data.Session != h.Click.View.Data.Session || view.Data.Generation != h.Click.View.Data.Generation ||
                    h.Revision != NativeMapActionsRuntime.First().Revision) return;
                _ = MapActionClient.Run(h.Action.Mod, h.Action.Id, h.Click, null);
            }
        });
    }
}
