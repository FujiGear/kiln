// SPDX-License-Identifier: MIT
// The Conflicts page's model (lane C4, plate 05; DESIGN.md: "Conflicts -> The Gate. Group overlapping edits by named
// record, show contributors in applied order, and identify the effective writer and value."), without drawing: the
// registry report (kiln.registry report_json, the body of kiln/state/registry.json, docs/kiln/services/gate.md "The
// report") read into the records two or more mods change, by name: the entry's name, the field in words, the mods by their
// names in the order they applied, which one is in effect, its value, and why. The raw place ("items[game:x].maxStack")
// is kept for the raw-ID view only. Pure: the tests give report texts and names of their own. Any thread.
using System.Globalization;
using System.Text.Json;

#pragma warning disable KILNX033 // the redesign's own use of its experimental surface (tones, hint actions)

namespace Kiln;

/// <summary>One change of a record, in applied order.</summary>
/// <param name="Who">The mod (or other writer) by name.</param>
/// <param name="WhoId">Its id as the report names it (the raw-ID view).</param>
/// <param name="Value">The value it set, in words; "" when the report gives none (a live hold).</param>
/// <param name="Effective">This change is the one in effect.</param>
/// <param name="BeforeKiln">The value from before Kiln (an archive row: a package's start-up pass, below every Kiln writer), shown in
/// the history as that, never as an owner of the record.</param>
internal readonly record struct GateChange(string Who, string WhoId, string Value, bool Effective, bool BeforeKiln = false);

/// <summary>A record two or more mods change (the value from before Kiln is no mod: compose.cpp note_row).</summary>
/// <param name="Area">What kind of record, in words (the registry: "Items", "Balance").</param>
/// <param name="Title">The entry's name and the field in words ("Wood logs · Max stack").</param>
/// <param name="Changes">Every change in applied order (the effective one last, as the registry applies them).</param>
/// <param name="Result">The value in effect, in words ("" for a live value).</param>
/// <param name="Why">Why that value is the one in effect.</param>
/// <param name="Raw">The report's place of the field ("balance[game:balance].altarsPerFlameLevel").</param>
/// <param name="Live">A live value (the Gate's holds on world state), not a definition.</param>
/// <param name="Detail">The registry's own sentence about the overlap (developer words, shown with the raw place), or "".</param>
internal sealed record GateRecord(string Area, string Title, IReadOnlyList<GateChange> Changes, string Result, string Why, string Raw, bool Live,
    string Detail = "")
{
    /// <summary>The mods' names (each once, in applied order; the value from before Kiln left out).</summary>
    public IEnumerable<string> Mods => Changes.Where(c => !c.BeforeKiln).Select(c => c.Who).Distinct();

    /// <summary>The mods' names joined for a card's second line, the one applied last (in effect) first (plate 05; made once).</summary>
    public string ModsLine { get; } = string.Join("  ·  ", Enumerable.Reverse(Changes).Where(c => !c.BeforeKiln).Select(c => c.Who).Distinct());

    /// <summary>How many of the changes are mods' (the value from before Kiln left out).</summary>
    public int ModChanges { get; } = Changes.Count(c => !c.BeforeKiln);

    /// <summary>The effective change, or null (live values compose).</summary>
    public GateChange? Winner => Changes.Any(c => c.Effective) ? Changes.Last(c => c.Effective) : null;
}

/// <summary>Reads a registry report into the Conflicts page's records.</summary>
internal static class ConflictsModel
{
    /// <summary>The most records the page lists.</summary>
    public const int MaxRecords = 500;

    /// <summary>The records of <paramref name="json"/> with changes from two or more owners (or a line of the report's own
    /// conflicts[]): definitions first (in the report's order), then live values. The value from before Kiln (an archive row, or a
    /// replayed package's value standing in for one) is no owner, as in the native rule (compose.cpp note_row). <paramref name="modName"/> names a mod id the catalog knows (null: the id in words).
    /// Null when the text is not a report this reads.</summary>
    public static IReadOnlyList<GateRecord>? Read(string json, Func<string, string?> modName)
    {
        JsonDocument doc;
        try
        {
            doc = JsonDocument.Parse(json, new JsonDocumentOptions { MaxDepth = 64 });
        }
        catch (JsonException)
        {
            return null;
        }
        using (doc)
        {
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return null;
            var reasons = Reasons(root);
            var list = new List<GateRecord>();
            if (root.TryGetProperty("fields", out var fields) && fields.ValueKind == JsonValueKind.Array)
                foreach (var f in fields.EnumerateArray())
                {
                    if (list.Count >= MaxRecords) break;
                    if (Field(f, reasons, modName) is { } r) list.Add(r);
                }
            if (root.TryGetProperty("instance", out var live) && live.ValueKind == JsonValueKind.Array)
                foreach (var f in live.EnumerateArray())
                {
                    if (list.Count >= MaxRecords) break;
                    if (Live(f, modName) is { } r) list.Add(r);
                }
            return list;
        }
    }

    // conflicts[]: the registry's own words about a field's overlap (developer words: the raw view), by the field's place
    private static Dictionary<string, string> Reasons(JsonElement root)
    {
        var d = new Dictionary<string, string>(StringComparer.Ordinal);
        if (!root.TryGetProperty("conflicts", out var c) || c.ValueKind != JsonValueKind.Array) return d;
        foreach (var x in c.EnumerateArray())
        {
            if (x.ValueKind != JsonValueKind.Object || (x.TryGetProperty("raw", out var raw) && raw.ValueKind == JsonValueKind.True)) continue;
            if (Str(x, "field") is { } field && Str(x, "text") is { Length: > 0 } text) d.TryAdd(field, Clean(text));
        }
        return d;
    }

    private static GateRecord? Field(JsonElement f, Dictionary<string, string> reasons, Func<string, string?> modName)
    {
        if (f.ValueKind != JsonValueKind.Object) return null;
        // the raw tier (an Advanced member path, a raw map key) names no player-facing field
        if (f.TryGetProperty("raw", out var raw) && raw.ValueKind == JsonValueKind.True) return null;
        if (Str(f, "registry") is not { Length: > 0 } registry || Str(f, "id") is not { Length: > 0 } id || Str(f, "field") is not { Length: > 0 } field)
            return null;
        if (!f.TryGetProperty("writers", out var ws) || ws.ValueKind != JsonValueKind.Array) return null;
        var writers = ws.EnumerateArray().Where(w => w.ValueKind == JsonValueKind.Object).ToArray();
        var place = registry + "[" + id + "]." + field;
        // the archive's rows are the value from before Kiln (a hosted journal past its time limit puts its unnamed bucket on
        // every field of the entry): never another writer, so never an overlap on their own (HadToRegister, 32.3)
        var owners = writers.Where(w => !BeforeKiln(w)).Select(Owner).Where(o => o.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).Count();
        if (owners < 2 && !reasons.ContainsKey(place)) return null;
        var winner = f.TryGetProperty("winner", out var win) && win.ValueKind == JsonValueKind.String ? win.GetString() : null;
        // the effective change: the writer the report names the winner, else the last applied
        var at = -1;
        for (var i = writers.Length - 1; i >= 0 && winner is not null; i--)
            if (Str(writers[i], "who") == winner || Str(writers[i], "mod") == winner)
            {
                at = i;
                break;
            }
        if (winner is not null && at < 0) at = writers.Length - 1;
        var changes = new List<GateChange>(writers.Length);
        for (var i = 0; i < writers.Length; i++)
        {
            var w = writers[i];
            var who = Owner(w);
            var value = w.TryGetProperty("value", out var v) ? Value(v) : w.TryGetProperty("op", out var op) ? Value(op) : "";
            changes.Add(new GateChange(Name(who, modName), who, value, i == at, BeforeKiln(w)));
        }
        var entry = Str(f, "displayName") is { Length: > 0 } dn ? Clean(dn) : TextFit.Humanize(id);
        var fieldWords = FieldWords(field);
        var title = string.Equals(entry, fieldWords, StringComparison.CurrentCultureIgnoreCase) ? entry : entry + " · " + fieldWords;
        var result = f.TryGetProperty("result", out var res) ? Value(res) : "";
        var why = winner is null ? KilnText.T("conflictspage.why.base")
            : KilnText.T("conflictspage.why.order", ("mod", at >= 0 ? changes[at].Who : ""));
        return new GateRecord(TextFit.Humanize(registry), title, changes, result, why, place, false, reasons.GetValueOrDefault(place, ""));
    }

    // instance[]: a live field (the Gate's holds and writes on world state) two or more mods write; they compose in load order
    private static GateRecord? Live(JsonElement f, Func<string, string?> modName)
    {
        if (f.ValueKind != JsonValueKind.Object || Str(f, "registry") is not { Length: > 0 } registry || Str(f, "field") is not { Length: > 0 } field)
            return null;
        if (!f.TryGetProperty("writers", out var ws) || ws.ValueKind != JsonValueKind.Array) return null;
        var whos = ws.EnumerateArray().Where(w => w.ValueKind == JsonValueKind.Object).Select(w => Str(w, "who") ?? "").Where(w => w.Length > 0)
            .Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        if (whos.Length < 2) return null;
        var changes = whos.Select(w => new GateChange(Name(w, modName), w, "", false)).ToArray();
        return new GateRecord(KilnText.T("conflictspage.live_area", ("area", TextFit.Humanize(registry))), FieldWords(field), changes, "",
            KilnText.T("conflictspage.why.live"), registry + "." + field, true);
    }

    // a row of the value from before Kiln: the archive's (a package's start-up pass, report.cpp "archiveWriter"), or a replayed
    // package's recorded value standing in for it ("standIn"); compose.cpp note_row counts neither as another writer
    private static bool BeforeKiln(JsonElement w) =>
        Str(w, "kind") == "archiveWriter" || (w.TryGetProperty("standIn", out var si) && si.ValueKind == JsonValueKind.True);

    // a writer's owner: its mod's id, else the report's who (a package, a loader's sub-owner)
    private static string Owner(JsonElement w) => Str(w, "mod") is { Length: > 0 } m ? m : Str(w, "who") ?? "";

    /// <summary>A writer in words: a mod the catalog knows by its name; a package of another loader by its id and the loader; the
    /// unnamed start-up pass of a loader ("shroudforge-hosted:unattributed", archive_journal.h) in a sentence; anything else its id
    /// in words.</summary>
    public static string Name(string who, Func<string, string?> modName)
    {
        if (who.Length == 0) return KilnText.T("conflictspage.game");
        var id = who;
        var slash = id.IndexOf('/');
        if (slash > 0) id = id[..slash];  // "more-flame-altars/altars": the mod and its patch
        var colon = id.IndexOf(':');
        if (colon > 0)
        {
            var kind = id[..colon];
            var rest = id[(colon + 1)..];
            if (rest == "unattributed")
                return kind switch
                {
                    "shroudforge-hosted" or "shroudforge" or "sfi" => KilnText.T("conflictspage.unattributed.shroudforge"),
                    "kiln-eml" or "eml" => KilnText.T("conflictspage.unattributed.eml"),
                    _ => KilnText.T("conflictspage.unattributed.other", ("loader", Loader(kind))),
                };
            if (kind is "mod" or "kiln" && modName(rest) is { } n0) return n0;
            if (modName(rest) is { } n1) return n1;
            return kind switch
            {
                "shroudforge" or "sfi" or "shroudforge-hosted" => KilnText.T("conflictspage.package", ("name", TextFit.Humanize(rest)), ("loader", "ShroudForge")),
                "eml" or "kiln-eml" => KilnText.T("conflictspage.package", ("name", TextFit.Humanize(rest)), ("loader", "EML")),
                "emf" => KilnText.T("conflictspage.package", ("name", TextFit.Humanize(rest)), ("loader", "EMF")),
                "service" => KilnText.T("conflictspage.kiln_service", ("name", TextFit.Humanize(rest.Replace(".dll", "").Replace("kiln-", "")))),
                _ => TextFit.Humanize(rest),
            };
        }
        return modName(id) ?? TextFit.Humanize(id);
    }

    // a loader's name from a writer kind: "emf" -> "EMF", "kiln-xyz-hosted" -> "Xyz"
    private static string Loader(string kind)
    {
        var k = kind;
        if (k.StartsWith("kiln-", StringComparison.Ordinal)) k = k[5..];
        if (k.EndsWith("-hosted", StringComparison.Ordinal)) k = k[..^7];
        return k switch
        {
            "emf" => "EMF",
            "eml" => "EML",
            "shroudforge" or "sfi" => "ShroudForge",
            "" => TextFit.Humanize(kind),
            _ => TextFit.Humanize(k),
        };
    }

    /// <summary>A field path in words: "altarsPerFlameLevel" -> "Altars per flame level"; "entries[3].chance" -> "Entries 4 ·
    /// chance".</summary>
    public static string FieldWords(string field)
    {
        var parts = field.Split('.', StringSplitOptions.RemoveEmptyEntries);
        var words = new List<string>(parts.Length);
        foreach (var p in parts)
        {
            var name = p;
            string? index = null;
            var b = p.IndexOf('[');
            if (b > 0 && p.EndsWith(']'))
            {
                name = p[..b];
                var inner = p[(b + 1)..^1];
                index = int.TryParse(inner, NumberStyles.None, CultureInfo.InvariantCulture, out var n) ? (n + 1).ToString(CultureInfo.CurrentCulture) : null;
            }
            var w = TextFit.Humanize(name);
            if (words.Count > 0) w = w.ToLower(CultureInfo.CurrentCulture);
            words.Add(index is null ? w : w + " " + index);
        }
        return string.Join(" · ", words);
    }

    /// <summary>A report value in words: a number, a word, On / Off, a short list, or how many values a long one has.</summary>
    public static string Value(JsonElement v)
    {
        switch (v.ValueKind)
        {
            case JsonValueKind.Number:
                return v.TryGetDouble(out var d) ? Num(d) : v.GetRawText();
            case JsonValueKind.String:
                return Clean(v.GetString() ?? "");
            case JsonValueKind.True:
                return KilnText.T("conflictspage.on");
            case JsonValueKind.False:
                return KilnText.T("conflictspage.off");
            case JsonValueKind.Null:
                return KilnText.T("conflictspage.none_value");
            case JsonValueKind.Array:
                var n = v.GetArrayLength();
                if (n == 0) return KilnText.T("conflictspage.empty_list");
                if (n <= 4 && v.EnumerateArray().All(x => x.ValueKind is JsonValueKind.Number or JsonValueKind.String or JsonValueKind.True or JsonValueKind.False))
                    return string.Join(", ", v.EnumerateArray().Select(Value));
                var first = v.EnumerateArray().First();
                return first.ValueKind is JsonValueKind.Number or JsonValueKind.String
                    ? KilnText.T("conflictspage.list_from", ("first", Value(first)), ("count", n))
                    : KilnText.Plural("conflictspage.list", n);
            case JsonValueKind.Object:
                return KilnText.Plural("conflictspage.record", v.EnumerateObject().Count());
            default:
                return "";
        }
    }

    private static string Num(double d) =>
        Math.Abs(d - Math.Round(d)) < 1e-9 && Math.Abs(d) < 1e15 ? ((long)Math.Round(d)).ToString(CultureInfo.CurrentCulture)
                                                                   : d.ToString("0.###", CultureInfo.CurrentCulture);

    private static string? Str(JsonElement o, string name) =>
        o.ValueKind == JsonValueKind.Object && o.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() : null;

    // control characters out, and a native detail (an address) hidden, as the launcher's report reader does
    internal static string Clean(string s)
    {
        if (s.Length > 400) s = s[..400] + "…";
        var sb = new System.Text.StringBuilder(s.Length);
        foreach (var ch in s)
            if (!char.IsControl(ch) && ch is not ('​' or '‎' or '‏' or '‪' or '‫' or '‬' or '‭' or '‮' or '﻿'))
                sb.Append(ch);
        return System.Text.RegularExpressions.Regex.Replace(sb.ToString(), @"(?<!\.)\b0x[\da-fA-F]{6,}\b", "…");
    }
}
