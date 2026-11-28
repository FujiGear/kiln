// SPDX-License-Identifier: MIT
// Lab-only (as RegistryProofTestMod.cs): the live samples of dev.32's registries whose entries are kiln.gamedata's, buffs (the
// buff collection's records) and abilities (action sequences). Their entries come from Content.Buffs / Content.Sequences (kiln
// .content's enumeration has no such registry); a row's members are read raw by kiln.gamedata paths from the entry it lists (a
// buff's record; a sequence's first part, so an ability's "subSequences[0]." is left off); the bytes are the buff collection's
// and the sequence resource's. An eventTime row (abilities.timing.*) is probed earlier, never later: the first event of a kind
// moved earlier stays the first of its kind, so its raw path names it before and after the write. dev.32 round 2: an impactConfig
// row (buffs.magnitude: the buff's one whole or fractional config; buffs.tick.interval: the time config of the buff's program, by
// the row's "programs") is counted per config kind and sampled per kind, as kiln.content's impact configs are (a Sint32 whole
// round trip and its fractional refusal, a float fractional round trip, a time round trip).
using System.Globalization;
using System.Text.Json.Nodes;
using Kiln;

namespace RegistryProofTest;

public sealed unsafe partial class RegistryProofTestMod
{
    private static readonly string[] GameDataLive = { "buffs", "abilities", "impacts" };
    private const string SubSequence0 = "subSequences[0].";

    private static GameDataRegistry GameDataOf(string registry) =>
        registry switch { "buffs" => Content.Buffs, "impacts" => Content.Templates, _ => Content.Sequences };

    private static uint Fnv1a(byte[] data)
    {
        var h = 2166136261u;
        foreach (var b in data) h = (h ^ b) * 16777619u;
        return h;
    }

    /// <summary>The kiln.gamedata path of a row's member from the entry kiln.gamedata lists.</summary>
    internal static string GameDataPath(string registry, string path) =>
        registry == "abilities" && path.StartsWith(SubSequence0, StringComparison.Ordinal) ? path[SubSequence0.Length..] : path;

    /// <summary>An eventTime probe: 0.75 x the first event's time (earlier, so it stays the first of its kind); none at 0.</summary>
    internal static JsonNode? EventTimeProbe(JsonNode? v) =>
        v is JsonValue t && t.TryGetValue<double>(out var s) && s > 0 ? JsonValue.Create(Math.Round(s * 0.75, 6)) : null;

    private static AssetKey? GameDataResourceOf(string registry, GameDataEntry e)
    {
        if (registry == "abilities") return new AssetKey(e.Guid, "keen::actor::ActorSequenceResource");
        if (registry == "impacts") return new AssetKey(e.Guid, "keen::ecs::TemplateResource");  // dev.32 round 2: a template's own resource
        var keys = Assets.ListResources(Assets.TypeHash("keen::BuffTypeCollectionResource"));
        return keys.Length > 0 ? keys[0] : null;
    }

    private static JsonNode? GameDataRaw(string registry, GameDataEntry e, string path)
    {
        try { return RawValue(e.Get(GameDataPath(registry, path))); }
        catch (Exception) { return null; }
    }

    /// <summary>Every mapped row of a gamedata registry over the game's entries kiln.gamedata lists now (clones are no registry
    /// entry; an ability is its sequence's first part).</summary>
    private void SampleGameData(string registry)
    {
        var map = JsonNode.Parse(File.ReadAllText(Path.Combine(_kiln, "regmap", "common", registry + ".json")))!;
        var table = _ids[registry]?.AsObject();
        if (table is null) { Log.Info($"registry-proof-test: unproven: {registry}: no id table yet"); return; }
        var entries = new List<(GameDataEntry E, string Id)>();
        var seen = 0;
        foreach (var e in GameDataOf(registry))
        {
            if (e.IsClone) continue;
            if (registry == "abilities" && e.Id != Fnv1a(e.Guid.ToByteArray())) continue;  // a later part of a sequence (kiln.gamedata's sub_id)
            ++seen;
            var id = registry == "buffs"
                ? (string?)table["#" + e.Id.ToString(CultureInfo.InvariantCulture)]
                : (string?)table[BytesText(e.Guid)] ?? (string?)table[e.Guid.ToString()];
            if (id != null) entries.Add((e, id));
        }
        Log.Info($"registry-proof-test: {registry}: {seen} game entries, {entries.Count} with a Kiln id (of {table.Count})");
        foreach (var (field, rowNode) in map["rows"]!.AsObject())
        {
            var row = rowNode!.AsObject();
            var paths = row["paths"]?.AsArray().Select(p => (string)p!).ToList() ?? new List<string>();
            if ((string?)row["state"] == "unmapped" || paths.Count == 0) continue;
            if ((string?)row["conv"] == "impactConfig")
            {
                _kinds[$"{registry}.{field}"] = CountGameDataKinds(registry, field, row, paths, entries, table);
                foreach (var mode in ConfigModes())  // dev.32 J1c: the scaled kinds too
                    if (SampleGameDataRow(registry, field, row, paths, entries, mode) is { } m) _samples.Add(m);
                continue;
            }
            if (SampleGameDataRow(registry, field, row, paths, entries) is { } s) _samples.Add(s);
        }
    }

    /// <summary>The kind ("sint32", "float", "time") and raw value of an impactConfig row's config on one gamedata entry: the
    /// entry's one whole or fractional config ("shown"); the config its Impact program reads ("program": the row's "programs" by
    /// the program's GUID the entry holds); a named "0x" id. Null when the entry has none (no guess).</summary>
    internal static (string Kind, JsonNode? Raw)? GameDataConfigOf(string registry, GameDataEntry e, JsonObject row, List<string> paths)
    {
        try
        {
            var configs = GameDataPath(registry, paths[0]);
            if ((string?)row["config"] == "shown")
                return ShownEntry(e.GetJson(configs)) is { } x ? (x.Type == ContentValueType.Int ? "sint32" : "float", x.Value?.DeepClone()) : null;
            string? id = (string?)row["config"];
            if (id == "program")
            {
                if (paths.Count < 2) return null;
                var prog = e.Get(GameDataPath(registry, paths[1]));
                id = prog.Type == ContentValueType.Guid ? (string?)row["programs"]?[prog.Guid.ToString()] : null;
            }
            if (id is null || !id.StartsWith("0x", StringComparison.Ordinal)) return null;
            var v = e.Get(configs + "." + id);
            JsonNode? json = null;
            try { json = e.GetJson(configs + "." + id); }
            catch (Exception) { }
            var kind = GameDataKindOf(json, v);
            return kind is null ? null : (kind, RawValue(v));
        }
        catch (Exception) { return null; }
    }

    /// <summary>dev.32 J1c: the kind of a gamedata entry's config by its own type (kiln.gamedata's JSON of the config: configType)
    /// and its value (an enum config's value has a name: impacts.pushBack). Review of J1c: a core without configType (before
    /// 0.2.0-dev.32) gives none, so the entry counts unknown and the row stays unproven, as kiln.content's items do
    /// (<see cref="ConfigOf"/>); never a guess from the value's storage, which counts a scaled config as a plain one (P100).</summary>
    internal static string? GameDataKindOf(JsonNode? configJson, ContentValue v) => KindOfConfigType(ConfigTypeIn(configJson), v.Name is not null);

    /// <summary>The probe of an impactConfig row's sample of one config kind: a Sint32 whole round trip (one more), its fractional
    /// refusal (a half more: the binder must refuse it, never round it), an enum config another of the row's Kiln names. Null when
    /// there is none (no guess).</summary>
    internal static JsonNode? ConfigKindProbe(string mode, JsonNode? read, JsonObject row) => mode switch
    {
        // a whole-number kind (Sint32, Uint32, their scaled kinds: dev.32 J1c) and its refusal
        _ when IsWholeKind(mode) && read is JsonValue v && v.TryGetValue<double>(out var whole) => JsonValue.Create(whole + (whole < int.MaxValue ? 1 : -1)),
        _ when mode.EndsWith("-refusal", StringComparison.Ordinal) && IsWholeKind(KindOfMode(mode)) && read is JsonValue v && v.TryGetValue<double>(out var part)
            => JsonValue.Create(Math.Floor(part) + 0.5),
        "enum" => (row["values"] as JsonObject)?.Select(p => p.Key).FirstOrDefault(k => k != (string?)read) is { } other ? JsonValue.Create(other) : null,
        _ => null,
    };

    /// <summary>How many of the id table's entries hold the row's config in each kind (as <see cref="CountKinds"/> for
    /// kiln.content's): an entry Content.Buffs / Sequences does not list is "notInWorld" (named), one that holds the value but
    /// whose kind cannot be read "unknown".</summary>
    private JsonObject CountGameDataKinds(string registry, string field, JsonObject row, List<string> paths, List<(GameDataEntry E, string Id)> entries, JsonObject table)
    {
        var counts = new SortedDictionary<string, int>(StringComparer.Ordinal) { ["sint32"] = 0, ["float"] = 0, ["time"] = 0, ["enum"] = 0, ["unknown"] = 0, ["notInWorld"] = 0 };
        var outside = new JsonArray();
        var byId = new Dictionary<string, GameDataEntry>(StringComparer.Ordinal);
        foreach (var (e, id) in entries) byId[id] = e;
        foreach (var (_, idNode) in table)
        {
            if ((string?)idNode is not { } id) continue;
            var text = Read(registry, id, field);
            var holds = text != null && JsonNode.Parse(text) is JsonValue jv && jv.TryGetValue<double>(out _);
            if (!byId.TryGetValue(id, out var e))
            {
                if (holds) counts["unknown"]++;
                else { counts["notInWorld"]++; outside.Add(id); }
                continue;
            }
            if (GameDataConfigOf(registry, e, row, paths) is { } c) counts[c.Kind] = counts.GetValueOrDefault(c.Kind) + 1;
            else if (holds) counts["unknown"]++;
        }
        _notInWorld[$"{registry}.{field}"] = outside;
        Log.Info($"registry-proof-test: {registry}.{field}: config kinds over {table.Count} entries: " + string.Join(", ", counts.Select(p => $"{p.Key} {p.Value}")));
        var o = new JsonObject();
        foreach (var (k, v) in counts) o[k] = v;
        return o;
    }

    private JsonObject? SampleGameDataRow(string registry, string field, JsonObject row, List<string> paths, List<(GameDataEntry E, string Id)> entries,
                                          string mode = "")
    {
        var q = $"{registry}.{field}";
        var conv = (string?)row["conv"] ?? "";
        var backend = (string?)row["backend"] ?? "";
        var why = new SortedDictionary<string, int>(StringComparer.Ordinal);
        void Skip(string reason) => why[reason] = why.GetValueOrDefault(reason) + 1;
        // an impactConfig row's raw value is its config's on that entry, for each of its paths (kilnctl compares the first)
        // a structured value (impacts.kind: the component the template holds) is no member: its raw view is the entry's resource
        JsonArray RawOf(GameDataEntry e) => conv == "impactConfig"
            ? new(paths.Select(_ => GameDataConfigOf(registry, e, row, paths)?.Raw?.DeepClone()).ToArray())
            : !Compared.Contains(conv) && conv != "eventTime"
                ? new(paths.Select(_ => (JsonNode?)JsonValue.Create("resource:" + BytesSha(GameDataResourceOf(registry, e)))).ToArray())
                : new(paths.Select(p => GameDataRaw(registry, e, p)).ToArray());
        var kindOf = KindOfMode(mode);
        var tries = 0;
        var candidates = backend != "live" && conv == "bool" ? entries.OrderByDescending(x => Read(registry, x.Id, field) == "true").ToList() : entries;
        foreach (var (e, id) in candidates.Take(600))
        {
            if (mode.Length > 0 && GameDataConfigOf(registry, e, row, paths)?.Kind != kindOf) continue;
            var readText = Read(registry, id, field, out var rc);
            if (readText is null) { Skip($"read rc={rc}"); continue; }
            var read = JsonNode.Parse(readText);
            if (read is null) { Skip("null or empty"); continue; }
            var s = new JsonObject { ["field"] = q, ["entry"] = id, ["element"] = null, ["read"] = read.DeepClone() };
            var key = GameDataResourceOf(registry, e);
            s["rawBefore"] = RawOf(e);
            if (s["rawBefore"] is JsonArray rb && rb.Any(x => x is null)) { Skip("raw member unreadable"); continue; }
            s["bytesBefore"] = BytesSha(key);
            if (backend != "live") return s;  // read-only: read only
            var probe = conv == "eventTime" ? EventTimeProbe(read)
                : mode.Length > 0 && (IsWholeKind(kindOf) || mode == "enum") ? ConfigKindProbe(mode, read, row)
                : ProbeOf(read, s["rawBefore"] as JsonArray, row, Array.Empty<string>());
            if (probe is null || JsonNode.DeepEquals(probe, read)) { Skip("no probe"); continue; }
            if (mode.Length > 0) s["configKind"] = kindOf;
            var (ok, refusal, exact) = Change(registry, id, field, probe, out var handle);
            s["probe"] = probe.DeepClone();
            if (mode.EndsWith("-refusal", StringComparison.Ordinal))
            {
                s["expectRefused"] = true;
                s["refused"] = !ok && exact;
                s["refusalCode"] = exact ? "not_exact" : "";
                s["refusalReason"] = refusal;
                s["readBack"] = JsonNode.Parse(Read(registry, id, field) ?? "null");
                s["rawAfter"] = RawOf(e);
                if (ok) s["reverted"] = Finish(handle, true).Outcome == Reverted;
                s["bytesAfter"] = BytesSha(key);
                return s;  // accepting a fraction on a whole-number config is changed, never a pass
            }
            if (!ok && IsDisagreement(refusal))
            {
                s["error"] = "the live back-end refused the probe: " + refusal;
                return s;
            }
            if (!ok)
            {
                Skip("probe refused: " + refusal);
                if (++tries >= 20) break;
                continue;
            }
            var back = Read(registry, id, field);
            s["readBack"] = back is null ? null : JsonNode.Parse(back);
            s["rawAfter"] = RawOf(e);
            var revert = Finish(handle, true);
            s["reverted"] = revert.Outcome == Reverted;
            s["bytesAfter"] = BytesSha(key);
            return s;
        }
        Log.Info($"registry-proof-test: no sample of {q} ({entries.Count} entries): " + (why.Count == 0 ? "no entry" : string.Join(", ", why.Select(p => $"{p.Key} x{p.Value}"))));
        return null;
    }
}
