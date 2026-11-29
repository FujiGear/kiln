// SPDX-License-Identifier: MIT
// The Gate's event writers for Kiln.Abilities (lane G10, owner decision D4): a handler's write of a per-cast value (a held
// Impact instance's variables, its cancel) is told to kiln.gate's event_write from inside the event's dispatch, owned by
// the handler's mod, so the Gate counts per (event field, mod) which mods touch which kind of event (the Conflicts page).
// The write itself stays what it was (instance_write, the event's canceled byte): numbers and order are today's (D5).
// kiln.gate v1: native/core/abi/services/kiln_gate.h (resolve at 16, event_write at 136); the kinds are kiln.abilities'
// (event:ImpactStarting: cancel, variable). A Kiln without the Gate: nothing is told, everything works as before.
using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

internal static unsafe class GateEvents
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Str
    {
        public byte* Ptr;
        public nuint Len;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Value  // KilnContentValue (40)
    {
        public uint Type, Reserved;
        public long I;
        public double F;
        public fixed byte Guid[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Key  // KilnGateKey (24)
    {
        public uint Size, Kind;
        public ulong A, B;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Field  // KilnGateField (208)
    {
        public uint Size, Id, Space, Type, Applies, Holds, Cadence, Flags, Side, Mapping, WorldKind, KeyKind;
        public fixed byte Reason[160];
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Api  // KilnGateApi v1 (200): the two members used here at their offsets
    {
        public uint Size, Version;
        public void* Status;
        public delegate* unmanaged[Cdecl]<Str, Field*, Key*, int> Resolve;   // 16
        public fixed ulong Skip[14];                                          // 24 .. 128
        public delegate* unmanaged[Cdecl]<ulong, void*, uint, Value*, int> EventWrite;  // 136
    }

    private static Api* _api;
    private static bool _looked;
    private static readonly ConcurrentDictionary<string, uint> Fields = new(StringComparer.Ordinal);

    // tests: counts what would go to kiln.gate (ref, owner, value)
    internal static Action<string, ulong, double>? Observe;

    private static Api* Table
    {
        get
        {
            if (_api != null || _looked) return _api;
            _looked = true;
            var t = Services.Get<Api>("kiln.gate", 1);
            if (t != null && t->Size >= 144) _api = t;
            return _api;
        }
    }

    private static uint FieldOf(string reference)
    {
        if (Fields.TryGetValue(reference, out var h)) return h;
        var t = Table;
        if (t == null) return 0;
        var b = Encoding.UTF8.GetBytes(reference);
        Field f = default;
        f.Size = (uint)sizeof(Field);
        Key k = default;
        k.Size = (uint)sizeof(Key);
        int rc;
        fixed (byte* p = b) rc = t->Resolve(new Str { Ptr = p, Len = (nuint)b.Length }, &f, &k);
        h = rc == 0 ? f.Id : 0;
        Fields[reference] = h;
        return h;
    }

    /// <summary>One handler write of an event field inside the running dispatch (context: the event's own record, one per
    /// cast), owned by the calling mod. False when the Gate did not count it (no Gate, no mod, outside the dispatch).</summary>
    internal static bool Write(string reference, void* context, double value, bool isBool = false, ulong owner = 0)
    {
        if (owner == 0) owner = Services.CallerOwner;
        Observe?.Invoke(reference, owner, value);
        if (owner == 0 || context == null) return false;
        var t = Table;
        if (t == null) return false;
        var field = FieldOf(reference);
        if (field == 0) return false;
        var v = new Value { Type = isBool ? 1u : 3u, I = isBool && value != 0 ? 1 : 0, F = value };
        return t->EventWrite(owner, context, field, &v) == 0;
    }

    internal const string StartingCancel = "event:ImpactStarting[event].cancel";
    internal const string StartingVariable = "event:ImpactStarting[event].variable";
}
