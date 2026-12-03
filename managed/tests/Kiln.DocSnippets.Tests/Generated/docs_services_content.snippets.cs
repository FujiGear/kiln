// Made by tools/docs-site/snippets.py from docs/kiln/services/content.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_content_1
{
#line 191 "docs/kiln/services/content.md"
public sealed class FixedLootLevel : Mod
{
    private IDisposable? _roll;

    public override void OnLoad()
    {
        if (!Capabilities.Is("content.loot_roll")) return;
        _roll = Content.OnRoll((ref LootRoll roll) => roll.SetExactLevel(25));
    }

    public override void OnUnload() => _roll?.Dispose();
}
#line default
}

namespace DocSnippets.docs_services_content_2
{
    using System.Threading;
#line 218 "docs/kiln/services/content.md"


public sealed class OpenerLevelLootFloor : Mod
{
    private IDisposable? _roll;
    private Dictionary<EntityId, float> _levels = new();

    public override void OnLoad()
    {
        if (!Capabilities.Is("content.loot_roll")) return;
        Context.Tick.Pre += CaptureLevels;
        _roll = Content.OnRoll((ref LootRoll roll) =>
        {
            var levels = Volatile.Read(ref _levels);
            if (!roll.Opener.IsNone && levels.TryGetValue(roll.Opener, out var floor))
                roll.SetFloor(floor);
        });
    }

    private void CaptureLevels(in TickInfo tick)
    {
        var next = new Dictionary<EntityId, float>();
        if (Capabilities.Is("kiln.players") && Capabilities.Is("kiln.progression"))
        {
            foreach (var player in Players.All)
                if (Progression.Get(player.Entity) is { HasLevel: true } snapshot)
                    next[player.Entity] = snapshot.Level;
        }
        Volatile.Write(ref _levels, next);
    }

    public override void OnUnload() => _roll?.Dispose();
}
#line default
}

namespace DocSnippets.docs_services_content_9
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 1243 "docs/kiln/services/content.md"
// EmberCodex-style: a codex page in the language the player picked in the codex's own settings ("fr-fr"; null: the game's).
static async Task<CodexPage> Page(ItemId item, string? language)
{
    var texts = await Content.LoadTextsAsync(language);              // read once per language, then from memory
    if (!texts.Available)                                            // a server, a language the game does not ship
        return new CodexPage(Items.DisplayName(item) ?? item.ToString(), "", texts.Reason, "");
    if (Items.TextTags(item) is not { } tags)                        // a new item (kiln.content): its definition's texts
        return new CodexPage(Items.DisplayNameIn(item, language) ?? item.ToString(), "", Items.DescriptionIn(item, language) ?? "", "");
    return new CodexPage(
        texts.GetPlain(tags.Name) ?? Items.DisplayNameIn(item, language) ?? item.ToString(),
        texts.GetPlain(tags.Caption) ?? "",
        texts.Get(tags.Description) ?? "",                           // with the game's markup, for a rich-text widget
        texts.GetPlain(tags.Lore) ?? "");
}
record CodexPage(string Name, string Caption, string Description, string Lore);

// The codex's language picker: every language the game ships.
IReadOnlyList<string> languages = Content.TextLanguages;            // ["en-us", "de-de", ...]

// Search every text of one language (Creative Mode Fix-style search over names and descriptions).
var german = await Content.LoadTextsAsync("de-de");
var hits = german.Where(t => t.Value.Contains("Kupfer", StringComparison.OrdinalIgnoreCase)).Select(t => t.Key).ToList();

// A label drawn every frame (Easy HUD-style): never waits; null until the table is read, then the text.
string label = Content.TextIn(0xbe5b2600, null) ?? "…";
#line default
        }
    }
}

namespace DocSnippets.docs_services_content_10
{
    using static DocSnippets.docs_services_content_10.Stubs;
    internal static class Stubs
    {
        public static Dictionary<RegistryId, RegistryId> spells => default!;
    }
    [RegistryEntryPoints(RegistryEntryPoint.WorldLoad)]
    public sealed partial class Snippet : Mod
    {
        public override void OnRegistry(RegistryContext context)
        {
            if (!Kiln.Registry.Registries.Available) return;
            var registry = Kiln.Registry.Registries.For(context);
#line 1304 "docs/kiln/services/content.md"
// Find-style chest filter: the group heading in the player's language, refreshed until the game's words are there.
string Heading(ItemInfo item) => $"{Content.CategoryLabel(item.Category)} · {Content.RarityLabel(item.Rarity)}";
var label = Content.RarityLabel(ItemRarity.Legendary, "fr-fr");
if (label.DisplayNameSource != DisplayNameSource.Game) Log.Info($"{label.DisplayName}: {label.Reason}");
#line default
        }
    }
}
