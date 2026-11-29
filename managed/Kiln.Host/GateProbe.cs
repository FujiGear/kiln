// SPDX-License-Identifier: MIT
// The control folder's gate commands (0.2.0-dev.32, lane G14; docs/kiln/kilnctl.md "kilnctl gate"): `gate show <ref>` is one
// field's journal for one key (kiln.gate journal_json: the value before the first mod's write, Kiln's last value, the mods
// that wrote or hold it, the game's coalesced changes) and `gate report` the Gate's whole report (kiln.gate report_json, what
// registry.json's Gate members are made from). kilnctl gate show asks through them while the server runs. Kiln.Host only
// relays the text; no mod sees this.
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln.Host;

internal static unsafe class GateProbe
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Str
    {
        internal byte* Ptr;
        internal nuint Len;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Head
    {
        internal uint Size, Version;
    }

    internal const string Name = "kiln.gate";
    internal const uint Version = 1;
    // KilnGateApi v1 (kiln_gate.h): journal_json @144, report_json @152
    private const int JournalOffset = 144, ReportOffset = 152;
    internal const int MaxText = 16 << 20;
    private const int Ok = 0, BufferTooSmall = 5;

    private static byte* Table(IHostServices host, int offset)
    {
        var t = (Head*)host.Service(Name, Version);
        return t == null || t->Size < offset + sizeof(nint) ? null : (byte*)t;
    }

    /// <summary>One field's journal for one key ("creatureState[e:12.3].health"): (0, JSON), or (the Kiln result, null);
    /// (-1, null) without kiln.gate.</summary>
    internal static (int Rc, string? Text) Journal(IHostServices host, string reference)
    {
        var t = Table(host, JournalOffset);
        var fn = t == null ? null : *(delegate* unmanaged[Cdecl]<Str, byte*, nuint, nuint*, int>*)(t + JournalOffset);
        if (fn == null) return (-1, null);
        var name = Encoding.UTF8.GetBytes(reference);
        var cap = 16 << 10;
        for (var tries = 0; tries < 3; ++tries)
        {
            var buffer = new byte[cap];
            nuint length = 0;
            int rc;
            fixed (byte* p = name)
            fixed (byte* b = buffer)
                rc = fn(new Str { Ptr = p, Len = (nuint)name.Length }, b, (nuint)cap, &length);
            if (Done(rc, buffer, length, ref cap, out var result)) return result;
        }
        return (BufferTooSmall, null);
    }

    /// <summary>The Gate's report: (0, JSON), or (the Kiln result, null); (-1, null) without kiln.gate.</summary>
    internal static (int Rc, string? Text) Report(IHostServices host)
    {
        var t = Table(host, ReportOffset);
        var fn = t == null ? null : *(delegate* unmanaged[Cdecl]<byte*, nuint, nuint*, int>*)(t + ReportOffset);
        if (fn == null) return (-1, null);
        var cap = 64 << 10;
        for (var tries = 0; tries < 3; ++tries)
        {
            var buffer = new byte[cap];
            nuint length = 0;
            int rc;
            fixed (byte* b = buffer) rc = fn(b, (nuint)cap, &length);
            if (Done(rc, buffer, length, ref cap, out var result)) return result;
        }
        return (BufferTooSmall, null);
    }

    // one call's answer: the text, a refusal, or (false) once more with room for all of it
    private static bool Done(int rc, byte[] buffer, nuint length, ref int cap, out (int, string?) result)
    {
        result = (rc, null);
        if (rc == Ok && length < (nuint)buffer.Length)
        {
            result = (Ok, Encoding.UTF8.GetString(buffer, 0, (int)length));
            return true;
        }
        if (rc != Ok && rc != BufferTooSmall) return true;
        if (length >= MaxText)
        {
            result = (BufferTooSmall, null);
            return true;
        }
        cap = (int)length + 1;
        return false;
    }

    /// <summary>The gate control command: "gate show &lt;ref&gt;" or "gate report" -> (ok, message, JSON text or null).
    /// journal and report are kiln.gate's (tests give their own).</summary>
    internal static (bool Ok, string Message, string? Json) Command(string[] args, Func<string, (int Rc, string? Text)> journal,
        Func<(int Rc, string? Text)> report)
    {
        if (args.Length >= 3 && args[1] == "show")
        {
            var reference = string.Join(' ', args.Skip(2));
            var (rc, text) = journal(reference);
            return rc switch
            {
                Ok when text is not null => (true, $"the Gate's journal of {reference}", text),
                -1 => (false, "kiln.gate is not running here (a Kiln without the Gate, or it did not start): no journal", null),
                2 => (false, $"{reference}: no such registry, field or key the Gate knows (kiln.gate journal_json: not found)", null),
                3 => (false, $"{reference}: the field's binder gives no journal here (kiln.gate journal_json: unavailable)", null),
                _ => (false, $"{reference}: kiln.gate journal_json answered {rc}", null),
            };
        }
        if (args.Length == 2 && args[1] == "report")
        {
            var (rc, text) = report();
            return rc == Ok && text is not null
                ? (true, "the Gate's report", text)
                : (false, rc == -1 ? "kiln.gate is not running here: no report" : $"kiln.gate report_json answered {rc}", null);
        }
        throw new ArgumentException("gate takes: gate show <registry>[<key>].<field> | gate report");
    }
}
