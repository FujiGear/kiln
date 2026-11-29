// SPDX-License-Identifier: MIT
// The display-name chain (since 0.2.0-dev.31.35, docs/kiln/modding/display-names.md): the game's text -> Kiln's shipped
// catalog -> the mod's own name -> a name made from the debug name; never null. Here: Kiln.Api's shared pieces
// (DisplayNames.Pick, GameText, Item, Buff, SkillNode, GameNameTags) and Kiln.Items' members on them (ItemInfo.Label and
// LabelSource, InventorySlot.DisplayName). Scripted texts and invented ids; the item ids and names are items.tsv's.
using Xunit;

namespace Kiln;

[Collection("game names")]
public sealed class DisplayNameChainTests : IDisposable
{
    private static readonly ItemId Logs = new(722268629);      // Material_T1_Wood_Logs, "Wood Logs" in items.tsv
    private static readonly ItemId Copper = new(731732847);    // Material_T2_Ore_Copper, "Copper Ore"

    public DisplayNameChainTests()
    {
        Reset();
        GameLanguageSource.Override = () => "de-de";
    }

    public void Dispose()
    {
        Reset();
        GameLanguageSource.ResetForTests();
        Texts.Reset();
    }

    private static void Reset()
    {
        GameTextStore.ResetForTests();
        GameItemTexts.ResetForTests();
        GameNames.ResetForTests();
        DefinedNames.ResetForTests();
        DisplayNames.ResetForTests();
        // never the machine's own catalog (a developer's client.json) in a unit test
        DisplayNames.EnglishOverride = _ => null;
    }

    private static ScriptedTexts Client()
    {
        var s = new ScriptedTexts();
        s.Tables["en-us"] = new() { [7] = "Wood Logs", [20] = "Chill", [30] = "Lightning Strike" };
        s.Tables["de-de"] = new() { [7] = "<b>Holzscheite</b>", [20] = "Kälte", [30] = "Blitzschlag", [40] = "   " };
        GameTextStore.UseSource(s);
        return s;
    }

    private static ItemInfo Info(ItemId id, string name, string? catalog) =>
        new(id, name, catalog, 100, ItemCategory.Materials, ItemRarity.Common, false, 1, 1, 0, 0, Guid.Empty);

    // ---- the shared pieces --------------------------------------------------------------------------------------

    [Fact]
    public void Pick_takes_the_first_source_that_has_a_name()
    {
        Assert.Equal(("Kälte", DisplayNameSource.Game), DisplayNames.Pick(" Kälte ", "Chill", "Frost", "Buff_Chill"));
        Assert.Equal(("Chill", DisplayNameSource.Catalog), DisplayNames.Pick(null, "Chill", "Frost", "Buff_Chill"));
        Assert.Equal(("Frost", DisplayNameSource.Mod), DisplayNames.Pick("", "  ", "<b>Frost</b>", "Buff_Chill"));
        Assert.Equal(("Buff Chill", DisplayNameSource.Derived), DisplayNames.Pick(null, null, null, "Buff_Chill"));
        Assert.Equal(("Buff 1a2b3c4d", DisplayNameSource.Derived), DisplayNames.Pick(null, null, null, "", "buff_1a2b3c4d"));
        Assert.Equal(("Unnamed", DisplayNameSource.Derived), DisplayNames.Pick(null, null, null, null));
    }

    [Fact]
    public async Task The_games_text_is_the_clients_table_in_the_game_language()
    {
        Client();
        Assert.Null(DisplayNames.GameText(7));                        // not read yet: the read starts, nothing waits
        await Content.LoadTextsAsync("de-de");
        await Content.LoadTextsAsync("en-us");
        Assert.Equal("Holzscheite", DisplayNames.GameText(7));        // the game's language, markup out
        Assert.Equal("Wood Logs", DisplayNames.GameText(7, "en-us"));
        Assert.Null(DisplayNames.GameText(40));                       // blank is no name
        Assert.Null(DisplayNames.GameText(99));
        Assert.Null(DisplayNames.GameText(0));
    }

    [Fact]
    public void A_server_has_English_from_a_Kiln_catalog_only()
    {
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        GameLanguageSource.Override = () => "en-us";
        DisplayNames.EnglishOverride = tag => tag == 7 ? "Wood Logs" : null;
        Assert.Equal("Wood Logs", DisplayNames.GameText(7));
        Assert.Null(DisplayNames.GameText(7, "de-de"));               // no German on a server
        DisplayNames.EnglishOverride = _ => null;                      // a server without a catalog
        Assert.Null(DisplayNames.GameText(7));
    }

    [Fact]
    public void Name_tags_read_by_id_from_the_games_list()
    {
        // a resource with a blob array at 8 of 24-byte elements {id @0, name @4 (16 bytes: a LocaTag GUID)}
        var guidLayout = new GameNameTags.TagLayout(8, 24, 0, 4, 4, 16);
        var b = new TestBlob(16);
        var at = b.Array(8, 3, 24);
        var g = Enumerable.Range(1, 16).Select(i => (byte)i).ToArray();
        b.U32(at, 0x1a2b3c4d);
        b.Bytes(at + 4, g);
        b.U32(at + 24, 0);                                             // no id: left out
        b.Bytes(at + 28, g);
        b.U32(at + 48, 0x55);                                          // a zero GUID: no tag, left out
        var map = GameNameTags.Read(b.Done, guidLayout)!;
        Assert.Equal(new Dictionary<uint, uint> { [0x1a2b3c4d] = GameTextData.Fnv16(g) }, map);

        // {id @0, name @8 (4 bytes: the tag id itself)}, as SkillTreeResource.nodes
        var idLayout = new GameNameTags.TagLayout(0, 12, 0, 4, 8, 4);
        var s = new TestBlob(8);
        var n = s.Array(0, 2, 12);
        s.U32(n, 0x81d8b64f);
        s.U32(n + 8, 30);
        s.U32(n + 12, 0x22);
        s.U32(n + 20, 31);
        Assert.Equal(new Dictionary<uint, uint> { [0x81d8b64f] = 30, [0x22] = 31 }, GameNameTags.Read(s.Done, idLayout));

        Assert.Null(GameNameTags.Read(s.Done, idLayout with { NameSize = 8 }));      // neither a GUID nor a tag id
        Assert.Null(GameNameTags.Read(s.Done, idLayout with { Name = 10 }));         // past the element
        var torn = s.Done;
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(torn.AsSpan(4), 50);  // more elements than the bytes hold
        Assert.Null(GameNameTags.Read(torn, idLayout));
    }

    [Fact]
    public async Task Buffs_and_skill_nodes_are_named_by_the_game_or_from_their_ids()
    {
        Client();
        GameNameTags.Buffs.UseForTests(new() { [0x1a2b3c4d] = 20 });
        GameNameTags.Skills.UseForTests(new() { [0x81d8b64f] = 30 });
        await Content.LoadTextsAsync("de-de");
        await Content.LoadTextsAsync("en-us");
        Assert.Equal(("Kälte", DisplayNameSource.Game), DisplayNames.Buff(0x1a2b3c4d));
        Assert.Equal(("Chill", DisplayNameSource.Game), DisplayNames.Buff(0x1a2b3c4d, "en-us"));
        Assert.Equal(("Buff 00000099", DisplayNameSource.Derived), DisplayNames.Buff(0x99));
        Assert.Equal(("Blitzschlag", DisplayNameSource.Game), DisplayNames.SkillNode(0x81d8b64f));
        Assert.Equal(("Skill 0000beef", DisplayNameSource.Derived), DisplayNames.SkillNode(0xbeef));
        Assert.Equal(("Node Lightning Strike", DisplayNameSource.Derived), DisplayNames.SkillNode(0xbeef, "Node_Lightning_Strike"));
    }

    // ---- items ---------------------------------------------------------------------------------------------------

    [Fact]
    public async Task An_items_label_is_the_games_text_then_the_shipped_name_then_the_mods_then_derived()
    {
        var texts = Client();
        texts.Gate = new ManualResetEventSlim(false);                  // the game's table is read only when the test says so
        GameNames.UseForTests(GameNameLayout.Measured, new() { [Logs.Value] = Guid.NewGuid() }, new(), new(), "de-de", texts: null);
        GameItemTexts.Override = i => i == Logs ? new ItemTextTags(7, 0, 0, 0) : null;
        var logs = Info(Logs, "Material_T1_Wood_Logs", "Wood Logs");
        Assert.Equal("Wood Logs", logs.Label);                         // the game's table is not read yet: the shipped name
        Assert.Equal(DisplayNameSource.Catalog, logs.LabelSource);
        texts.Gate.Set();
        await Content.LoadTextsAsync("de-de");
        Assert.Equal("Holzscheite", logs.Label);                       // then the game's own text, in the game's language
        Assert.Equal(DisplayNameSource.Game, logs.LabelSource);
        Assert.Equal("Wood Logs", logs.DisplayName);                   // DisplayName keeps its meaning: the shipped name
        Assert.Equal("Holzscheite (Material_T1_Wood_Logs, 0x2b0cf1d5)", logs.ToString());

        var mine = new ItemId(0xdeadbeef);
        DefinedNames.Override = (id, lang) => id == mine.Value ? $"Frostklinge ({lang})" : null;
        var blade = Info(mine, "Kiln_Equipment_FrostBlade", null);
        Assert.Null(blade.DisplayName);                                // null still means "the shipped catalog has no name"
        Assert.Equal("Frostklinge (de-de)", blade.Label);
        Assert.Equal(DisplayNameSource.Mod, blade.LabelSource);

        var unknown = Info(new ItemId(0x1234), "Material_T2_Ore_Copper", null);
        Assert.Equal("Copper Ore (T2)", unknown.Label);                 // the owner's example, made readable
        Assert.Equal(DisplayNameSource.Derived, unknown.LabelSource);
        Assert.Equal("Item 0000002a", Info(new ItemId(0x2a), "", null).Label);  // never empty
    }

    [Fact]
    public void A_slot_names_its_item_and_an_empty_slot_is_blank()
    {
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        GameLanguageSource.Override = () => "en-us";
        var slot = new InventorySlot(new SlotId(1), Copper, 3, EntityId.None, 1, null, InventoryCategory.Generic, 0, false, false, false, 0);
        Assert.Equal("Copper Ore", slot.DisplayName);                   // Items.Get has no catalog here: the shipped name by id
        Assert.Equal(DisplayNameSource.Catalog, slot.DisplayNameSource);
        var empty = slot with { Item = ItemId.None, Count = 0 };
        Assert.Equal("", empty.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, empty.DisplayNameSource);
        Assert.Equal("Item 00001234", (slot with { Item = new ItemId(0x1234) }).DisplayName);
    }

    [Fact]
    public void Kiln_Api_names_items_through_Kiln_Items()
    {
        // what Kiln.Players' PlayerItem uses: DisplayNames.Item finds Kiln.Items' ItemNames by reflection
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        GameLanguageSource.Override = () => "en-us";
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Item(Logs.Value, "Material_T1_Wood_Logs"));
        Assert.Equal(("Iron Ore (T3)", DisplayNameSource.Derived), DisplayNames.Item(0x1234, "Material_T3_Ore_Iron"));
        Assert.Equal(("Item 00001234", DisplayNameSource.Derived), DisplayNames.Item(0x1234, null));
    }
}
