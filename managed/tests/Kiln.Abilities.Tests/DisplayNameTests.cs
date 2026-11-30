// SPDX-License-Identifier: MIT
// Buff, skill node and player item names for players (since 0.2.0-dev.31.35): EntityBuff, PlayerBuff, SkillNode,
// UnlockedSkillNode and PlayerItem answer the game's own text of their name tag (BuffTypeCollectionResource.buffs[].name,
// SkillTreeResource.nodes[].name) in the game's text language, else a name made from their id; never null. Scripted texts and
// name tags; invented ids. The tag tables' readers are Kiln.Items.Tests' DisplayNameChainTests.
using Kiln;
using Xunit;

namespace Kiln.AbilitiesTests;

public sealed class DisplayNameTests : IDisposable
{
    private const uint Chill = 0x1a2b3c4d, Lightning = 0x81d8b64f;

    private sealed class Texts : IGameTextSource
    {
        public readonly Dictionary<string, Dictionary<uint, string>> Tables = new(StringComparer.Ordinal);
        public string? Unavailable => null;
        public IReadOnlyList<string> Languages => [.. Tables.Keys];

        public Dictionary<uint, string>? Read(string language, out string reason)
        {
            reason = Tables.ContainsKey(language) ? "" : GameTextStore.NotShipped(language, Languages);
            return Tables.TryGetValue(language, out var t) ? new Dictionary<uint, string>(t) : null;
        }
    }

    public DisplayNameTests()
    {
        GameTextStore.ResetForTests();
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = _ => null;
        GameLanguageSource.Override = () => "de-de";
        var t = new Texts();
        t.Tables["de-de"] = new() { [20] = "Kälte", [30] = "<i>Blitzschlag</i>" };
        t.Tables["en-us"] = new() { [20] = "Chill", [30] = "Lightning Strike" };
        GameTextStore.UseSource(t);
        GameNameTags.Buffs.UseForTests(new() { [Chill] = 20 });
        GameNameTags.Skills.UseForTests(new() { [Lightning] = 30 });
    }

    public void Dispose()
    {
        GameTextStore.ResetForTests();
        DisplayNames.ResetForTests();
        GameLanguageSource.ResetForTests();
    }

    private static async Task Loaded()
    {
        await GameTextStore.LoadAsync("de-de", default);
        await GameTextStore.LoadAsync("en-us", default);
    }

    [Fact]
    public async Task Buffs_are_named_by_the_game_in_its_language()
    {
        await Loaded();
        var onCreature = new EntityBuff(Chill, "Debuff");
        Assert.Equal("Kälte", onCreature.DisplayName);
        Assert.Equal(DisplayNameSource.Game, onCreature.DisplayNameSource);
        Assert.Equal("Chill", onCreature.DisplayNameIn("en-us"));
        Assert.Equal("Kälte", onCreature.DisplayNameIn(null));
        var onPlayer = new PlayerBuff(Chill, "Debuff");
        Assert.Equal("Kälte", onPlayer.DisplayName);
        Assert.Equal("Chill", onPlayer.DisplayNameIn("en"));

        var unknown = new PlayerBuff(0x99, "Buff");
        Assert.Equal("Buff 00000099", unknown.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, unknown.DisplayNameSource);
        Assert.Equal("Buff 00000099", new EntityBuff(0x99, "Buff").DisplayNameIn("fr-fr"));  // a language the game has no table of
    }

    [Fact]
    public async Task Skill_nodes_are_named_by_the_game_in_its_language()
    {
        await Loaded();
        var node = new SkillNode(Lightning, SkillNodeType.ActiveSkill, 1, 0, 0, 1, 0, 1, 1, 7, 0, 0);
        Assert.Equal("Blitzschlag", node.DisplayName);               // markup out
        Assert.Equal(DisplayNameSource.Game, node.DisplayNameSource);
        Assert.Equal("Lightning Strike", node.DisplayNameIn("en-us"));
        Assert.Equal("Blitzschlag", new UnlockedSkillNode(Lightning, 1, 0, 1).DisplayName);
        var other = new UnlockedSkillNode(0xbeef, 1, 0, 1);
        Assert.Equal("Skill 0000beef", other.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, other.DisplayNameSource);
    }

    [Fact]
    public void Before_the_games_texts_are_read_a_name_is_made_from_the_id()
    {
        // nothing waits: the first question starts the read and is answered with the derived name
        Assert.Equal("Buff 1a2b3c4d", new EntityBuff(Chill, "Debuff").DisplayName);
    }

    [Fact]
    public void A_player_item_is_named_through_Kiln_Items_or_from_its_debug_name()
    {
        DisplayNames.ItemOverride = (id, _) => id == 0x2b0cf1d5 ? ("Holzscheite", DisplayNameSource.Game) : null;
        var logs = new PlayerItem(0x2b0cf1d5);
        Assert.Equal("Holzscheite", logs.DisplayName);
        Assert.Equal(DisplayNameSource.Game, logs.DisplayNameSource);
        Assert.Equal("Item 00001234", new PlayerItem(0x1234).DisplayName);   // no debug name readable here: the id
        Assert.Equal("Nothing", new PlayerItem(0).DisplayName);              // never empty (owner): no item is "Nothing"
        Assert.Equal(DisplayNameSource.Derived, new PlayerItem(0).DisplayNameSource);
    }

    [Fact]
    public void A_player_item_is_named_as_the_game_shows_it_in_a_hand_or_slot()
    {
        // since 0.2.0-dev.32.1 (Oryx593): the Construction Hammer's slot holds the shape last picked with it, and the game
        // names it as the hammer; a player's held, worn or used item is named that way, the item itself keeps its own name
        const uint terrainBlock = 3261257614;                                 // Blueprint_Terrain_05m
        DisplayNames.ItemOverride = (id, _) => id == terrainBlock ? ("Single Terrain Block 0,5m", DisplayNameSource.Catalog) : null;
        DisplayNames.ItemAsShownOverride = (id, _) => id == terrainBlock ? ("Construction Hammer", DisplayNameSource.Catalog) : null;
        var held = new PlayerItem(terrainBlock);
        Assert.Equal("Construction Hammer", held.DisplayName);
        Assert.Equal(DisplayNameSource.Catalog, held.DisplayNameSource);
        Assert.Equal(("Single Terrain Block 0,5m", DisplayNameSource.Catalog), DisplayNames.Item(terrainBlock, null));
        Assert.Equal("Item 00001234", new PlayerItem(0x1234).DisplayName);
        Assert.Equal("Nothing", new PlayerItem(0).DisplayName);
    }
}
