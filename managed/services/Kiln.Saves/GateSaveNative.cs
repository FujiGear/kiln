// SPDX-License-Identifier: MIT
// Mirror of kiln.internal.gate.records v1 (native/core/src/services/gate_save_abi.h; Kiln-internal, checked with layout_size),
// which kiln.saves hands Kiln.Saves (kiln_saves.h gate_table: the managed host resolves no kiln.internal.* name).
// The core calls back into GateKeys (persist, match, owner_state; key_away from its turns too) inside its own calls, on the tick thread.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace Kiln;

internal sealed unsafe class GateSaveNative : GateRecords.ICore
{
    public const uint Version = 1;
    private const int Ok = 0, NotFound = 2, BufferTooSmall = 5;
    private const uint StageAgain = 1;

    [StructLayout(LayoutKind.Sequential)]
    private struct Key
    {
        public uint Size, Kind;
        public ulong A, B;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Host
    {
        public uint Size, Reserved;
        public void* User;
        public delegate* unmanaged[Cdecl]<void*, NativeStr, Key*, byte*, nuint, nuint*, int> Persist;
        public delegate* unmanaged[Cdecl]<void*, NativeStr, NativeStr, Key*, uint> Match;
        public delegate* unmanaged[Cdecl]<void*, NativeStr, uint> OwnerState;
        public delegate* unmanaged[Cdecl]<void*, NativeStr, Key*, int> KeyAway;  // review of G8p
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Api
    {
        public ServiceHeader Header;
        public uint LayoutSize, Reserved;
        public delegate* unmanaged[Cdecl]<Host*, int> SetHost;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, int> Load;
        public delegate* unmanaged[Cdecl]<uint, uint, byte*, nuint, nuint*, int> Stage;
        public delegate* unmanaged[Cdecl]<int> Pump;
        public delegate* unmanaged[Cdecl]<int> Close;
        public delegate* unmanaged[Cdecl]<byte*, nuint, nuint*, int> Report;
        public delegate* unmanaged[Cdecl]<int> SessionEnd;
        public delegate* unmanaged[Cdecl]<Key*, Key*, int> Rekey;  // review of G8p
    }

    private readonly Api* _t;
    private static Host* _host;  // the core copies it; kept for the process (one small block)

    private GateSaveNative(Api* t) => _t = t;

    /// <summary>The core's table through kiln.saves, with Kiln.Saves' callbacks set; null and why when there is none.</summary>
    internal static GateSaveNative? Open(out string why)
    {
        var t = (Api*)SavesNative.GateTable(SavesNative.GateRecords, Version);
        if (t == null)
        {
            why = GateTables.NoInternalTables() ?? "kiln.saves or the core has no kiln.internal.gate.records";
            return null;
        }
        if (t->LayoutSize < (uint)sizeof(Api) || t->Header.Size < (uint)sizeof(Api))
        {
            why = $"kiln.internal.gate.records is {t->LayoutSize} bytes, not {sizeof(Api)}: the core and Kiln.Saves are different builds";
            return null;
        }
        if (_host == null)
        {
            _host = (Host*)NativeMemory.AllocZeroed((nuint)sizeof(Host));
            _host->Size = (uint)sizeof(Host);
            _host->Persist = &OnPersist;
            _host->Match = &OnMatch;
            _host->OwnerState = &OnOwnerState;
            _host->KeyAway = &OnKeyAway;
        }
        if (t->SetHost(_host) != Ok)
        {
            why = "the core refused Kiln.Saves' callbacks";
            return null;
        }
        why = "";
        return new GateSaveNative(t);
    }

    private static string Text(NativeStr s) => s.ToString();

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int OnPersist(void* user, NativeStr registry, Key* live, byte* buf, nuint cap, nuint* len)
    {
        try
        {
            var text = GateKeys.Shared.Persist(Text(registry), live->Kind, live->A, live->B);
            if (text is null) return NotFound;
            var bytes = Encoding.UTF8.GetBytes(text);
            *len = (nuint)bytes.Length;
            if ((nuint)bytes.Length > cap) return BufferTooSmall;
            bytes.CopyTo(new Span<byte>(buf, bytes.Length));
            return Ok;
        }
        catch (Exception e)
        {
            Fault("persist", e);
            return NotFound;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint OnMatch(void* user, NativeStr registry, NativeStr key, Key* live)
    {
        try
        {
            var r = GateKeys.Shared.Match(Text(registry), Text(key), out var kind, out var a, out var b);
            live->Kind = kind;
            live->A = a;
            live->B = b;
            return r;
        }
        catch (Exception e)
        {
            Fault("match", e);
            return GateKeys.NoMatcher;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint OnOwnerState(void* user, NativeStr mod)
    {
        try
        {
            return GateKeys.Shared.OwnerState(Text(mod));
        }
        catch (Exception e)
        {
            Fault("owner_state", e);
            return GateKeys.OwnerUnknown;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int OnKeyAway(void* user, NativeStr registry, Key* key)
    {
        try
        {
            return GateKeys.Shared.KeyState(Text(registry), key->Kind, key->A, key->B);
        }
        catch (Exception e)
        {
            Fault("key_away", e);
            return GateKeys.KeyGone;
        }
    }

    private static void Fault(string what, Exception e)
    {
        try
        {
            SavesRuntime.Log(LogLevel.Error, $"Kiln.Saves: the Gate's {what} answer threw: {e.Message}");
        }
        catch
        {
            // nothing may unwind into native code
        }
    }

    // ---- GateRecords.ICore ----

    internal static string Pairs(IReadOnlyList<(string Scope, string Text)> bundles)
    {
        var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartArray();
            foreach (var (scope, text) in bundles)
            {
                w.WriteStartArray();
                w.WriteStringValue(scope);
                w.WriteStringValue(text);
                w.WriteEndArray();
            }
            w.WriteEndArray();
        }
        return Encoding.UTF8.GetString(ms.ToArray());
    }

    internal static List<(string Scope, string Text)>? ParsePairs(string json)
    {
        using var doc = JsonDocument.Parse(json);
        if (doc.RootElement.ValueKind != JsonValueKind.Array) return null;
        var list = new List<(string, string)>();
        foreach (var p in doc.RootElement.EnumerateArray())
        {
            if (p.ValueKind != JsonValueKind.Array || p.GetArrayLength() != 2) return null;
            list.Add((p[0].GetString() ?? "", p[1].GetString() ?? ""));
        }
        return list;
    }

    public void Load(IReadOnlyList<(string Scope, string Text)> bundles, uint revision)
    {
        var bytes = Encoding.UTF8.GetBytes(Pairs(bundles));
        fixed (byte* p = bytes)
        {
            var rc = _t->Load(new NativeStr { Ptr = p, Len = (nuint)bytes.Length }, revision);
            if (rc != Ok) SavesRuntime.Log(LogLevel.Error, $"Kiln.Saves: the Gate did not take generation {revision}'s records (error {rc}); they are kept as they are");
        }
    }

    public IReadOnlyList<(string Scope, string Text)>? Stage(uint revision)
    {
        nuint len = 0;
        var buf = new byte[64 * 1024];
        int rc;
        fixed (byte* p = buf) rc = _t->Stage(revision, 0, p, (nuint)buf.Length, &len);
        if (rc == BufferTooSmall && len > (nuint)buf.Length)
        {
            buf = new byte[(int)len];
            fixed (byte* p = buf) rc = _t->Stage(revision, StageAgain, p, (nuint)buf.Length, &len);
        }
        if (rc != Ok)
        {
            SavesRuntime.Log(LogLevel.Error, $"Kiln.Saves: the Gate could not stage generation {revision} (error {rc}); the records loaded are written again");
            return null;
        }
        return ParsePairs(Encoding.UTF8.GetString(buf, 0, (int)len));
    }

    public void Pump() => _t->Pump();

    public void SessionEnding()
    {
        var rc = _t->SessionEnd();
        if (rc != Ok) SavesRuntime.Log(LogLevel.Warn, $"Kiln.Saves: the Gate was not told the session ends (error {rc}); the mods' unload may revert their live values before the final save");
    }

    public void Close() => _t->Close();

    public void Rekey(uint kind, ulong fromA, ulong fromB, ulong toA, ulong toB)
    {
        var from = new Key { Size = (uint)sizeof(Key), Kind = kind, A = fromA, B = fromB };
        var to = new Key { Size = (uint)sizeof(Key), Kind = kind, A = toA, B = toB };
        var rc = _t->Rekey(&from, &to);
        if (rc != Ok) SavesRuntime.Log(LogLevel.Warn, $"Kiln.Saves: the Gate did not move the holds of item {fromA} to its new entity {toA} (error {rc}); they are dropped");
    }

    public string? Report()
    {
        nuint len = 0;
        var rc = _t->Report(null, 0, &len);
        if (rc != BufferTooSmall && rc != Ok) return null;
        var buf = new byte[(int)len];
        fixed (byte* p = buf) rc = _t->Report(p, len, &len);
        return rc == Ok ? Encoding.UTF8.GetString(buf, 0, (int)len) : null;
    }
}
