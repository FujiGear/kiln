// SPDX-License-Identifier: MIT
// A fake of what Kiln's one reader asks kiln.content (Kiln.Api's RegistryReads, dev.32 round 3 G3): kiln.registry's status
// and registry.json's field rows, and kiln.registry.view's reads and selects. Shared source: each test project that tests a
// reader of Kiln's links it (Compile Include), as ItemsStorageFake.cs is shared. Install it with RegistryReads.Override.
using System.Text.Json.Nodes;

namespace Kiln;

internal sealed class RegistryReadsFake : RegistryReads.IBackend
{
    private readonly object _lock = new();
    private readonly List<JsonObject> _rows = [];
    private readonly Dictionary<(string View, string Id, string Field), (int Rc, string Text)> _reads = [];
    private readonly Dictionary<string, string[]> _selects = new(StringComparer.Ordinal);
    private readonly Dictionary<(string View, string Selector), string[]> _named = [];

    /// <summary>kiln.registry's phase (4: START, 5: WORLDLOAD; below 4 the registry has not ended its stage).</summary>
    public uint Phase = RegistryReads.PhaseStart;
    /// <summary>kiln.registry's generation.</summary>
    public ulong Generation = 1;
    /// <summary>false: there is no kiln.registry here.</summary>
    public bool Present = true;
    /// <summary>registry.json's "truncated.fields".</summary>
    public long Truncated;
    /// <summary>kiln.registry status' report number (0.2.0-dev.32); null: an older Kiln that does not say (readers recheck).</summary>
    public ulong? ReportSequence;
    /// <summary>How many times registry.json was read.</summary>
    public int Reports;
    /// <summary>How many selects were asked (a reader of an advanced view lists its entries with one).</summary>
    public int Selects;

    /// <summary>A row of registry.json: a field a writer changed, and its result.</summary>
    public RegistryReadsFake Row(string registry, string id, string field, JsonNode? result, bool raw = false)
    {
        lock (_lock)
        {
            var row = new JsonObject { ["registry"] = registry, ["id"] = id, ["field"] = field, ["applies"] = "now", ["result"] = result?.DeepClone(), ["winner"] = "test" };
            if (raw) row["raw"] = true;
            _rows.Add(row);
        }
        return this;
    }

    /// <summary>Takes every row away (a generation without changes).</summary>
    public RegistryReadsFake ClearRows()
    {
        lock (_lock) _rows.Clear();
        return this;
    }

    /// <summary>A view read's answer (a value; rc 0) or refusal (rc and reason).</summary>
    public RegistryReadsFake Value(string view, string id, string field, JsonNode? value)
    {
        lock (_lock)
        {
            _reads[(view, id, field)] = (RegistryReads.Ok, value?.ToJsonString() ?? "null");
            _wholes.Remove((view, id, field));
            _listings.Remove(view);
        }
        return this;
    }

    /// <summary>A view read's refusal.</summary>
    public RegistryReadsFake Refuse(string view, string id, string field, int rc, string reason)
    {
        lock (_lock)
        {
            _reads[(view, id, field)] = (rc, reason);
            _wholes.Remove((view, id, field));
            _listings.Remove(view);
        }
        return this;
    }

    /// <summary>A field no entry of a view reads on this build (a kind the view has no name for, no such field): a batch
    /// answers it in its top-level "refused", every entry's value null (kindred-api).</summary>
    public RegistryReadsFake RefuseField(string view, string field, string reason)
    {
        lock (_lock) _refusedFields[(view, field)] = reason;
        return this;
    }

    private readonly Dictionary<(string View, string Field), string> _refusedFields = [];

    /// <summary>The ids "*" selects in a view.</summary>
    public RegistryReadsFake Entries(string view, params string[] ids)
    {
        lock (_lock)
        {
            _selects[view] = ids;
            _listings.Remove(view);
        }
        return this;
    }

    /// <summary>The ids a debug-name selector names in a view (a view matches a name case-insensitively: every entry of it).</summary>
    public RegistryReadsFake Named(string view, string name, params string[] ids)
    {
        lock (_lock)
        {
            _named[(view, name.ToLowerInvariant())] = ids;
            _listings.Remove(view);
        }
        return this;
    }

    /// <summary>A select's refusal in a view (the views not open here, a view the build lacks).</summary>
    public RegistryReadsFake RefuseSelect(string view, int rc, string reason)
    {
        lock (_lock) _selectRefusals[view] = (rc, reason);
        return this;
    }

    private readonly Dictionary<string, (int Rc, string Reason)> _selectRefusals = new(StringComparer.Ordinal);

    /// <summary>How many reads, selects and batches were asked (a reader's cost in a test), and the selectors asked.</summary>
    public int Asked;
    public readonly List<string> AskedSelects = [];

    /// <summary>How many batches (read_many_json) were asked, and their entries and fields in all.</summary>
    public int Batches, BatchEntries, BatchFields;

    /// <summary>false: this fake has no read_many_json (an older kiln.registry.view): a batch is refused.</summary>
    public bool Many = true;

    public bool Status(out uint phase, out ulong generation, out uint edits)
    {
        lock (_lock)
        {
            (phase, generation, edits) = (Phase, Generation, (uint)_rows.Count);
            return Present;
        }
    }

    public bool ReportNumber(out ulong report)
    {
        lock (_lock)
        {
            report = ReportSequence ?? 0;
            return ReportSequence.HasValue;
        }
    }

    public int Report(out string json)
    {
        lock (_lock)
        {
            Reports++;
            var fields = new JsonArray();
            foreach (var r in _rows) fields.Add(r.DeepClone());
            json = new JsonObject
            {
                ["format"] = 1, ["generation"] = Generation, ["fields"] = fields,
                ["truncated"] = new JsonObject { ["fields"] = Truncated },
            }.ToJsonString();
            return RegistryReads.Ok;
        }
    }

    public int Read(string view, string id, string field, out string text)
    {
        lock (_lock)
        {
            Asked++;
            return ReadOne(view, id, field, out text);
        }
    }

    // A field's answer: as the test gave it, else (fix-views-perf) one derived from a list the test gave whole, as the views derive
    // it: "<list>[]" the list, "<list>[].<member>" a column (each element's flat key, null where it lacks it), "<list>[].$kind" each
    // element's kind, "<list>[<i>]" one element, "<list>[<i>].<member>" its member.
    private int ReadOne(string view, string id, string field, out string text)
    {
        if (_reads.TryGetValue((view, id, field), out var r))
        {
            text = r.Text;
            return r.Rc;
        }
        var open = field.LastIndexOf('[');
        var close = open < 0 ? -1 : field.IndexOf(']', open);
        if (open > 0 && close > open && Whole(view, id, field[..open]) is { } list)
        {
            var inner = field[(open + 1)..close];
            var rest = field[(close + 1)..];
            if ((rest.Length == 0 || rest[0] == '.') && (inner.Length == 0 || inner.All(char.IsAsciiDigit)))
            {
                var member = rest.TrimStart('.');
                static JsonNode? Of(JsonNode? e, string member, out bool has)
                {
                    has = true;
                    if (member.Length == 0) return e?.DeepClone();
                    if (e is JsonObject o && o.TryGetPropertyValue(member, out var v)) return v?.DeepClone();
                    has = false;
                    return null;
                }
                if (inner.Length == 0)
                {
                    text = new JsonArray([.. list.Select(e => Of(e, member, out _))]).ToJsonString();
                    return RegistryReads.Ok;
                }
                var i = int.Parse(inner, System.Globalization.CultureInfo.InvariantCulture);
                var has = false;
                var value = i < list.Count ? Of(list[i], member, out has) : null;
                if (has)
                {
                    text = value?.ToJsonString() ?? "null";
                    return RegistryReads.Ok;
                }
                text = $"{view}[{id}].{field}: this entry has no value of it on this game build";
                return RegistryReads.Unavailable;
            }
        }
        text = $"{view}[{id}].{field}: not in the fake";
        return RegistryReads.NotFound;
    }

    private readonly Dictionary<(string, string, string), JsonArray?> _wholes = [];

    private JsonArray? Whole(string view, string id, string field)
    {
        if (!_reads.TryGetValue((view, id, field), out var r) || r.Rc != RegistryReads.Ok) return null;
        if (!_wholes.TryGetValue((view, id, field), out var a)) _wholes[(view, id, field)] = a = JsonNode.Parse(r.Text) as JsonArray;
        return a;
    }

    public int ReadMany(string view, string request, out string text)
    {
        lock (_lock)
        {
            Asked++;
            Batches++;
            if (!Many)
            {
                text = "this kiln.registry.view reads one field a call (no read_many_json: older than 0.2.0-dev.32)";
                return RegistryReads.Unavailable;
            }
            if (_selectRefusals.TryGetValue(view, out var refusedView))
            {
                text = refusedView.Reason;
                return refusedView.Rc;
            }
            var req = JsonNode.Parse(request)!.AsObject();
            var fields = req["fields"]!.AsArray().Select(f => f!.GetValue<string>()).ToArray();
            var reasons = req["reasons"]?.GetValue<bool>() ?? true;
            var asked = new List<(string Asked, string? Id)>();
            if (req["ids"] is JsonValue sel && sel.TryGetValue(out string? selector))
            {
                foreach (var id in EveryId(view))
                    if (selector == "*" || id == selector) asked.Add((id, id));
            }
            else
            {
                foreach (var x in req["ids"]!.AsArray())
                {
                    var s = x!.GetValue<string>();
                    if (s.StartsWith("guid:", StringComparison.OrdinalIgnoreCase))
                        asked.Add((s, _named.TryGetValue((view, s.ToLowerInvariant()), out var n) && n.Length > 0 ? n[0] : null));
                    else asked.Add((s, ListingOf(view).Known.Contains(s) ? s : null));
                }
            }
            BatchEntries += asked.Count;
            BatchFields += asked.Count * fields.Length;
            var entries = new JsonArray();
            foreach (var (a, id) in asked)
            {
                if (id is null)
                {
                    entries.Add(new JsonObject { ["id"] = a, ["missing"] = $"{view} has no entry {a} on this game build" });
                    continue;
                }
                var values = new JsonArray();
                var no = new JsonArray();
                var why = new JsonObject();
                for (var k = 0; k < fields.Length; k++)
                {
                    if (_refusedFields.ContainsKey((view, fields[k]))) values.Add(null);   // in the top-level "refused"
                    else if (ReadOne(view, id, fields[k], out var t) == RegistryReads.Ok) values.Add(JsonNode.Parse(t));
                    else
                    {
                        values.Add(null);
                        no.Add(k);
                        if (reasons) why[k.ToString(System.Globalization.CultureInfo.InvariantCulture)] = t;
                    }
                }
                var e = new JsonObject { ["id"] = id };
                if (GuidOf(view, id) is { } g) e["guid"] = g;
                e["values"] = values;
                if (no.Count > 0) e["refused"] = no;
                if (why.Count > 0) e["reasons"] = why;
                entries.Add(e);
            }
            var answer = new JsonObject { ["view"] = view, ["fields"] = new JsonArray([.. fields.Select(f => (JsonNode?)f)]) };
            var everywhere = new JsonObject();
            for (var k = 0; k < fields.Length; k++)
                if (_refusedFields.TryGetValue((view, fields[k]), out var reason))
                    everywhere[k.ToString(System.Globalization.CultureInfo.InvariantCulture)] = reason;
            if (everywhere.Count > 0) answer["refused"] = everywhere;
            answer["entries"] = entries;
            text = answer.ToJsonString();
            return RegistryReads.Ok;
        }
    }

    // a view's entries: the ids "*" selects when the test named them (Entries), else every id a guid: selector names, in the order
    // they were added, then every other id a value was given for; and each id's GUID (its guid: selector). Kept per view until
    // the test changes the fake.
    private sealed record Listing(List<string> Ids, HashSet<string> Known, Dictionary<string, string> Guids);
    private readonly Dictionary<string, Listing> _listings = new(StringComparer.Ordinal);

    private Listing ListingOf(string view)
    {
        if (_listings.TryGetValue(view, out var l)) return l;
        var all = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var guids = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var ((v, sel), named) in _named)
            if (v == view && sel.StartsWith("guid:", StringComparison.Ordinal))
                foreach (var n in named)
                {
                    guids.TryAdd(n, sel[5..]);
                    if (seen.Add(n)) all.Add(n);
                }
        if (_selects.TryGetValue(view, out var given)) all = [.. given];
        else
            foreach (var (v, id, _) in _reads.Keys)
                if (v == view && seen.Add(id)) all.Add(id);
        return _listings[view] = new Listing(all, [.. all], guids);
    }

    private List<string> EveryId(string view) => ListingOf(view).Ids;

    private string? GuidOf(string view, string id) => ListingOf(view).Guids.GetValueOrDefault(id);

    public int Select(string view, string selector, out string text)
    {
        lock (_lock)
        {
            Selects++;
            Asked++;
            AskedSelects.Add(selector);
            if (_selectRefusals.TryGetValue(view, out var refused))
            {
                text = refused.Reason;
                return refused.Rc;
            }
            if (_named.TryGetValue((view, selector.ToLowerInvariant()), out var named))
            {
                text = new JsonArray(named.Select(i => (JsonNode?)JsonValue.Create(i)).ToArray()).ToJsonString();
                return RegistryReads.Ok;
            }
            if (!_selects.TryGetValue(view, out var ids))
            {
                text = $"there is no view {view} in the fake";
                return RegistryReads.NotFound;
            }
            text = new JsonArray(ids.Where(i => selector == "*" || i == selector).Select(i => (JsonNode?)JsonValue.Create(i)).ToArray()).ToJsonString();
            return RegistryReads.Ok;
        }
    }
}
