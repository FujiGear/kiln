// SPDX-License-Identifier: MIT
// Where the world progress index reads the game's data (WorldIndex.cs), two routes that give the same records:
//  - ViewWorldData, the registry views (the Gate's one reader, owner decision 8; dev.32 round 3 lane G3b), Kiln names only:
//    the knowledge query db (gameKnowledgeQueryResourceDb.queries), the templates (the template view: a template's name and
//    the components world progress reads, by kind: bossHealthBar, mapMarker, triggerSpawner, randomSpawner,
//    knowledgeTriggerOnKill, randomLootContainer, inventoryEmptyState) and the world scene's chunks (sceneEntityChunk, one
//    entry per chunk part since the review of J1d: <scene>.p<part>; its templates, entities and spawn components by kind).
//    The route of a server (its views open after the registry stage, before the first mod loads), the only one there.
//  - RawWorldData, GameDataReader's byte reader over kiln.assets (GameDataReader.cs): the labelled raw, best-effort fallback of
//    a game client where the views are not open (the main menu, a joined game: no registry stage runs there), named in
//    kiln.log when it is used; and the maintainer's comparison route (KILN_WORLD_INDEX=raw, the G3b lab's second boot).
// Both key a template by its game GUID (a live entity's template GUID, Kiln.Spawn's Find, and the byte reader's keys): the views
// name templates by Kiln id, so ViewWorldData keeps the ids of every template's GUID (the template view's guid: selector over
// kiln.assets' list of template keys, once, on the index's worker).
// Enum values come from the views as Kiln names and become the game's numbers the records hold (the orders of the game's enums,
// which the byte reader knew as numbers: KnowledgeQueryDataType, CompareOperator, KnowledgeQueryActionType, KnowledgeQueryType,
// GameKnowledgeTriggerContext, KnowledgeType). A reference to a LocaTag (a boss's health bar name, a marker's id) reads as its
// GUID's text; its tag is FNV-1a over the GUID's 16 bytes, as before.
// Every read is a kiln.registry.view call on the index's worker, never on the tick thread; a read the view refuses for an
// entry ("no value of it": the template has no such component) is the byte reader's "no such component".
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace Kiln;

/// <summary>The game's data the world progress index is built from (one of two routes).</summary>
internal interface IWorldData
{
    /// <summary>"views" (the registry views) or "raw" (the byte reader).</summary>
    string Route { get; }
    List<QueryRecord> Queries();
    /// <summary>The scene with the most chunk parts (its last part is the global chunk), or null.</summary>
    WorldIndex.SceneInfo? Scene();
    /// <summary>Every template's GUID (part 0 resources).</summary>
    IEnumerable<Guid> Templates();
    TemplateData? Template(Guid guid);
    (Guid[] Templates, List<ScenePlacement> Placements) Chunk(WorldIndex.SceneInfo scene, int part, bool all, Func<Guid, bool>? want, bool withLoot);
}

/// <summary>The byte reader (GameDataReader) over kiln.assets: the labelled raw route.</summary>
internal sealed class RawWorldData(IGameResources source) : IWorldData
{
    public string Route => "raw";

    public List<QueryRecord> Queries()
    {
        var keys = source.List(GameLayout.QueryDbType);
        if (keys.Length == 0) throw new InvalidDataException("no keen::GameKnowledgeQueryResourceDb in the game's data");
        var bytes = source.Read(keys[0]) ?? throw new InvalidDataException("the knowledge query db could not be read");
        return GameDataReader.ReadQueryDb(bytes);
    }

    public WorldIndex.SceneInfo? Scene()
    {
        var keys = source.List(GameLayout.SceneChunkType);
        var best = keys.GroupBy(k => k.Guid).OrderByDescending(g => g.Count()).FirstOrDefault();
        if (best is null) return null;
        return WorldIndex.SceneOf(best.Key, (int)best.Max(k => k.Part), null);
    }

    public IEnumerable<Guid> Templates() => source.List(GameLayout.TemplateType).Where(k => k.Part == 0).Select(k => k.Guid);

    public TemplateData? Template(Guid g)
    {
        var bytes = source.Read(new AssetKey(g, GameLayout.TemplateType));
        return bytes is null ? null : GameDataReader.ReadTemplate(g, bytes);
    }

    public (Guid[] Templates, List<ScenePlacement> Placements) Chunk(WorldIndex.SceneInfo scene, int part, bool all, Func<Guid, bool>? want, bool withLoot)
    {
        var bytes = source.Read(new AssetKey(scene.Guid, GameLayout.SceneChunkType, (uint)part))
                    ?? throw new InvalidDataException($"chunk {part} of the world scene is missing");
        return GameDataReader.ReadChunk(bytes, part, all, want, withLoot);
    }
}

/// <summary>The registry views (kiln.registry.view through Kiln.Api's RegistryReads): the route of a server.</summary>
internal sealed class ViewWorldData(IGameResources keys) : IWorldData
{
    internal const string QueryView = "gameKnowledgeQueryResourceDb", TemplateView = "template", ChunkView = "sceneEntityChunk";

    public string Route => "views";

    /// <summary>Whether the views answer here (after the registry stage), or why not; <paramref name="registry"/>: whether there
    /// is a registry here at all (a game without kiln.registry, a host test without a fake).</summary>
    internal static bool Open(out string why, out bool registry)
    {
        registry = RegistryReads.Backend() is not null;
        return RegistryReads.Select(QueryView, "*", out why) is { Count: > 0 };
    }

    private readonly object _gate = new();
    private Dictionary<Guid, string>? _ids;      // template GUID -> its view id
    private Dictionary<string, Guid>? _guids;    // and back

    private static JsonNode? Read(string view, string id, string field) =>
        RegistryReads.Advanced(view, id, field, out var v, out _) == RegistryReads.Ok ? v : null;

    private static uint U32(JsonNode? n) => RegistryReads.Number(n) is { } d && d >= 0 && d <= uint.MaxValue ? (uint)d : 0;
    private static int I32(JsonNode? n) => RegistryReads.Number(n) is { } d && d >= int.MinValue && d <= int.MaxValue ? (int)d : 0;
    private static string Str(JsonNode? n) => n is JsonValue v && v.TryGetValue(out string? s) ? s : "";
    private static bool Bool(JsonNode? n) => n is JsonValue v && v.TryGetValue(out bool b) && b;

    // an id member (KnowledgeId {id: HashKey32 {value}}): the views give a struct of one scalar as that scalar; a key a build
    // gives one level deeper reads too
    private static JsonNode? Id(JsonObject o, string key) => o[key] ?? o[key + ".id"] ?? o[key + ".value"] ?? o[key + ".id.value"];

    // the game's enums as the records hold them: their order (the byte reader read the numbers)
    private static readonly string[] DataType = ["extern", "simpleBool", "simpleCount", "simpleFlag"];
    private static readonly string[] Compare = ["greaterThan", "lessThan", "equals"];
    private static readonly string[] ActionType = ["knowledge", "query", "inventory", "inventoryCount", "npc", "flameAltarCount", "flameAltarLevel", "motherFlameLevel", "playerLevel"];
    private static readonly string[] QueryType = ["simple", "simpleCount", "simpleFlag", "and", "or", "xor", "inventory", "inventoryCounter", "npc", "flameAltarCount", "flameAltarLevel", "motherFlameLevel", "playerLevel"];
    private static readonly string[] Context = ["invalid", "interact", "kill", "toggle", "range", "miningNode"];
    private static readonly string[] KnowledgeType = ["bool", "counter", "flags"];

    internal static byte Of(string[] names, JsonNode? n)
    {
        var s = Str(n);
        var i = Array.FindIndex(names, x => string.Equals(x, s, StringComparison.OrdinalIgnoreCase));
        return i < 0 ? (byte)255 : (byte)i;
    }

    /// <summary>A LocaTag reference's tag (FNV-1a over its GUID's 16 bytes), 0 for none.</summary>
    internal static uint Tag(JsonNode? n) => Guid.TryParse(Str(n), out var g) && g != Guid.Empty ? Fnv.Hash(g.ToByteArray()) : 0;

    private static QueryData Query(JsonObject o, string prefix) =>
        new(U32(Id(o, prefix + "knowledgeOrQueryId")), U32(o[prefix + "compareValue"]), Of(Compare, o[prefix + "compareOperator"]),
            Of(DataType, o[prefix + "type"]), Bool(o[prefix + "isExplicitPlayerKnowledgeQuery"]));

    public List<QueryRecord> Queries()
    {
        var ids = RegistryReads.Select(QueryView, "*", out var why);
        if (ids is not [var id, ..]) throw new InvalidDataException($"no {QueryView} view entry ({why})");
        if (Read(QueryView, id, "queries") is not JsonArray queries) throw new InvalidDataException($"{QueryView}[{id}].queries did not read");
        var list = new List<QueryRecord>(queries.Count);
        for (var i = 0; i < queries.Count; i++)
        {
            var q = queries[i] as JsonObject ?? throw new InvalidDataException($"{QueryView}[{id}].queries[{i}] is not an object");
            var acts = q["actions"] as JsonArray ?? Read(QueryView, id, $"queries[{i}].actions") as JsonArray ?? [];
            var actions = new QueryAction[acts.Count];
            for (var k = 0; k < acts.Count; k++)
            {
                var a = acts[k] as JsonObject ?? [];
                actions[k] = new QueryAction(Of(ActionType, a["type"]), Str(a["name"]), Query(a, "query."));
            }
            list.Add(new QueryRecord(U32(Id(q, "queryId")), Str(q["name"]), Of(QueryType, q["type"]), Bool(q["isPlayerQuery"]), actions));
        }
        return list;
    }

    // every template's id by its GUID: kiln.assets' list of template keys, each through the template view's guid: selector
    private (Dictionary<Guid, string> Ids, Dictionary<string, Guid> Guids) Map()
    {
        lock (_gate)
        {
            if (_ids is not null) return (_ids, _guids!);
            var ids = new Dictionary<Guid, string>();
            var guids = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var k in keys.List(GameLayout.TemplateType))
            {
                if (k.Part != 0 || ids.ContainsKey(k.Guid)) continue;
                if (RegistryReads.Select(TemplateView, "guid:" + k.Guid.ToString("D"), out _) is [var id, ..])
                {
                    ids[k.Guid] = id;
                    guids.TryAdd(id, k.Guid);
                }
            }
            _ids = ids;
            _guids = guids;
            return (ids, guids);
        }
    }

    /// <summary>A template reference as the views give it (a template's Kiln id; the GUID's text when no entry has it): the
    /// template's GUID, or null (none).</summary>
    private Guid? Ref(JsonNode? n)
    {
        var s = Str(n);
        if (s.StartsWith("game:", StringComparison.Ordinal)) return Map().Guids.TryGetValue(s, out var g) ? g : null;
        return Guid.TryParse(s, out var raw) && raw != Guid.Empty ? raw : null;
    }

    public IEnumerable<Guid> Templates() => Map().Ids.Keys;

    public TemplateData? Template(Guid guid)
    {
        if (!Map().Ids.TryGetValue(guid, out var id) || Read(TemplateView, id, "name") is not { } name) return null;
        var comps = new HashSet<uint>();
        var spawns = new List<Guid>();
        uint bar = 0, marker = 0;
        TriggerOp? kill = null;
        var killScene = false;
        JsonNode? C(string kind, string field = "") => Read(TemplateView, id, $"components[{kind}]" + (field.Length > 0 ? "." + field : ""));
        // a component the template holds: its field's read answers, also with null (a reference that is none: a boss bar with no
        // name), as the byte reader counts every component a template holds (review of G3b)
        bool Has(string kind, string field, out JsonNode? v) =>
            RegistryReads.Advanced(TemplateView, id, $"components[{kind}].{field}", out v, out _) == RegistryReads.Ok;
        if (Has("bossHealthBar", "displayName", out var bn))
        {
            comps.Add(GameLayout.BossHealthBar);
            bar = Tag(bn);
        }
        if (Has("mapMarker", "markerId", out var mn))
        {
            comps.Add(GameLayout.MapMarker);
            marker = Tag(mn);
        }
        if (Has("triggerSpawner", "entityTemplate", out var te))
        {
            comps.Add(GameLayout.TriggerSpawner);
            if (Ref(te) is { } g) spawns.Add(g);
        }
        if (C("randomSpawner", "spawnEntries") is JsonArray entries)
        {
            comps.Add(GameLayout.RandomSpawner);
            for (var k = 0; k < entries.Count; k++)
                if (((entries[k] as JsonObject)?["entityTemplates"] as JsonArray ?? C("randomSpawner", $"spawnEntries[{k}].entityTemplates") as JsonArray) is { } ts)
                    foreach (var t in ts)
                        if (Ref(t) is { } g) spawns.Add(g);
        }
        if (C("knowledgeTriggerOnKill") is JsonObject ko)
        {
            comps.Add(GameLayout.KnowledgeTriggerOnKill);
            killScene = Bool(ko["useSceneKnowledgeTrigger"]);
            var op = new TriggerOp(TriggerOp.Kill, U32(Id(ko, "knowledgeUnlockOperation.knowledgeId")), Of(KnowledgeType, ko["knowledgeUnlockOperation.type"]),
                U32(ko["knowledgeUnlockOperation.value"]));
            if (op.Id != 0) kill = op;
        }
        if (C("randomLootContainer") is not null) comps.Add(Fnv.Component("RandomLootContainer"));
        if (C("inventoryEmptyState") is not null) comps.Add(Fnv.Component("InventoryEmptyState"));
        return new TemplateData(guid, Str(name), comps, spawns, bar, marker, kill, killScene);
    }

    // a chunk part's id: "<part 0's id>.p<part>" (a clash suffix "~<hex>" last), part 0 its resource's id
    private static readonly Regex PartId = new(@"^(?<base>.+?)(?:\.p(?<part>\d+))?(?:~[0-9a-f]{8,32})?$", RegexOptions.CultureInvariant);

    public WorldIndex.SceneInfo? Scene()
    {
        var ids = RegistryReads.Select(ChunkView, "*", out _) ?? [];
        var parts = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var id in ids)
        {
            var m = PartId.Match(id);
            if (!m.Success) continue;
            var b = m.Groups["base"].Value;
            var p = m.Groups["part"].Success && int.TryParse(m.Groups["part"].Value, out var n) ? n : 0;
            parts[b] = Math.Max(parts.GetValueOrDefault(b), p);
        }
        if (parts.Count == 0) return null;
        var best = parts.OrderByDescending(x => x.Value).First();
        return WorldIndex.SceneOf(Guid.Empty, best.Value, best.Key);
    }

    public (Guid[] Templates, List<ScenePlacement> Placements) Chunk(WorldIndex.SceneInfo scene, int part, bool all, Func<Guid, bool>? want, bool withLoot)
    {
        var id = part == 0 ? scene.ViewId! : $"{scene.ViewId}.p{part}";
        JsonArray A(string field) => Read(ChunkView, id, field) as JsonArray ?? [];
        if (Read(ChunkView, id, "templates") is not JsonArray tj) throw new InvalidDataException($"chunk {part} of the world scene is missing ({id})");
        var templates = tj.Select(t => Ref(t) ?? Guid.Empty).ToArray();
        var entities = A("entities");
        var entries = A("spawnData.entries");
        var indices = A("spawnData.indices").Select(x => I32(x)).ToArray();
        var comps = A("spawnData.components");
        var list = new List<ScenePlacement>();
        for (var i = 0; i < entities.Count; i++)
        {
            var e = entities[i] as JsonObject ?? [];
            var ti = I32(e["templateIndex"]);
            var tmpl = ti >= 0 && ti < templates.Length ? templates[ti] : Guid.Empty;
            var wanted = all || (want is not null && want(tmpl));
            List<TriggerOp>? ops = null;
            QueryData? query = null;
            uint loot = 0;
            if (i < entries.Count)
            {
                var start = I32((entries[i] as JsonObject)?["spawnIndexStart"]);
                if (start >= 0 && start < indices.Length)
                {
                    var count = indices[start];
                    if (count > 0 && start + 3 <= indices.Length)
                    {
                        var first = indices[start + 1] | (indices[start + 2] << 8);
                        for (var k = first; k < first + count && k < comps.Count; k++)
                        {
                            if (comps[k] is not JsonObject c) continue;
                            switch (Str(c["$kind"]))
                            {
                                case "sceneKnowledgeTrigger":
                                    foreach (var o in c["knowledgeUnlockOperations"] as JsonArray ?? [])
                                    {
                                        if (o is not JsonObject op) continue;
                                        var t = new TriggerOp(Of(Context, op["context"]), U32(Id(op, "unlockOperation.knowledgeId")),
                                            Of(KnowledgeType, op["unlockOperation.type"]), U32(op["unlockOperation.value"]));
                                        if (t.Id != 0) (ops ??= []).Add(t);
                                    }
                                    break;
                                case "knowledgeQuery":
                                    var q = Query(c, "query.");
                                    if (q.Id != 0) query = q;
                                    break;
                                case "sceneLootNodeId":
                                    loot = U32(Id(c, "id"));
                                    break;
                            }
                        }
                    }
                }
            }
            if (!wanted && ops is null && query is null && !(withLoot && loot != 0)) continue;
            // SceneEntityTransform: each axis two u16 halves of a 16.16 fixed-point number (as the byte reader computes it)
            int Half(string f) => I32(e["transform." + f]) & 0xffff;
            var x = (Half("positionX1") << 16 | Half("positionX0")) / 65536.0;
            var y = (Half("positionY1") << 16 | Half("positionY0")) / 65536.0;
            var z = (Half("positionZ1") << 16 | Half("positionZ0")) / 65536.0;
            list.Add(new ScenePlacement(part, i, tmpl, new WorldPosition(x, y, z), ops is null ? [] : ops, query, loot));
        }
        return (templates, list);
    }
}
