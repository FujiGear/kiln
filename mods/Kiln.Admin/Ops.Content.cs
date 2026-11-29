// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>Game content registries (kiln.content). Changes made here are owned by Kiln.Admin and come off when it
/// unloads; persistent changes belong in a mod's content/*.json data pack.</summary>
internal static partial class Ops
{
    static partial void RegisterContent(Bridge bridge, Logger log)
    {
        if (!Content.Available) return;
        bridge.Register("content_status", _ =>
        {
            var s = Content.Status() ?? throw new AdminError("kiln.content is not loaded");
            return new JsonObject
            {
                ["ready"] = s.Ready, ["items"] = s.Items, ["recipes"] = s.Recipes, ["loot"] = s.Loot, ["drops"] = s.Drops,
                ["packs"] = s.Packs, ["errors"] = s.PackErrors, ["conflicts"] = s.Conflicts, ["changed"] = s.Changed,
                ["stackGuard"] = s.StackGuard, ["generation"] = s.Generation, ["detail"] = s.Detail,
                ["definitions"] = s.Definitions, ["placeholders"] = s.Placeholders,
                ["missing"] = new JsonArray([.. NewContent.Placeholders().Select(p => (JsonNode)$"{p.Mod}:{p.Name} (0x{p.Id:x8})")]),
            };
        });
        // {kind: items|recipes|loot|drops, entry: name|0xid, field} -> {value, original}
        bridge.Register("content_get", req =>
        {
            var (entry, field) = ContentField(req);
            return ContentErrors(() => new JsonObject { ["value"] = entry.Get(field).ToString(), ["original"] = entry.Original(field).ToString() });
        });
        // {kind} -> the registry's fields (from the game's reflection): [{path, type, valueType, writable, enumKind, options?}]
        bridge.Register("content_fields", req =>
        {
            var reg = Content.Registry(ContentKindOf(req));
            return new JsonArray([.. reg.Fields.Select(f => (JsonNode)FieldJson(f))]);
        });
        // {kind, q, limit?} -> entries whose debug name or display name contains q (or whose id is q):
        // [{id, name, modified, display?, item?, icon?, rarity?, category?, gear?}]. Since 0.2.0-dev.31.35 an entry says
        // what players call it (ContentHitJson): the admin pages never show a debug name as the name. An item and its loot
        // data are found by the item's display name, a recipe by the display name of what it makes, and an entry whose
        // display name is q comes first as one whose debug name is q does (ContentSearchRank).
        bridge.Register("content_search", req =>
        {
            var kind = ContentKindOf(req);
            var reg = Content.Registry(kind);
            var q = req["q"]?.GetValue<string>()?.Trim() ?? "";
            if (q.Length == 0) throw new AdminError("q required");
            var limit = req["limit"] is JsonValue lv && lv.TryGetValue<double>(out var l) ? (int)Math.Clamp(l, 1, 200) : 30;
            // the kinds that stand for an item (an item, its loot data, a recipe: what it makes); a drop table stands for none
            var named = (kind is ContentKind.Items or ContentKind.Loot or ContentKind.Recipes) && Items.Available;
            var mod = named ? ModItemNames() : NoNames;
            var recipes = named && kind == ContentKind.Recipes ? RecipeResultsOf(reg) : null;
            var hits = new List<ContentEntry>();
            var seen = new HashSet<uint>();
            void Add(ContentEntry e) { if (hits.Count < 400 && seen.Add(e.Id)) hits.Add(e); }
            if (reg.Get(q) is { } exact) Add(exact);
            var n = reg.Count;
            for (var i = 0; i < n && hits.Count < 400; i++)
            {
                var e = reg[i];
                if (e.Name.Contains(q, StringComparison.OrdinalIgnoreCase)) Add(e);
            }
            // found by the name players see too ("copper ore" finds Material_T2_Ore_Copper; "iron sword" its recipes), as
            // item_search finds the item: an item's registry entry (and its loot data) has the item's id
            if (named)
                foreach (var item in ItemsCalled(q, mod))
                {
                    if (hits.Count >= 400) break;
                    if (recipes is null) { if (reg.Get(item.Id.Value) is { } e) Add(e); }
                    else foreach (var id in recipes.Making(item.Id.Value)) if (!seen.Contains(id) && reg.Get(id) is { } e) Add(e);
                }
            // what each hit stands for: an item's (or its loot data's) own item, a recipe's result from the index; read once per
            // hit, before the ranking, so no recipe's results are read here
            ItemInfo? Subject(ContentEntry e) => !named ? null : recipes is null ? ContentSubject(kind, e) : recipes.ResultOf(e.Id) is { } made ? ItemOf(new ItemId(made)) : null;
            return new JsonArray([.. hits
                .Select(e => (Entry: e, Item: Subject(e)))
                .OrderBy(x => ContentSearchRank(x.Entry.Name, x.Item is { } i ? ItemShownName(i, mod) : null, q))
                .ThenBy(x => x.Entry.Name.Length).Take(limit)
                .Select(x => (JsonNode)ContentHitJson(x.Entry.Id, x.Entry.Name, x.Entry.Modified, x.Item, mod))]);
        });
        // {kind, entry} -> {id, name, guid, modified, displayName, display?, item?, icon?, rarity?, category?, gear?,
        // fields[{path, type, writable, value, original, changed}], inputs/outputs | stacks}; the stacks name their items
        // (`display`, `id`: since 0.2.0-dev.31.35); displayName (ContentEntry.DisplayName, since 0.2.0-dev.31.35) is never
        // empty, display only where the entry's item has a name
        bridge.Register("content_entry", req =>
        {
            var kind = ContentKindOf(req);
            var entry = ContentEntryOf(kind, req["entry"]?.GetValue<string>());
            var mod = ModItemNames();
            var fields = new JsonArray();
            var schema = Content.Registry(kind).Fields;
            var stacks = kind == ContentKind.Drops ? entry.Stacks : null;
            IEnumerable<ContentField> paths = stacks is null ? schema : Enumerable.Range(0, stacks.Count)
                .SelectMany(index => schema.Select(f => f with { Path = $"[{index}].{f.Path}" }));
            foreach (var f in paths.Take(400))
            {
                var o = FieldJson(f);
                try
                {
                    var v = entry.Get(f.Path).ToString();
                    var orig = entry.Original(f.Path).ToString();
                    o["value"] = v;
                    o["original"] = orig;
                    o["changed"] = v != orig;
                }
                catch (Exception e) when (e is ArgumentException or KeyNotFoundException or InvalidOperationException)
                {
                    o["error"] = e.Message;
                }
                fields.Add(o);
            }
            var r = new JsonObject
            {
                ["kind"] = kind.ToString().ToLowerInvariant(), ["id"] = $"0x{entry.Id:x8}", ["name"] = entry.Name,
                ["guid"] = entry.Guid.ToString(), ["modified"] = entry.Modified, ["fields"] = fields, ["displayName"] = entry.DisplayName,
            };
            AddContentSubject(r, ContentSubject(kind, entry), mod);
            if (kind == ContentKind.Recipes)
            {
                r["inputs"] = RecipeStacksJson(entry.Inputs, mod);
                r["outputs"] = RecipeStacksJson(entry.Outputs, mod);
            }
            else if (stacks is not null)
                r["stacks"] = new JsonArray([.. stacks.Select((s, i) =>
                {
                    var o = new JsonObject
                    {
                        ["index"] = i, ["item"] = s.Item.ToString(), ["id"] = s.Item.Value, ["name"] = Content.Items.Get(s.Item)?.Name, ["countMin"] = s.CountMin,
                        ["countMax"] = s.CountMax, ["chance"] = Math.Round(s.Chance, 4), ["weight"] = Math.Round(s.Weight, 4), ["group"] = s.Group,
                    };
                    if (ItemOf(s.Item) is { } item && ItemShownName(item, mod) is { } shown) o["display"] = shown;
                    return (JsonNode)o;
                })]);
            return r;
        });
        // {kind, entry, field, value} (number, bool or text)
        bridge.Register("content_set", req =>
        {
            var (entry, field) = ContentField(req);
            try
            {
                switch (req["value"])
                {
                    case JsonValue v when v.TryGetValue<bool>(out var b): entry.Set(field, b); break;
                    case JsonValue v when v.TryGetValue<long>(out var l): entry.Set(field, l); break;
                    case JsonValue v when v.TryGetValue<double>(out var d): entry.Set(field, d); break;
                    case JsonValue v when v.TryGetValue<string>(out var t): entry.Set(field, t); break;
                    default: throw new AdminError("value must be a number, bool or text");
                }
            }
            catch (Exception e) when (e is ArgumentException or InvalidOperationException or NotSupportedException or KeyNotFoundException)
            {
                throw new AdminError(e.Message);
            }
            log.Info($"dashboard set content {req["kind"]}/{req["entry"]}.{field} = {req["value"]?.ToJsonString()}");
            return new JsonObject { ["value"] = entry.Get(field).ToString(), ["original"] = entry.Original(field).ToString() };
        });
        bridge.Register("content_reset", req =>
        {
            var (entry, field) = ContentField(req);
            return ContentErrors(() => new JsonObject
            {
                ["reset"] = entry.Reset(field), ["value"] = entry.Get(field).ToString(), ["original"] = entry.Original(field).ToString(),
            });
        });
        bridge.Register("content_recipe", req =>
        {
            var entry = ContentEntryOf(ContentKind.Recipes, req["entry"]?.GetValue<string>());
            var mod = ModItemNames();
            return new JsonObject
            {
                ["inputs"] = RecipeStacksJson(entry.Inputs, mod), ["outputs"] = RecipeStacksJson(entry.Outputs, mod),
                ["durationSeconds"] = entry.CraftingDuration.TotalSeconds,
            };
        });
        bridge.Register("content_definitions", _ => JsonNode.Parse(NewContent.DefinitionsJson()) ?? new JsonArray());
        // Content sync to Kiln clients (docs/kiln/sync.md): what the server currently serves.
        bridge.Register("sync_status", _ =>
        {
            var c = ContentSync.Serving;
            return new JsonObject
            {
                ["content"] = c is { } x ? new JsonObject { ["state"] = x.StateId.ToString("x8"), ["fields"] = x.Fields, ["bytes"] = x.Bytes, ["parts"] = x.Parts } : null,
            };
        });
        bridge.Register("content_report", _ => new JsonObject { ["report"] = Content.PackReport() });
        bridge.Register("content_dump", _ => new JsonObject { ["path"] = Content.Dump() });
        bridge.Register("content_reload", _ =>
        {
            Content.ReloadPacks();
            return new JsonObject { ["report"] = Content.PackReport() };
        });
    }

    private static ContentKind ContentKindOf(JsonObject req) =>
        req["kind"]?.GetValue<string>() is { } k && Enum.TryParse<ContentKind>(k, ignoreCase: true, out var ck) && Enum.IsDefined(ck)
            ? ck : throw new AdminError("kind must be items, recipes, loot or drops");

    private static JsonObject FieldJson(ContentField f)
    {
        var o = new JsonObject
        {
            ["path"] = f.Path, ["type"] = f.TypeName, ["valueType"] = f.Type.ToString().ToLowerInvariant(), ["writable"] = f.Writable,
            ["enumKind"] = f.EnumKind.ToString().ToLowerInvariant(),
        };
        if (f.EnumKind != ContentEnumKind.Plain) o["options"] = new JsonArray([.. f.Values.Select(v => (JsonNode)v.Name)]);
        return o;
    }

    private static JsonArray RecipeStacksJson(IEnumerable<RecipeStack> s, IReadOnlyDictionary<string, string> modNames) =>
        new([.. s.Select(x => (JsonNode)RecipeStackJson(x, Content.Items.Get(x.Item)?.Name, ItemOf(x.Item), modNames))]);

    /// <summary>One ingredient or result of a recipe: <c>{item ("0x..."), id, name (the debug name), display?, count,
    /// category}</c>. <c>display</c> is what players call the item (<see cref="ItemShownName"/>); left out where nobody
    /// has a name for it, and for "any item of a category".</summary>
    internal static JsonObject RecipeStackJson(RecipeStack s, string? debugName, ItemInfo? item, IReadOnlyDictionary<string, string> modNames)
    {
        var o = new JsonObject { ["item"] = s.Item.ToString(), ["id"] = s.Item.Value, ["name"] = debugName, ["count"] = s.Count, ["category"] = s.Category };
        if (item is not null && ItemShownName(item, modNames) is { } shown) o["display"] = shown;
        return o;
    }

    /// <summary>One content_search hit: <c>{id, name, modified}</c> as before, and for an entry that stands for an item
    /// (<paramref name="subject"/>: an item or its loot data, itself; a recipe, its first result) what the admin pages
    /// show it by (<see cref="AddContentSubject"/>).</summary>
    internal static JsonObject ContentHitJson(uint id, string name, bool modified, ItemInfo? subject, IReadOnlyDictionary<string, string> modNames)
    {
        var o = new JsonObject { ["id"] = $"0x{id:x8}", ["name"] = name, ["modified"] = modified };
        AddContentSubject(o, subject, modNames);
        return o;
    }

    /// <summary>Adds what an entry's item is to a player: <c>display</c> (its name; left out where nobody has one, never
    /// the debug name), <c>item</c> (its number: the key of a host's own game names), <c>icon</c> (its debug name: the
    /// key of its icon), <c>rarity</c> and <c>category</c> (as item_search names them) and <c>gear: true</c>.</summary>
    internal static void AddContentSubject(JsonObject o, ItemInfo? subject, IReadOnlyDictionary<string, string> modNames)
    {
        if (subject is null) return;
        if (ItemShownName(subject, modNames) is { } shown) o["display"] = shown;
        o["item"] = subject.Id.Value;
        o["icon"] = subject.Name;
        o["rarity"] = EnumName(subject.Rarity);
        o["category"] = EnumName(subject.Category);
        if (subject.IsGear) o["gear"] = true;
    }

    private static readonly Dictionary<string, string> NoNames = new(StringComparer.Ordinal);

    /// <summary>Where a content_search hit stands: 0 when its debug name or the name players see is the text typed, 1 when
    /// one starts with it, else 2 (it has it, or was found by its id). Whichever of the two names ranks better counts, so
    /// "iron sword" puts the Iron Sword first although no debug name holds that text.</summary>
    internal static int ContentSearchRank(string debug, string? shown, string q)
    {
        static int Of(string? s, string q) =>
            s is null ? 3 : s.Equals(q, StringComparison.OrdinalIgnoreCase) ? 0 : s.StartsWith(q, StringComparison.OrdinalIgnoreCase) ? 1 : 2;
        return Math.Min(Of(debug, q), Of(shown, q));
    }

    /// <summary>The recipes by what they make (their first result's item, as <see cref="ContentSubject"/> names a recipe),
    /// for content_search: a recipe is found by that item's display name, and named after it, without reading every
    /// recipe's results on each search.</summary>
    internal sealed class RecipeResults
    {
        private readonly Dictionary<uint, uint> _result = [];
        private readonly Dictionary<uint, List<uint>> _making = [];

        /// <param name="recipes">Each recipe's id and its first result's item (0: none: it makes no one item).</param>
        public RecipeResults(IEnumerable<(uint Recipe, uint Item)> recipes)
        {
            foreach (var (recipe, item) in recipes)
            {
                if (item == 0 || !_result.TryAdd(recipe, item)) continue;
                if (!_making.TryGetValue(item, out var list)) _making[item] = list = [];
                list.Add(recipe);
            }
        }

        /// <summary>The recipes whose first result is this item, in the registry's order.</summary>
        public IReadOnlyList<uint> Making(uint item) => _making.TryGetValue(item, out var list) ? list : [];

        /// <summary>The item a recipe makes (its first result), or null.</summary>
        public uint? ResultOf(uint recipe) => _result.TryGetValue(recipe, out var item) ? item : null;
    }

    // tick thread only (the bridge's ops run there); read again when the registries were applied again (a world load, a
    // pack reload) or hold another number of recipes (a mod's new ones)
    private static (ulong Generation, int Count, RecipeResults Results)? _recipeResults;

    private static RecipeResults RecipeResultsOf(ContentRegistry recipes)
    {
        var generation = Content.Status()?.Generation ?? 0;
        var count = recipes.Count;
        if (_recipeResults is { } c && c.Generation == generation && c.Count == count) return c.Results;
        var pairs = new List<(uint, uint)>(count);
        for (var i = 0; i < count; i++)
        {
            try
            {
                var e = recipes[i];
                pairs.Add((e.Id, e.Outputs.FirstOrDefault() is { Item.IsNone: false } first ? first.Item.Value : 0));
            }
            catch (Exception x) when (x is ArgumentException or KeyNotFoundException or InvalidOperationException)
            {
                // a recipe whose results cannot be read is still found by its debug name
            }
        }
        var results = new RecipeResults(pairs);
        _recipeResults = (generation, count, results);
        return results;
    }

    /// <summary>The item a registry entry stands for: an item entry and its loot data are the item itself (the entry's
    /// id is the item's), a recipe its first result. Null for a drop table, and without kiln.items.</summary>
    private static ItemInfo? ContentSubject(ContentKind kind, ContentEntry e)
    {
        try
        {
            return kind switch
            {
                ContentKind.Items or ContentKind.Loot => ItemOf(new ItemId(e.Id)),
                ContentKind.Recipes => e.Outputs.FirstOrDefault() is { Item.IsNone: false } first ? ItemOf(first.Item) : null,
                _ => null,
            };
        }
        catch (Exception x) when (x is ArgumentException or KeyNotFoundException or InvalidOperationException)
        {
            return null;  // a recipe whose results cannot be read still lists by its debug name
        }
    }

    private static ItemInfo? ItemOf(ItemId id) => Items.Available && !id.IsNone ? Items.Get(id) : null;

    /// <summary>Unknown fields and bad values are the operator's mistakes: send the message, no stack trace.</summary>
    private static JsonObject ContentErrors(Func<JsonObject> f)
    {
        try
        {
            return f();
        }
        catch (Exception e) when (e is ArgumentException or KeyNotFoundException or InvalidOperationException)
        {
            throw new AdminError(e.Message);
        }
    }

    private static (ContentEntry Entry, string Field) ContentField(JsonObject req)
    {
        var kind = ContentKindOf(req);
        var entry = ContentEntryOf(kind, req["entry"]?.GetValue<string>());
        var field = req["field"]?.GetValue<string>() is { Length: > 0 } f ? f : throw new AdminError("field required");
        return (entry, field);
    }

    private static ContentEntry ContentEntryOf(ContentKind kind, string? key) =>
        string.IsNullOrEmpty(key) ? throw new AdminError("entry required")
        : Content.Registry(kind).Get(key) ?? throw new AdminError($"no {kind.ToString().ToLowerInvariant()} entry '{key}'");
}
