// SPDX-License-Identifier: MIT
// Mirror of kiln.internal.gate.net v1 (native/core/src/services/gate_net_abi.h; Kiln-internal, checked with layout_size).
// The managed host resolves no kiln.internal.* name, so kiln.saves (kiln-saves.dll, a Kiln service) hands it over
// (kiln_saves.h gate_table). Kiln.Network reads only kiln.saves' header and that one member here, not Kiln.Saves.
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

/// <summary>What the Gate's multiplayer half does in the core (or a test's fake).</summary>
internal interface IGateNetNative
{
    // client
    void ClientChannel(bool open);
    IReadOnlyList<(ulong Ticket, string Body)> TakeRequests();
    void RequestResult(ulong ticket, uint outcome, string reason);
    bool ViewApply(string update, out string why);
    void ViewClear();
    // server
    bool Accept(ulong acceptingOwner, string request, string source, out ulong ticket, out string why);
    bool Result(ulong ticket, out uint outcome, out string reason);
    IReadOnlyList<(uint Kind, ulong A, ulong B)> ViewKeys(out ulong serial);
    string? ViewNext(uint peer, IReadOnlyList<(uint Kind, ulong A, ulong B)> interest, int budget, bool reset);
    void ViewForget(uint peer);
    /// <summary>Why a client may not ask the server for <paramref name="reference"/> at all (gate:client_owned: a field of
    /// a client-owned kind), before the server's mods see the request; null when it may (also a ref the Gate does not
    /// resolve: the mods and the core's write decide).</summary>
    string? Refusal(string reference);
}

internal sealed unsafe class GateNetNative : IGateNetNative
{
    public const string Name = "kiln.internal.gate.net";
    public const uint Version = 1;
    private const int Ok = 0, BufferTooSmall = 5;

    [StructLayout(LayoutKind.Sequential)]
    private struct Api
    {
        public ServiceHeader Header;
        public uint LayoutSize, Reserved;
        public delegate* unmanaged[Cdecl]<uint, int> ClientChannel;
        public delegate* unmanaged[Cdecl]<byte*, nuint, nuint*, int> TakeRequests;
        public delegate* unmanaged[Cdecl]<ulong, uint, NativeStr, int> RequestResult;
        public delegate* unmanaged[Cdecl]<NativeStr, byte*, nuint, int> ViewApply;
        public delegate* unmanaged[Cdecl]<int> ViewClear;
        public delegate* unmanaged[Cdecl]<ulong, NativeStr, NativeStr, ulong*, byte*, nuint, int> Accept;
        public delegate* unmanaged[Cdecl]<ulong, uint*, byte*, nuint, int> Result;
        public delegate* unmanaged[Cdecl]<ulong*, byte*, nuint, nuint*, int> ViewKeys;
        public delegate* unmanaged[Cdecl]<uint, NativeStr, uint, uint, byte*, nuint, nuint*, int> ViewNext;
        public delegate* unmanaged[Cdecl]<uint, int> ViewForget;
        public delegate* unmanaged[Cdecl]<NativeStr, byte*, nuint, int> Check;
    }

    // kiln.saves (kiln_saves.h): its v1 members, stage_progress, and gate_table (appended in 0.2.0-dev.32)
    [StructLayout(LayoutKind.Sequential)]
    private struct Saves
    {
        public ServiceHeader Header;
        public nint Status, Request, NextEvent, SetPump, Path, SetPumpInterval, StageProgress;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, void*> GateTable;
    }

    private readonly Api* _t;
    private GateNetNative(Api* t) => _t = t;

    internal static GateNetNative? Open(out string why)
    {
        var saves = Services.Get<Saves>("kiln.saves", 1);
        if (saves == null || saves->Header.Size < (uint)sizeof(Saves) || saves->GateTable == null)
        {
            why = "kiln.saves does not hand over the Gate's tables (an older kiln.saves, or none)";
            return null;
        }
        var name = Encoding.UTF8.GetBytes(Name);
        Api* t;
        fixed (byte* p = name) t = (Api*)saves->GateTable(new NativeStr { Ptr = p, Len = (nuint)name.Length }, Version);
        if (t == null)
        {
            why = GateTables.NoInternalTables() ?? "the core has no kiln.internal.gate.net";
            return null;
        }
        if (t->LayoutSize < (uint)sizeof(Api))
        {
            why = $"kiln.internal.gate.net is {t->LayoutSize} bytes, not {sizeof(Api)}: the core and Kiln.Network are different builds";
            return null;
        }
        why = "";
        return new GateNetNative(t);
    }

    private static string Text(byte[] b, nuint len) => Encoding.UTF8.GetString(b, 0, (int)len);

    private delegate int Fill(byte* buf, nuint cap, nuint* len);

    private static string? Read(Fill fill, int first = 4096)
    {
        var buf = new byte[first];
        nuint len = 0;
        int rc;
        fixed (byte* p = buf) rc = fill(p, (nuint)buf.Length, &len);
        if (rc == BufferTooSmall && len > (nuint)buf.Length)
        {
            buf = new byte[(int)len];
            fixed (byte* p = buf) rc = fill(p, (nuint)buf.Length, &len);
        }
        return rc == Ok ? Text(buf, len) : null;
    }

    private static string Why(byte* b) => Marshal.PtrToStringUTF8((nint)b) ?? "";

    public void ClientChannel(bool open) => _t->ClientChannel(open ? 1u : 0u);

    public IReadOnlyList<(ulong Ticket, string Body)> TakeRequests()
    {
        var json = Read((b, c, l) => _t->TakeRequests(b, c, l));
        if (json is null) return [];
        using var doc = System.Text.Json.JsonDocument.Parse(json);
        var requests = new List<(ulong, string)>(doc.RootElement.GetArrayLength());
        foreach (var entry in doc.RootElement.EnumerateArray())
        {
            var body = entry.GetString()!; // the native v1 batch contains encoded request strings
            using var request = System.Text.Json.JsonDocument.Parse(body);
            requests.Add((request.RootElement.GetProperty("ticket").GetUInt64(), body));
        }
        return requests;
    }

    public void RequestResult(ulong ticket, uint outcome, string reason)
    {
        var bytes = Encoding.UTF8.GetBytes(reason);
        fixed (byte* p = bytes) _t->RequestResult(ticket, outcome, new NativeStr { Ptr = p, Len = (nuint)bytes.Length });
    }

    public bool ViewApply(string update, out string why)
    {
        var bytes = Encoding.UTF8.GetBytes(update);
        var w = stackalloc byte[160];
        int rc;
        fixed (byte* p = bytes) rc = _t->ViewApply(new NativeStr { Ptr = p, Len = (nuint)bytes.Length }, w, 160);
        why = rc == Ok ? "" : Why(w);
        return rc == Ok;
    }

    public void ViewClear() => _t->ViewClear();

    public bool Accept(ulong acceptingOwner, string request, string source, out ulong ticket, out string why)
    {
        var r = Encoding.UTF8.GetBytes(request);
        var s = Encoding.UTF8.GetBytes(source);
        var w = stackalloc byte[160];
        ulong t = 0;
        int rc;
        fixed (byte* pr = r)
        fixed (byte* ps = s)
            rc = _t->Accept(acceptingOwner, new NativeStr { Ptr = pr, Len = (nuint)r.Length }, new NativeStr { Ptr = ps, Len = (nuint)s.Length }, &t, w, 160);
        ticket = t;
        why = rc == Ok ? "" : Why(w);
        return rc == Ok;
    }

    public bool Result(ulong ticket, out uint outcome, out string reason)
    {
        var w = stackalloc byte[160];
        uint o = 0;
        var rc = _t->Result(ticket, &o, w, 160);
        outcome = o;
        reason = rc == Ok ? Why(w) : "";
        return rc == Ok;
    }

    public IReadOnlyList<(uint Kind, ulong A, ulong B)> ViewKeys(out ulong serial)
    {
        ulong s = 0;
        nuint len = 0;
        var buf = new byte[4096];
        int rc;
        fixed (byte* p = buf) rc = _t->ViewKeys(&s, p, (nuint)buf.Length, &len);
        if (rc == BufferTooSmall && len > (nuint)buf.Length)
        {
            buf = new byte[(int)len];
            fixed (byte* p = buf) rc = _t->ViewKeys(&s, p, (nuint)buf.Length, &len);
        }
        serial = s;
        return rc == Ok ? GateNetWire.ParseKeys(Text(buf, len)) : [];
    }

    public string? ViewNext(uint peer, IReadOnlyList<(uint Kind, ulong A, ulong B)> interest, int budget, bool reset)
    {
        var keys = Encoding.UTF8.GetBytes(GateNetWire.Keys(interest));
        var flags = reset ? 1u : 0u;
        string? text;
        fixed (byte* pk = keys)
        {
            var k = new NativeStr { Ptr = pk, Len = (nuint)keys.Length };
            text = Read((b, c, l) => _t->ViewNext(peer, k, (uint)budget, flags, b, c, l), Math.Max(budget * 2, 8192));
        }
        return string.IsNullOrEmpty(text) ? null : text;
    }

    public void ViewForget(uint peer) => _t->ViewForget(peer);

    public string? Refusal(string reference)
    {
        var bytes = Encoding.UTF8.GetBytes(reference);
        var w = stackalloc byte[160];
        int rc;
        fixed (byte* p = bytes) rc = _t->Check(new NativeStr { Ptr = p, Len = (nuint)bytes.Length }, w, 160);
        if (rc == Ok) return null;
        var why = Why(w);
        return why.Length > 0 ? why : null;
    }
}

/// <summary>Why kiln.saves hands over no Gate table (kiln_saves.h gate_table), when the core says.</summary>
internal static class GateTables
{
    /// <summary>The core's row of a kiln/services DLL it refused Kiln-internal tables (kiln.caps, api.cpp load_one).</summary>
    internal const string SavesInternalRow = "kiln.saves.internal";

    /// <summary>The reason to log when kiln-saves.dll got no Kiln-internal tables (its build stamp is not the core's: a core
    /// rebuilt over stale services), from the core's row; null when the core refused it nothing (another cause).</summary>
    internal static string? NoInternalTables(Capability row)
    {
        if (row.State != CapabilityState.Unavailable || row.Reason != CapabilityReason.ServiceOlder || row.ReasonText.Length == 0) return null;
        var m = System.Text.RegularExpressions.Regex.Match(row.ReasonText, "build stamp '([^']*)' is not this core's '([^']*)'");
        var what = m.Success ? $"its build stamp {m.Groups[1].Value} is not this core's {m.Groups[2].Value}" : row.ReasonText;
        return $"kiln-saves.dll has no Kiln-internal tables: {what}; stage the core and services from one build";
    }

    /// <summary><see cref="NoInternalTables(Capability)"/> of this process (null when the row cannot be read).</summary>
    internal static string? NoInternalTables()
    {
        try
        {
            return NoInternalTables(Capabilities.Get(SavesInternalRow));
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException)
        {
            return null;
        }
    }
}

/// <summary>The JSON forms the channel's native half uses for key lists, and the members of a request a server needs
/// before it decides (the rest is the core's to check again).</summary>
internal static class GateNetWire
{
    internal static string Keys(IReadOnlyList<(uint Kind, ulong A, ulong B)> keys)
    {
        var sb = new StringBuilder("[");
        for (var i = 0; i < keys.Count; i++)
        {
            if (i > 0) sb.Append(',');
            sb.Append('[').Append(keys[i].Kind).Append(',').Append(keys[i].A).Append(',').Append(keys[i].B).Append(']');
        }
        return sb.Append(']').ToString();
    }

    internal static List<(uint Kind, ulong A, ulong B)> ParseKeys(string json)
    {
        using var doc = System.Text.Json.JsonDocument.Parse(json);
        var list = new List<(uint, ulong, ulong)>();
        foreach (var k in doc.RootElement.EnumerateArray())
            if (k.GetArrayLength() == 3) list.Add((k[0].GetUInt32(), k[1].GetUInt64(), k[2].GetUInt64()));
        return list;
    }

    /// <summary>A request's members for the event (null: not readable; the core refuses it anyway).</summary>
    internal sealed record Parsed(ulong Ticket, string Ref, string Mod, GateRequestKind Kind, GateRequestOp Op, object? Value, string? Json, string Source);

    internal static Parsed? Parse(string request)
    {
        try
        {
            using var doc = System.Text.Json.JsonDocument.Parse(request);
            var o = doc.RootElement;
            if (o.ValueKind != System.Text.Json.JsonValueKind.Object) return null;
            var ticket = o.GetProperty("ticket").GetUInt64();
            var kind = o.GetProperty("kind").GetUInt32();
            var op = o.TryGetProperty("op", out var opv) ? opv.GetUInt32() : 0;
            if (ticket == 0 || kind is not (1 or 2) || op > 2) return null;
            object? value = null;
            if (o.TryGetProperty("value", out var v))
                value = v.ValueKind switch
                {
                    System.Text.Json.JsonValueKind.True => true,
                    System.Text.Json.JsonValueKind.False => false,
                    System.Text.Json.JsonValueKind.Number when v.TryGetInt64(out var l) && !v.GetRawText().Contains('.') && !v.GetRawText().Contains('e') => l,
                    System.Text.Json.JsonValueKind.Number => v.GetDouble(),
                    System.Text.Json.JsonValueKind.Object when v.TryGetProperty("time", out var t) => t.GetDouble(),
                    _ => null,
                };
            return new Parsed(ticket, o.GetProperty("ref").GetString() ?? "", o.GetProperty("mod").GetString() ?? "",
                (GateRequestKind)kind, (GateRequestOp)op, value,
                o.TryGetProperty("json", out var j) ? j.GetString() : null,
                o.TryGetProperty("source", out var s) ? s.GetString() ?? "" : "");
        }
        catch (Exception e) when (e is System.Text.Json.JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {
            return null;
        }
    }
}
