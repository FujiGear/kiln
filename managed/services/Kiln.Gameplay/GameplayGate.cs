// SPDX-License-Identifier: MIT
// The Gate's event writer for Kiln.Gameplay (lane G9, owner decision D4; review of G9): a mod's cancel of a gameplay event
// (craft, interact, loot, teleport, natural spawn, ...) is told to kiln.gate's event_write from inside kiln.gameplay's
// dispatch, owned by the mod whose handler canceled it, so the Gate counts per (event:Gameplay field, mod) which mods
// decide which events (Conflicts). Kiln.Gameplay subscribes to kiln.gameplay once with owner 0, so the native dispatch
// counts nothing for it; the decision itself is applied as before (D5).
// kiln.gate v1: native/core/abi/services/kiln_gate.h (resolve at 16, event_write at 136); the kind is kiln.gameplay's
// (native/services/gameplay/gameplay.cpp: event:Gameplay). A Kiln without the Gate: nothing is told, everything works.
using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

internal static unsafe class GameplayGate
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

    // tests: what would go to kiln.gate (ref, owner, value)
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

    /// <summary>event:Gameplay's field of a cancelable event kind (gameplay.cpp gate_field_of), or null.</summary>
    internal static string? FieldName(uint kind) => kind switch
    {
        GameplayNative.Craft => "craft",
        GameplayNative.Interact => "interact",
        GameplayNative.Loot => "loot",
        GameplayNative.Pickup => "pickup",
        GameplayNative.Build => "build",
        GameplayNative.Teleport => "teleport",
        GameplayNative.Spawn => "spawn",
        GameplayNative.EntityJoined => "entity",
        GameplayNative.Discard => "discard",
        // 0.2.0-dev.31.33's protection events (review of INT3a: counted for nobody before)
        GameplayNative.Transfer => "transfer",
        GameplayNative.ContainerOp => "containerOp",
        GameplayNative.Altar => "altar",
        _ => null,
    };

    /// <summary>A mod's cancel of the event kiln.gameplay is dispatching (context: its native record), counted for that mod.
    /// Nothing for Kiln's own handlers (owner 0) or an event no handler changed.</summary>
    internal static void Canceled(GameplayNative.Event* e, CancelableEvent ev)
    {
        if (!ev.Canceled || ev.CanceledByOwner == 0) return;
        var field = FieldName(e->Kind);
        if (field == null) return;
        var reference = "event:Gameplay[event]." + field;
        Observe?.Invoke(reference, ev.CanceledByOwner, 1);
        var t = Table;
        if (t == null) return;
        var h = FieldOf(reference);
        if (h == 0) return;
        var v = new Value { Type = 1u, I = 1, F = 1 };
        t->EventWrite(ev.CanceledByOwner, e, h, &v);
    }
}
