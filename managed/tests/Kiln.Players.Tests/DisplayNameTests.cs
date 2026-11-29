// SPDX-License-Identifier: MIT
// Names for players of skill nodes, quests, NPCs and world places (since 0.2.0-dev.31.35): ClientSkillNode, GameNodeInfo,
// KnowledgeNpc, QuestEntry, JournalQuest, Spire, FlameShrine, Boss, Survivor and SurvivorInfo answer the game's own text of
// their name tag in the game's text language (English from a Kiln catalog on a server), else a name made from their debug
// name or id; never null. Scripted texts; invented tags and ids, the game's own debug names.
using Xunit;

namespace Kiln.PlayerTests;

[Collection("display names")]
public sealed class DisplayNameTests : IDisposable
{
    private sealed class Texts(string? why = null) : IGameTextSource
    {
        public readonly Dictionary<string, Dictionary<uint, string>> Tables = new(StringComparer.Ordinal);
        public string? Unavailable => why;
        public IReadOnlyList<string> Languages => why is null ? [.. Tables.Keys] : [];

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
    }

    public void Dispose()
    {
        GameTextStore.ResetForTests();
        DisplayNames.ResetForTests();
        GameLanguageSource.ResetForTests();
    }

    private static async Task Client()
    {
        var t = new Texts();
        t.Tables["de-de"] = new() { [11] = "Der Barde", [12] = "Ein neuer Anfang", [13] = "Uralter Turm", [14] = "Flammenschrein", [15] = "Fell" };
        t.Tables["en-us"] = new() { [11] = "The Bard", [12] = "A New Beginning", [13] = "Ancient Spire", [14] = "Flame Shrine", [15] = "Fell" };
        GameTextStore.UseSource(t);
        await GameTextStore.LoadAsync("de-de", default);
        await GameTextStore.LoadAsync("en-us", default);
    }

    private static readonly ProgressFact Fact = new(default, default);

    [Fact]
    public async Task Things_with_a_name_tag_answer_the_games_text_in_its_language()
    {
        await Client();
        var npc = new KnowledgeNpc(0, "NPC_Workshop_Bard01", 0x55, 11, 0, 0, default, null, false);
        Assert.Equal("Der Barde", npc.DisplayName);
        Assert.Equal(DisplayNameSource.Game, npc.DisplayNameSource);
        Assert.Equal("The Bard", npc.DisplayNameIn("en-us"));
        Assert.Equal("npc:NPC_Workshop_Bard01", npc.Name);           // the knowledge name stays

        var journal = new JournalQuest(0, 0x8755c335, 12, default, default, true, false, false, 0, [], 0, [], []);
        Assert.Equal("Ein neuer Anfang", journal.DisplayName);
        var vanilla = new QuestEntry(journal.Name, "NPC_Alchemist_Hint01_HAS_Shelter_Journal", QuestKind.Vanilla, QuestStatus.Active, 0, 1,
            "step1", 12, journal, null);
        Assert.Equal("Ein neuer Anfang", vanilla.DisplayName);
        Assert.Equal("A New Beginning", vanilla.DisplayNameIn("en"));
        Assert.Equal(DisplayNameSource.Game, vanilla.DisplayNameSource);

        Assert.Equal("Uralter Turm", new Spire("grassland", "MapMarker_Tower_Grassland_FastTravel01", 13, default, Fact, null, null).DisplayName);
        Assert.Equal("Flammenschrein", new FlameShrine("grassland_flameshrine_01", ShrineKind.Shrine, "grassland", null, 14, null, Fact).DisplayName);
        Assert.Equal("Fell", new Boss("enemy_fell_boss", "Enemy_Fell_Boss", null, 15, default, null).DisplayName);
        Assert.Equal("Der Barde", new Survivor("NPC_Workshop_Bard01", 11, Fact).DisplayName);
    }

    [Fact]
    public void Without_the_games_texts_the_names_are_made_from_debug_names_and_ids()
    {
        // a dedicated server without a Kiln catalog: no texts at all
        GameTextStore.UseSource(new Texts(GameTextStore.ServerReason));
        GameLanguageSource.Override = () => "en-us";
        var npc = new KnowledgeNpc(0, "NPC_Workshop_Bard01", 0x55, 11, 0, 0, default, null, false);
        Assert.Equal("Workshop Bard", npc.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, npc.DisplayNameSource);
        Assert.Equal("Quest 0x8755c335", new JournalQuest(0, 0x8755c335, 12, default, default, true, false, false, 0, [], 0, [], []).DisplayName);
        Assert.Equal("Grassland Spire", new Spire("grassland", "MapMarker_Tower_Grassland_FastTravel01", 13, default, Fact, null, null).DisplayName);
        Assert.Equal("Grassland Flameshrine", new FlameShrine("grassland_flameshrine_01", ShrineKind.Shrine, "grassland", null, 14, null, Fact).DisplayName);
        Assert.Equal("Fell Boss", new Boss("enemy_fell_boss", "Enemy_Fell_Boss", null, 15, default, null).DisplayName);
        var survivor = new SurvivorInfo(new SurvivorId(0xabcd), "NPC_Workshop_Blacksmith_Assistant_01", true, default, default, default, null, null);
        Assert.Equal("Workshop Blacksmith Assistant", survivor.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, survivor.DisplayNameSource);
        Assert.Equal("Survivor 0000abcd", (survivor with { DebugName = "" }).DisplayName);

        // skill nodes: the game's skill tree is not read here
        var node = new ClientSkillNode(0x81d8b64f, 7, SkillNodeType.PassiveSkill, 1, 1, 0, 1, true, false, 0, 0, 1, 1);
        Assert.Equal("Skill 81d8b64f", node.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, node.DisplayNameSource);
        var defined = new GameNodeInfo(Guid.NewGuid(), 0xbeef, "Kiln_Node_Frost_Mastery", "mymod", "code", "in-tree", 300, -1, null);
        Assert.Equal("Kiln Node Frost Mastery", defined.DisplayName);
    }

    [Fact]
    public void A_kiln_quest_is_named_by_its_definition()
    {
        var def = new QuestDefinition { Id = "intro", Name = UiText.Of(("en", "The Forge"), ("de", "Die Schmiede")) };
        var q = new QuestEntry("mymod:intro", "Die Schmiede", QuestKind.Kiln, QuestStatus.Active, 0, 1, "s1", 0, null, def);
        Assert.Equal(DisplayNameSource.Mod, q.DisplayNameSource);
        Assert.Equal("The Forge", q.DisplayNameIn("en-us"));
        Assert.Equal("Die Schmiede", q.DisplayNameIn("de-de"));
        Assert.Equal("Mymod Intro", (q with { Name = null, Definition = null }).DisplayName);
    }
}
