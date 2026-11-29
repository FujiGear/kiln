// SPDX-License-Identifier: MIT
// The declared registries' field rows at run time (kiln.registry.declared list_json): RegistrySchema.Find and
// RegistryStage.Entries take a declared registry's fields as they take the generated ones, so a mod edits "<mod>:<name>"
// through RegistryStage.Entries in OnRegistry with the same typed checks. A declared field has no permanent id: its row's
// id is negative and stands for this process only (field ids of declared registries are never written anywhere).
using System.Text.Json.Nodes;

namespace Kiln.Registry;

internal static class DeclaredSchemas
{
    private static readonly object Gate = new();
    private static Dictionary<string, RegistryFieldSpec>? _byField;
    private static Dictionary<int, RegistryFieldSpec>? _byId;
    private static HashSet<string>? _names;
    private static string _text = "";

    /// <summary>Tests: a list_json document instead of the native table's.</summary>
    internal static string? TestList;

    // The rows are read once and again only when a name they lack is asked for (a declaration made after the first read).
    internal static bool Has(string registry) => Load(false).Names.Contains(registry) || Load(true).Names.Contains(registry);
    internal static RegistryFieldSpec? Find(string qualified)
    {
        if (Load(false).ByField.TryGetValue(qualified, out var f)) return f;
        var colon = qualified.IndexOf(':');
        var dot = colon < 0 ? -1 : qualified.IndexOf('.', colon);
        if (dot < 0 || Load(false).Names.Contains(qualified[..dot])) return null;
        return Load(true).ByField.GetValueOrDefault(qualified);
    }
    internal static RegistryFieldSpec? ById(int id) => Load(false).ById.GetValueOrDefault(id);
    internal static IReadOnlyCollection<string> Names => Load(true).Names;

    internal static void Reset()
    {
        lock (Gate) { _byField = null; _byId = null; _names = null; _text = ""; }
    }

    private static (Dictionary<string, RegistryFieldSpec> ByField, Dictionary<int, RegistryFieldSpec> ById, HashSet<string> Names) Load(bool refresh)
    {
        lock (Gate)
            if (_byField is not null && !refresh) return (_byField, _byId!, _names!);
        var text = TestList ?? DeclaredNative.Backend()?.List().Text ?? "";
        lock (Gate)
        {
            if (_byField is not null && text == _text) return (_byField, _byId!, _names!);
            var byField = new Dictionary<string, RegistryFieldSpec>(StringComparer.Ordinal);
            var byId = new Dictionary<int, RegistryFieldSpec>();
            var names = new HashSet<string>(StringComparer.Ordinal);
            int reg = 0;
            if (text.Length > 0 && JsonNode.Parse(text) is JsonObject doc && doc["declared"] is JsonArray list)
                foreach (var d in list.OfType<JsonObject>())
                {
                    if (d["registry"]?.GetValue<string>() is not { } name || d["schema"] is not JsonObject schema) continue;
                    names.Add(name);
                    var version = schema["version"]?.GetValue<string>() ?? "0.0.0";
                    var top = Applies(schema["applies"]?.GetValue<string>());
                    int field = 0;
                    void Add(RegistryFieldSpec s) { byField[s.Field] = s; byId[s.Id] = s; }
                    int NextId() => unchecked(int.MinValue + ((reg & 0x7FFF) << 16) + (++field & 0xFFFF));
                    void Walk(JsonObject? fields, string prefix, RegistryApplies? applies, bool readOnly)
                    {
                        if (fields is null) return;
                        foreach (var (key, node) in fields)
                        {
                            if (node is not JsonObject spec) continue;
                            var path = prefix + key;
                            var a = Applies(spec["applies"]?.GetValue<string>()) ?? applies ?? RegistryApplies.Restart;
                            var ro = spec["readOnly"]?.GetValue<bool>() ?? readOnly;
                            var type = spec["type"]?.GetValue<string>() ?? "";
                            if (type == "struct") { Walk(spec["fields"] as JsonObject, path + ".", a, ro); continue; }
                            if (type == "list")
                            {
                                var of = spec["of"] as JsonObject;
                                var ot = of?["type"]?.GetValue<string>() ?? "";
                                Add(Row(NextId(), name + "." + path, RegistryFieldType.List, Type(ot), a, ro ? RegistryOps.None : Ops(spec["ops"]?.GetValue<string>()),
                                    of ?? [], spec["maxItems"]?.GetValue<int>() ?? 0, ro, spec, version));
                                if (ot == "struct" && of?["fields"] is JsonObject leaves)
                                    foreach (var (lk, ln) in leaves)
                                        if (ln is JsonObject ls)
                                        {
                                            var lro = ls["readOnly"]?.GetValue<bool>() ?? ro;
                                            Add(Row(NextId(), name + "." + path + "[]." + lk, Type(ls["type"]?.GetValue<string>() ?? ""), null,
                                                Applies(ls["applies"]?.GetValue<string>()) ?? a, lro ? RegistryOps.None : Ops(ls["ops"]?.GetValue<string>()), ls, 0, lro, ls, version));
                                        }
                                continue;
                            }
                            Add(Row(NextId(), name + "." + path, Type(type), null, a, ro ? RegistryOps.None : Ops(spec["ops"]?.GetValue<string>()), spec, 0, ro, spec, version));
                        }
                    }
                    Walk(schema["fields"] as JsonObject, "", top, false);
                    reg++;
                }
            _byField = byField; _byId = byId; _names = names; _text = text;
            return (byField, byId, names);
        }
    }

    private static RegistryFieldSpec Row(int id, string field, RegistryFieldType type, RegistryFieldType? element, RegistryApplies applies, RegistryOps ops,
        JsonObject values, int maxItems, bool readOnly, JsonObject spec, string since)
    {
        var enumValues = (values["values"] as JsonArray)?.Select(x => x!.GetValue<string>()).ToArray();
        return new RegistryFieldSpec(id, field, type, element, applies, ops, values["min"]?.GetValue<double>(), values["max"]?.GetValue<double>(),
            type == RegistryFieldType.Flags ? enumValues?.Length ?? 0 : maxItems, enumValues, values["registry"]?.GetValue<string>(), spec["unit"]?.GetValue<string>(), null,
            readOnly, spec["optional"]?.GetValue<bool>() ?? false, spec["fixedLength"]?.GetValue<int>() ?? 0, spec["lengthField"]?.GetValue<string>(),
            spec["lengthOffset"]?.GetValue<int>() ?? 0, since) { JoinedClient = spec["joinedClient"]?.GetValue<string>() ?? "serverOnly" };  // a declaration that gives none: serverOnly (KL213 says so)
    }

    private static RegistryApplies? Applies(string? a) => a switch
    {
        "now" => RegistryApplies.Now,
        "worldLoad" => RegistryApplies.WorldLoad,
        "restart" => RegistryApplies.Restart,
        _ => null,
    };

    private static RegistryOps Ops(string? o) => o switch
    {
        "number" => RegistryOps.Number,
        "set" => RegistryOps.Set,
        "list" => RegistryOps.List,
        "indexed" => RegistryOps.Indexed,
        _ => RegistryOps.None,
    };

    private static RegistryFieldType Type(string t) => t switch
    {
        "int" => RegistryFieldType.Int,
        "float" => RegistryFieldType.Float,
        "bool" => RegistryFieldType.Bool,
        "enum" => RegistryFieldType.Enum,
        "flags" => RegistryFieldType.Flags,
        "ref" => RegistryFieldType.Ref,
        "time" => RegistryFieldType.Time,
        "list" => RegistryFieldType.List,
        _ => RegistryFieldType.Struct,
    };
}
