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
        lock (_lock) _reads[(view, id, field)] = (RegistryReads.Ok, value?.ToJsonString() ?? "null");
        return this;
    }

    /// <summary>A view read's refusal.</summary>
    public RegistryReadsFake Refuse(string view, string id, string field, int rc, string reason)
    {
        lock (_lock) _reads[(view, id, field)] = (rc, reason);
        return this;
    }

    /// <summary>The ids "*" selects in a view.</summary>
    public RegistryReadsFake Entries(string view, params string[] ids)
    {
        lock (_lock) _selects[view] = ids;
        return this;
    }

    /// <summary>The ids a debug-name selector names in a view (a view matches a name case-insensitively: every entry of it).</summary>
    public RegistryReadsFake Named(string view, string name, params string[] ids)
    {
        lock (_lock) _named[(view, name.ToLowerInvariant())] = ids;
        return this;
    }

    /// <summary>A select's refusal in a view (the views not open here, a view the build lacks).</summary>
    public RegistryReadsFake RefuseSelect(string view, int rc, string reason)
    {
        lock (_lock) _selectRefusals[view] = (rc, reason);
        return this;
    }

    private readonly Dictionary<string, (int Rc, string Reason)> _selectRefusals = new(StringComparer.Ordinal);

    /// <summary>How many reads and selects were asked (a reader's cost in a test), and the selectors asked.</summary>
    public int Asked;
    public readonly List<string> AskedSelects = [];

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
            if (_reads.TryGetValue((view, id, field), out var r))
            {
                text = r.Text;
                return r.Rc;
            }
            text = $"{view}[{id}].{field}: not in the fake";
            return RegistryReads.NotFound;
        }
    }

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
