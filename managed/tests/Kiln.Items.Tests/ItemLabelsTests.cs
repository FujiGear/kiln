// SPDX-License-Identifier: MIT
// The game's words for item categories and rarities (0.2.0-dev.32.12, GreeneyeDS ports row 18): ItemLabelData's layout by the
// reflection's member names and its reader of the UI configuration's references, and Content.CategoryLabel / RarityLabel over a
// scripted text store. Invented GUIDs, tag ids and texts; the member names and the offsets that differ between builds are the
// game's reflection (tools/kfc type dumps of clients 26430625, 27054636 and 27063612).
using Xunit;

namespace Kiln;

[Collection("game names")]
public sealed class ItemLabelsTests : IDisposable
{
    public ItemLabelsTests()
    {
        ItemLabelData.ResetForTests();
        GameTextStore.ResetForTests();
        GameLanguageSource.Override = () => "de-de";
    }

    public void Dispose()
    {
        ItemLabelData.ResetForTests();
        GameTextStore.ResetForTests();
        GameLanguageSource.ResetForTests();
    }

    // The reflection of the members Kiln reads, as the dumps have them; `crafting` moved by 0x460 between 26430625 and 27054636.
    private static ItemLabelData.FieldLookup Reflection(int crafting, string rarityType = "keen::UiLocaTagReference", bool consumables = true) =>
        (type, field) => (type, field) switch
        {
            ("keen::FbUiBundle", "locatags") => ("keen::FbUiLocaLinks", 0x10),
            ("keen::FbUiLocaLinks", "rpgTerms") => ("keen::FbUiLocaRpgTerms", 0x40),
            ("keen::FbUiLocaLinks", "crafting") => ("keen::FbUiLocaCrafting", crafting),
            ("keen::FbUiLocaCrafting", "categories") => ("keen::FbUiLocaCraftingCategories", 0xe0),
            ("keen::FbUiLocaCraftingCategories", "consumables") when consumables => ("keen::UiLocaTagReference", 0xa0),
            ("keen::FbUiLocaCraftingCategories", "collectible") => ("keen::UiLocaTagReference", 0x120),
            ("keen::FbUiLocaCraftingCategories", "weapons") => ("keen::UiLocaTagReference", 0x30),
            ("keen::FbUiLocaRpgTerms", "rarityCommon") => (rarityType, 0x1d90),
            ("keen::FbUiLocaRpgTerms", "rarityLegendary") => (rarityType, 0x1dd0),
            _ => null,
        };

    private static int Size(string type) => type switch
    {
        "keen::FbUiBundle" => 83600,
        "keen::UiLocaTagReference" => 16,
        "keen::uint32" => 4,
        _ => 1,
    };

    private static readonly Guid Consumables = Guid.Parse("7e57c0de-0000-4000-8000-0000000000a0"),
        Collectibles = Guid.Parse("7e57c0de-0000-4000-8000-000000000120"),
        Legendary = Guid.Parse("7e57c0de-0000-4000-8000-000000001dd0");

    private static uint Tag(Guid g) => GameTextData.Fnv16(g.ToByteArray());

    [Fact]
    public void The_layout_follows_the_members_by_name_on_every_build()
    {
        // client 26430625 (crafting +0xb1b0) and 27054636 / 27063612 (+0xb610): the same names, other offsets
        var old = ItemLabelData.Layout(ItemLabelData.Bundle, ItemLabelData.Paths, Reflection(0xb1b0), Size);
        var now = ItemLabelData.Layout(ItemLabelData.Bundle, ItemLabelData.Paths, Reflection(0xb610), Size);
        Assert.Equal(0x10 + 0xb1b0 + 0xe0 + 0xa0, old["locatags.crafting.categories.consumables"]);
        Assert.Equal(0x10 + 0xb610 + 0xe0 + 0xa0, now["locatags.crafting.categories.consumables"]);
        Assert.Equal(0x10 + 0x40 + 0x1dd0, now["locatags.rpgTerms.rarityLegendary"]);
        // a member the reflection does not have is left out (the fake has no `tools`), never guessed
        Assert.False(now.ContainsKey("locatags.crafting.categories.tools"));
        // a leaf whose type is no longer a 16-byte reference is left out, not read as one
        var changed = ItemLabelData.Layout(ItemLabelData.Bundle, ItemLabelData.Paths, Reflection(0xb610, "keen::uint32"), Size);
        Assert.False(changed.ContainsKey("locatags.rpgTerms.rarityLegendary"));
        Assert.True(changed.ContainsKey("locatags.crafting.categories.consumables"));
        // a dedicated server's empty FbUiBundle: nothing
        Assert.Empty(ItemLabelData.Layout(ItemLabelData.Bundle, ItemLabelData.Paths, (_, _) => null, _ => 1));
    }

    [Fact]
    public void Every_category_and_rarity_names_a_member_or_says_the_game_has_none()
    {
        Assert.Equal("locatags.crafting.categories.collectible", ItemLabelData.CategoryField(ItemCategory.Collectibles));
        Assert.Equal("locatags.crafting.categories.buildTools", ItemLabelData.CategoryField(ItemCategory.BuildTools));
        foreach (var none in new[] { ItemCategory.Instrument, ItemCategory.FishingRod, ItemCategory.AnimalFood, ItemCategory.WeaponGem, ItemCategory.ColorPalette })
            Assert.Null(ItemLabelData.CategoryField(none));
        foreach (var r in Enum.GetValues<ItemRarity>())
            Assert.Equal("locatags.rpgTerms.rarity" + r, ItemLabelData.RarityField(r));
        Assert.Equal(11 + 5, ItemLabelData.Paths.Count);
    }

    [Fact]
    public void The_reader_hashes_each_reference_and_leaves_empty_ones_out()
    {
        var layout = ItemLabelData.Layout(ItemLabelData.Bundle, ItemLabelData.Paths, Reflection(0xb610), Size);
        var bytes = new byte[83600];
        Consumables.ToByteArray().CopyTo(bytes, layout["locatags.crafting.categories.consumables"]);
        Legendary.ToByteArray().CopyTo(bytes, layout["locatags.rpgTerms.rarityLegendary"]);
        var tags = ItemLabelData.Parse(bytes, layout);
        Assert.Equal(Tag(Consumables), tags["locatags.crafting.categories.consumables"]);
        Assert.Equal(Tag(Legendary), tags["locatags.rpgTerms.rarityLegendary"]);
        Assert.False(tags.ContainsKey("locatags.rpgTerms.rarityCommon"));     // all zero: the game gives it no text
        Assert.Empty(ItemLabelData.Parse(bytes.AsSpan(0, 64), layout));        // outside the bytes: nothing read
    }

    private static ScriptedTexts Texts()
    {
        var s = new ScriptedTexts();
        s.Tables["en-us"] = new() { [Tag(Consumables)] = "Consumables", [Tag(Legendary)] = "<b>Legendary</b>" };
        s.Tables["de-de"] = new() { [Tag(Consumables)] = "Verbrauchsgüter", [Tag(Legendary)] = "Legendär" };
        GameTextStore.UseSource(s);
        return s;
    }

    private static GameLabel Settled(Func<GameLabel> ask)
    {
        var until = DateTime.UtcNow.AddSeconds(10);
        GameLabel l;
        while ((l = ask()).Reason.Contains("being read", StringComparison.Ordinal) && DateTime.UtcNow < until) Thread.Sleep(5);
        return l;
    }

    private static Dictionary<string, uint> Read() => new()
    {
        ["locatags.crafting.categories.consumables"] = Tag(Consumables),
        ["locatags.crafting.categories.collectible"] = Tag(Collectibles),
        ["locatags.rpgTerms.rarityLegendary"] = Tag(Legendary),
    };

    [Fact]
    public void A_label_is_the_games_word_in_the_players_language_or_the_one_asked_for()
    {
        Texts();
        ItemLabelData.UseForTests(Read());
        var first = Content.CategoryLabel(ItemCategory.Consumables);                // starts both reads, never waits
        Assert.Equal(DisplayNameSource.Derived, first.DisplayNameSource);
        Assert.Equal("Consumables", first.DisplayName);
        Assert.NotEqual("", first.Reason);
        var de = Settled(() => Content.CategoryLabel(ItemCategory.Consumables));
        Assert.Equal(new GameLabel("Verbrauchsgüter", DisplayNameSource.Game, Tag(Consumables), "de-de", ""), de);
        var en = Settled(() => Content.CategoryLabel(ItemCategory.Consumables, "en"));
        Assert.Equal(("Consumables", DisplayNameSource.Game, "en-us"), (en.DisplayName, en.DisplayNameSource, en.Language));
        var legendary = Settled(() => Content.RarityLabel(ItemRarity.Legendary, "en-us"));
        Assert.Equal("Legendary", legendary.DisplayName);                          // the game's markup taken out
        Assert.Equal(DisplayNameSource.Game, legendary.DisplayNameSource);
        Assert.Equal("Legendär", Content.RarityLabel(ItemRarity.Legendary).ToString());
        // the tag id gives the word in any language through the texts API
        Assert.Equal("Consumables", Content.TextIn(de.LocaId, "en-us"));
    }

    [Fact]
    public void Where_the_game_has_no_word_the_label_is_Kilns_with_the_reason()
    {
        Texts();
        ItemLabelData.UseForTests(Read());
        // a category the game's UI names nowhere: Kiln's English, no tag
        var rod = Content.CategoryLabel(ItemCategory.FishingRod);
        Assert.Equal(new GameLabel("Fishing Rod", DisplayNameSource.Derived, 0, "de-de", "the game's UI has no word of its own for this category"), rod);
        Assert.Equal("Color Palette", Content.CategoryLabel(ItemCategory.ColorPalette).DisplayName);
        // a member this build's UI configuration lacks
        var tools = Settled(() => Content.CategoryLabel(ItemCategory.Tools));
        Assert.Equal(DisplayNameSource.Derived, tools.DisplayNameSource);
        Assert.Contains("locatags.crafting.categories.tools", tools.Reason);
        // a tag the language's table has no text for
        var collectibles = Settled(() => Content.CategoryLabel(ItemCategory.Collectibles));
        Assert.Equal(("Collectibles", DisplayNameSource.Derived, Tag(Collectibles)), (collectibles.DisplayName, collectibles.DisplayNameSource, collectibles.LocaId));
        Assert.Contains($"0x{Tag(Collectibles):x8}", collectibles.Reason);
        // a language the game does not ship
        var xx = Settled(() => Content.RarityLabel(ItemRarity.Legendary, "xx-yy"));
        Assert.Equal(("Legendary", DisplayNameSource.Derived), (xx.DisplayName, xx.DisplayNameSource));
        Assert.Equal(GameTextStore.NotShipped("xx-yy", ["en-us", "de-de"]), xx.Reason);
        // a value this Kiln does not name
        Assert.Equal("Category 14", Content.CategoryLabel((ItemCategory)14).DisplayName);
    }

    [Fact]
    public void A_dedicated_server_answers_Kilns_words_and_the_row_says_wrong_side()
    {
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        Assert.Equal(GameTextStore.ServerReason, ItemLabelData.Unavailable);
        var l = Content.RarityLabel(ItemRarity.Epic);
        Assert.Equal(new GameLabel("Epic", DisplayNameSource.Derived, 0, "de-de", GameTextStore.ServerReason), l);
        Assert.Equal("Build Tools", Content.CategoryLabel(ItemCategory.BuildTools).DisplayName);
    }

    [Fact]
    public void A_failed_read_is_a_reason_and_is_tried_again_later()
    {
        Texts();
        ItemLabelData.UseForTests(null, "the game's keen::FbUiBundle resource is not loaded yet");
        _ = Content.CategoryLabel(ItemCategory.Consumables);
        ItemLabelData.WaitForTests();
        var l = Content.CategoryLabel(ItemCategory.Consumables);
        Assert.Equal(DisplayNameSource.Derived, l.DisplayNameSource);
        Assert.Equal("the game's keen::FbUiBundle resource is not loaded yet", l.Reason);
    }
}
