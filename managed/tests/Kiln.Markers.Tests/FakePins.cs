// SPDX-License-Identifier: MIT
// A fake kiln.pins table for Markers.Pins' own code: it records what the wrapper passes, answers status and snapshot from
// fields a test sets, admits create/remove with a ticket (or a scripted refusal) and keeps each queued request with its
// done callback, so a test runs the "client Pre" (Complete) and the "client Post" (Raise) when it wants. Like the native
// service it never calls back a request it refused, and it drops the work of owners a test revokes. It is not the service
// under test: kiln.pins' rules are tested natively (native/services/markers/tests/pins_*_test.cpp).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Kiln;

namespace MarkersTests;

internal sealed record FakePinRequest(ulong Ticket, ulong Owner, bool Creating, PinsNative.Pin Spec, ulong Id, nint Done, nint User);

internal static unsafe class FakePins
{
    public static PinsNative.Table* Table;
    public static readonly List<string> Calls = new();
    public static readonly List<PinsNative.Pin> Pins = new();
    public static readonly List<FakePinRequest> Queue = new();
    public static readonly HashSet<ulong> Revoked = new();
    public static int StatusRc;
    public static uint Capabilities = 15, Epoch = 3, Generation = 9;
    public static ulong Sequence;
    public static string Detail = "";
    public static int SnapshotRc;
    public static Action? BetweenCountAndCopy;  // runs once after a count query (pins added in between)
    public static int? NextAdmission;           // the next create/remove's KilnResult instead of a ticket
    public static int SubscribeRc;
    public static nint EventFn, EventUser;
    public static ulong SubscribedOwner;
    public static int Subscribes;
    private static ulong _tickets;

    public static void Install()
    {
        Free();
        Table = (PinsNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(PinsNative.Table));
        Table->Header.Size = (uint)sizeof(PinsNative.Table);
        Table->Header.Version = 1;
        Table->Status = &Status;
        Table->Snapshot = &Snapshot;
        Table->Subscribe = &Subscribe;
        Table->Unsubscribe = &Unsubscribe;
        Table->Create = &Create;
        Table->Remove = &Remove;
        Calls.Clear();
        Pins.Clear();
        Queue.Clear();
        Revoked.Clear();
        StatusRc = SnapshotRc = SubscribeRc = 0;
        Capabilities = 15;
        Epoch = 3;
        Generation = 9;
        Sequence = 0;
        Detail = "";
        BetweenCountAndCopy = null;
        NextAdmission = null;
        EventFn = EventUser = 0;
        SubscribedOwner = 0;
        Subscribes = 0;
        _tickets = 100;
    }

    public static void Free()
    {
        if (Table != null) NativeMemory.Free(Table);
        Table = null;
    }

    /// <summary>A native record: signed 32.32 metres as stored, a counted UTF-8 name.</summary>
    public static PinsNative.Pin Record(ulong id, long x, long y, long z, uint type, byte colour, byte[] name)
    {
        var p = new PinsNative.Pin { Size = (uint)sizeof(PinsNative.Pin), Id = id, X = x, Y = y, Z = z, Type = type, Colour = colour, NameLen = (byte)name.Length };
        for (var i = 0; i < name.Length; i++) p.Name[i] = name[i];
        return p;
    }

    public static PinsNative.Pin Record(ulong id, string name, uint type = 0x51) => Record(id, 1L << 32, 2L << 32, 3L << 32, type, 1, Encoding.UTF8.GetBytes(name));

    public static string NameOf(PinsNative.Pin p) => Encoding.UTF8.GetString(p.Name, p.NameLen);

    /// <summary>The client Pre: completes the queued request of <paramref name="ticket"/> through its done callback, unless its
    /// owner was revoked (native drops that work and its callback). <paramref name="always"/> calls it anyway (a stray answer).</summary>
    public static void Complete(ulong ticket, uint status, string reason = "", uint native = 0, PinsNative.Pin? pin = null, bool always = false)
    {
        var i = Queue.FindIndex(q => q.Ticket == ticket);
        if (i < 0) throw new InvalidOperationException($"no queued ticket {ticket}");
        var q = Queue[i];
        Queue.RemoveAt(i);
        if (Revoked.Contains(q.Owner) && !always) return;
        var r = new PinsNative.Result { Size = (uint)sizeof(PinsNative.Result), Status = status, Ticket = ticket, NativeResult = native };
        r.Pin = pin ?? new PinsNative.Pin { Size = (uint)sizeof(PinsNative.Pin) };
        var bytes = Encoding.UTF8.GetBytes(reason);
        for (var k = 0; k < Math.Min(bytes.Length, 255); k++) r.Reason[k] = bytes[k];
        ((delegate* unmanaged[Cdecl]<PinsNative.Result*, void*, void>)q.Done)(&r, (void*)q.User);
    }

    /// <summary>Accepts the queued create of <paramref name="ticket"/>: its spec with id <paramref name="id"/>.</summary>
    public static void Accept(ulong ticket, ulong id)
    {
        var q = Queue.Single(x => x.Ticket == ticket);
        var pin = q.Creating ? q.Spec with { Id = id } : Pins.Single(p => p.Id == q.Id);
        Complete(ticket, PinsNative.Accepted, pin: pin);
    }

    /// <summary>The client Post: one change through the subscribed callback.</summary>
    public static void Raise(uint kind, ulong sequence, PinsNative.Pin? before = null, PinsNative.Pin? after = null)
    {
        if (EventFn == 0) return;
        var e = new PinsNative.Event
        {
            Size = (uint)sizeof(PinsNative.Event), Kind = kind, Sequence = sequence,
            Before = before ?? new PinsNative.Pin { Size = (uint)sizeof(PinsNative.Pin) },
            After = after ?? new PinsNative.Pin { Size = (uint)sizeof(PinsNative.Pin) },
        };
        ((delegate* unmanaged[Cdecl]<PinsNative.Event*, void*, void>)EventFn)(&e, (void*)EventUser);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(PinsNative.Status* s)
    {
        Calls.Add("status");
        if (s == null || s->Size < (uint)sizeof(PinsNative.Status)) return 1;
        var size = s->Size;
        *s = default;
        s->Size = size;
        var ready = StatusRc == 0;
        s->Capabilities = ready ? Capabilities : 0;
        s->Epoch = ready ? Epoch : 0;
        s->Generation = Generation;
        s->Count = ready ? (uint)Pins.Count : 0;
        s->Sequence = Sequence;
        var bytes = Encoding.UTF8.GetBytes(Detail);
        for (var i = 0; i < Math.Min(bytes.Length, 255); i++) s->Detail[i] = bytes[i];
        return StatusRc;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Snapshot(PinsNative.Pin* out_, uint cap, uint* count)
    {
        Calls.Add($"snapshot {cap}");
        if (count == null || (out_ == null && cap != 0)) return 1;
        *count = 0;
        if (SnapshotRc != 0) return SnapshotRc;
        *count = (uint)Pins.Count;
        if (out_ == null)
        {
            if (BetweenCountAndCopy is { } grow)
            {
                BetweenCountAndCopy = null;
                grow();
            }
            return 0;
        }
        if (cap < *count) return 5;
        for (var i = 0; i < Pins.Count; i++)
        {
            if (out_[i].Size < (uint)sizeof(PinsNative.Pin)) return 1;
            var size = out_[i].Size;
            out_[i] = Pins[i];
            out_[i].Size = size;
        }
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Subscribe(ulong owner, delegate* unmanaged[Cdecl]<PinsNative.Event*, void*, void> fn, void* user, ulong* h)
    {
        Subscribes++;
        if (SubscribeRc != 0) return SubscribeRc;
        SubscribedOwner = owner;
        EventFn = (nint)fn;
        EventUser = (nint)user;
        *h = 1;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Unsubscribe(ulong h) => 0;

    private static int Admit(ulong owner, bool creating, PinsNative.Pin spec, ulong id, nint done, nint user, ulong* ticket)
    {
        *ticket = 0;
        if (NextAdmission is { } rc)
        {
            NextAdmission = null;
            return rc;
        }
        if (done == 0 || owner == 0) return 1;
        if (Revoked.Contains(owner)) return 6;
        if (!creating && Pins.All(p => p.Id != id)) return 2;
        *ticket = ++_tickets;
        Queue.Add(new FakePinRequest(*ticket, owner, creating, spec, id, done, user));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Create(ulong owner, PinsNative.Pin* spec, delegate* unmanaged[Cdecl]<PinsNative.Result*, void*, void> done, void* user, ulong* ticket)
    {
        Calls.Add($"create {owner} {NameOf(*spec)}");
        return Admit(owner, true, *spec, 0, (nint)done, (nint)user, ticket);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Remove(ulong owner, ulong id, delegate* unmanaged[Cdecl]<PinsNative.Result*, void*, void> done, void* user, ulong* ticket)
    {
        Calls.Add($"remove {owner} 0x{id:x}");
        return Admit(owner, false, default, id, (nint)done, (nint)user, ticket);
    }
}
