// SPDX-License-Identifier: MIT
// The answer of one RegistryReads.AdvancedMany call (kiln.registry.view read_many_json, kiln_registry_view.h; fix-views-perf,
// dev.32), parsed once: each entry's values are JsonElements of the one parsed answer, so a batch of thousands of entries costs
// one parse, not one per value (the world progress index parsed each of ~110k answers on its own).
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln;

/// <summary>Many fields of many entries of a view, as one read_many_json call answered them.</summary>
internal sealed class ViewBatch
{
    private ViewBatch(List<Row> rows, Dictionary<int, string> refused)
    {
        Rows = rows;
        Refused = refused;
    }

    /// <summary>The entries, in the order asked (every entry in the view's order for "*").</summary>
    public IReadOnlyList<Row> Rows { get; }

    /// <summary>The fields no entry reads on this build (no such field, a malformed path, a kind the view cannot read), by their
    /// index in the request, with the reason.</summary>
    public IReadOnlyDictionary<int, string> Refused { get; }

    /// <summary>One entry of the answer.</summary>
    internal sealed class Row
    {
        private readonly JsonElement[] _values;
        private readonly bool[] _ok;
        private readonly Dictionary<int, string>? _reasons;
        private readonly IReadOnlyDictionary<int, string> _refused;

        internal Row(string id, string? guid, string? missing, JsonElement[] values, bool[] ok, Dictionary<int, string>? reasons,
            IReadOnlyDictionary<int, string> refused)
        {
            Id = id;
            Guid = guid;
            Missing = missing;
            _values = values;
            _ok = ok;
            _reasons = reasons;
            _refused = refused;
        }

        /// <summary>The entry's Kiln id (as asked when it is missing).</summary>
        public string Id { get; }

        /// <summary>The resource's GUID text (advanced views), or null.</summary>
        public string? Guid { get; }

        /// <summary>Why the view has no such entry; null when it has.</summary>
        public string? Missing { get; }

        /// <summary>Field <paramref name="k"/>'s value (a null value is JsonValueKind.Null); false when the entry has no value of
        /// it (or there is no such entry).</summary>
        public bool TryGet(int k, out JsonElement value)
        {
            if (k >= 0 && k < _ok.Length && _ok[k])
            {
                value = _values[k];
                return true;
            }
            value = default;
            return false;
        }

        /// <summary>Field <paramref name="k"/>'s value as a node (null for a null value), or null when refused. The node is a view
        /// of the parsed answer (no copy).</summary>
        public JsonNode? Node(int k) => TryGet(k, out var v) ? NodeOf(v) : null;

        /// <summary>Why field <paramref name="k"/> has no value here (when the call asked for reasons), or null.</summary>
        public string? Reason(int k) => _refused.TryGetValue(k, out var r) ? r : _reasons is not null && _reasons.TryGetValue(k, out var s) ? s : Missing;
    }

    /// <summary>A value of the answer as a node, without a copy (null for a null value).</summary>
    internal static JsonNode? NodeOf(JsonElement e) => e.ValueKind switch
    {
        JsonValueKind.Object => JsonObject.Create(e),
        JsonValueKind.Array => JsonArray.Create(e),
        JsonValueKind.Null or JsonValueKind.Undefined => null,
        _ => JsonValue.Create(e),
    };

    /// <summary>Parses one answer of <paramref name="fields"/> fields. The document is never disposed: the rows' values are
    /// views of it, and the GC takes it with them.</summary>
    internal static ViewBatch Parse(string text, int fields) => Of(JsonDocument.Parse(text).RootElement, fields);

    /// <summary>The same, of the UTF-8 answer (the native table's buffer: no copy into text and back).</summary>
    internal static ViewBatch Parse(ReadOnlyMemory<byte> utf8, int fields) => Of(JsonDocument.Parse(utf8).RootElement, fields);

    private static ViewBatch Of(JsonElement root, int fields)
    {
        var refused = new Dictionary<int, string>();
        if (root.TryGetProperty("refused", out var every))
            foreach (var p in every.EnumerateObject())
                refused[int.Parse(p.Name, CultureInfo.InvariantCulture)] = p.Value.GetString() ?? "";
        var rows = new List<Row>();
        foreach (var e in root.GetProperty("entries").EnumerateArray())
        {
            var id = e.GetProperty("id").GetString() ?? "";
            if (e.TryGetProperty("missing", out var missing))
            {
                rows.Add(new Row(id, null, missing.GetString() ?? "", [], [], null, refused));
                continue;
            }
            var guid = e.TryGetProperty("guid", out var g) ? g.GetString() : null;
            var values = new JsonElement[fields];
            var ok = new bool[fields];
            var k = 0;
            foreach (var v in e.GetProperty("values").EnumerateArray())
            {
                if (k < fields)
                {
                    values[k] = v;
                    ok[k] = !refused.ContainsKey(k);
                }
                k++;
            }
            if (k != fields) throw new FormatException($"{id}: {k} values for {fields} fields");
            if (e.TryGetProperty("refused", out var no))
                foreach (var x in no.EnumerateArray())
                    if (x.TryGetInt32(out var i) && i >= 0 && i < fields) ok[i] = false;
            Dictionary<int, string>? reasons = null;
            if (e.TryGetProperty("reasons", out var why))
            {
                reasons = [];
                foreach (var p in why.EnumerateObject()) reasons[int.Parse(p.Name, CultureInfo.InvariantCulture)] = p.Value.GetString() ?? "";
            }
            rows.Add(new Row(id, guid, null, values, ok, reasons, refused));
        }
        return new ViewBatch(rows, refused);
    }
}
