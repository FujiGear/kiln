// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

/// <summary>What content_search and content_entry (Ops.Content.cs) say an entry is to a player, since
/// 0.2.0-dev.31.35: the admin pages never show a debug name as the name (owner 2026-11-29), so an entry of the items
/// and loot registries carries its item's display name, rarity and category, a recipe what it makes, and a recipe's or
/// drop table's stacks their items' names (docs/kiln/launcher/admin-protocol.md).</summary>
public sealed class ContentNamesTests
{
    private static readonly Dictionary<string, string> NoModNames = new(StringComparer.Ordinal);

    private static readonly ItemInfo Sword = new(new ItemId(328060575), "Weapon_Sword_T2", "Iron Sword", 1, ItemCategory.Weapons, ItemRarity.Rare,
        IsGear: true, LevelMin: 5, LevelMax: 12, EquipSlot: 3, Flags: 0, Guid: Guid.Empty);

    private static readonly ItemInfo Logs = new(new ItemId(7), "Material_T1_Wood_Logs", "Wood Logs", 500, ItemCategory.Materials, ItemRarity.Common,
        IsGear: false, LevelMin: 0, LevelMax: 0, EquipSlot: 0, Flags: 0, Guid: Guid.Empty);

    [Fact]
    public void An_item_entry_says_what_players_call_it()
    {
        var o = Ops.ContentHitJson(328060575, "Weapon_Sword_T2", modified: true, Sword, NoModNames);
        Assert.Equal("0x138dce9f", o["id"]!.GetValue<string>());
        Assert.Equal("Weapon_Sword_T2", o["name"]!.GetValue<string>());
        Assert.True(o["modified"]!.GetValue<bool>());
        Assert.Equal("Iron Sword", o["display"]!.GetValue<string>());
        Assert.Equal(328060575u, o["item"]!.GetValue<uint>());
        Assert.Equal("Weapon_Sword_T2", o["icon"]!.GetValue<string>());
        Assert.Equal("Rare", o["rarity"]!.GetValue<string>());
        Assert.Equal("Weapons", o["category"]!.GetValue<string>());
        Assert.True(o["gear"]!.GetValue<bool>());
    }

    [Fact]
    public void A_recipe_is_named_after_what_it_makes()
    {
        var o = Ops.ContentHitJson(0x9d12c556, "Recipe_Weapon_Sword_T2", modified: false, Sword, NoModNames);
        Assert.Equal("0x9d12c556", o["id"]!.GetValue<string>());
        Assert.Equal("Recipe_Weapon_Sword_T2", o["name"]!.GetValue<string>());
        Assert.Equal("Iron Sword", o["display"]!.GetValue<string>());
        Assert.Equal(328060575u, o["item"]!.GetValue<uint>());
        Assert.Equal("Weapon_Sword_T2", o["icon"]!.GetValue<string>());
        Assert.Equal("Rare", o["rarity"]!.GetValue<string>());
    }

    [Fact]
    public void An_entry_nobody_has_a_name_for_sends_no_name_never_the_debug_name()
    {
        // a drop table (or a recipe that makes nothing): what the older Kiln.Admin sent, and nothing more
        var drop = Ops.ContentHitJson(0xb7518750, "Drop_Wolf", modified: false, null, NoModNames);
        Assert.Equal(new[] { "id", "name", "modified" }, drop.Select(p => p.Key).ToArray());

        // an item the catalog Kiln ships does not know: its number and icon key, but no display name
        var shard = new ItemInfo(new ItemId(9), "Kiln_Sample_FrostShard", null, 20, ItemCategory.Materials, ItemRarity.Uncommon,
            IsGear: false, LevelMin: 0, LevelMax: 0, EquipSlot: 0, Flags: 0, Guid: Guid.Empty);
        var unknown = Ops.ContentHitJson(9, "Kiln_Sample_FrostShard", modified: false, shard, NoModNames);
        Assert.False(unknown.ContainsKey("display"));
        Assert.Equal(9u, unknown["item"]!.GetValue<uint>());
        Assert.Equal("Kiln_Sample_FrostShard", unknown["icon"]!.GetValue<string>());
        Assert.Equal("Uncommon", unknown["rarity"]!.GetValue<string>());
        Assert.False(unknown.ContainsKey("gear"));

        // a mod's item: the name its definition gives it
        var named = Ops.ContentHitJson(9, "Kiln_Sample_FrostShard", modified: false, shard, new Dictionary<string, string> { ["Kiln_Sample_FrostShard"] = "Frost Shard" });
        Assert.Equal("Frost Shard", named["display"]!.GetValue<string>());
    }

    [Fact]
    public void A_search_ranks_by_the_name_players_see_as_by_the_debug_name()
    {
        // "iron sword" is nobody's debug name: the entry players call exactly that comes first, as an exact debug name does
        Assert.Equal(0, Ops.ContentSearchRank("Weapon_Sword_T2", "Iron Sword", "iron sword"));
        Assert.Equal(1, Ops.ContentSearchRank("Weapon_Sword_T4", "Iron Sword of Dawn", "iron sword"));
        Assert.Equal(2, Ops.ContentSearchRank("Weapon_Sword_T5", "Glowing Iron Sword", "iron sword"));
        // the debug name as before (equal, starts with, has it); whichever of the two names ranks better counts
        Assert.Equal(0, Ops.ContentSearchRank("Weapon_Sword_T2", null, "weapon_sword_t2"));
        Assert.Equal(1, Ops.ContentSearchRank("Weapon_Sword_T2", "Iron Sword", "weapon"));
        Assert.Equal(1, Ops.ContentSearchRank("Weapon_Sword_T2", "Iron Sword", "iron"));
        Assert.Equal(2, Ops.ContentSearchRank("Drop_Wolf", null, "wolf"));
    }

    [Fact]
    public void Recipe_search_tracks_edits_and_reverts_in_one_pack_generation()
    {
        var index = new Ops.RecipeResults();
        uint output = 7;
        var reads = 0;
        uint Read() { reads++; return output; }

        Assert.Equal(7u, index.ResultOf(0x12, false, Read));
        Assert.Equal(7u, index.ResultOf(0x12, false, Read));
        Assert.Equal(1, reads); // ordinary searches reuse the unmodified recipe
        output = 9;
        Assert.Equal(9u, index.ResultOf(0x12, true, Read));
        output = 10;
        Assert.Equal(10u, index.ResultOf(0x12, true, Read));
        output = 7;
        Assert.Equal(7u, index.ResultOf(0x12, false, Read)); // reverted with the same recipe count
        Assert.Equal(4, reads);
        Assert.Equal(0u, index.ResultOf(0x13, false, () => 0));
    }

    [Fact]
    public void A_recipe_stack_names_its_item()
    {
        var o = Ops.RecipeStackJson(new RecipeStack(new ItemId(7), 6), "Material_T1_Wood_Logs", Logs, NoModNames);
        Assert.Equal("0x00000007", o["item"]!.GetValue<string>());
        Assert.Equal(7u, o["id"]!.GetValue<uint>());
        Assert.Equal("Material_T1_Wood_Logs", o["name"]!.GetValue<string>());
        Assert.Equal("Wood Logs", o["display"]!.GetValue<string>());
        Assert.Equal(6, o["count"]!.GetValue<int>());
        Assert.Equal(0u, o["category"]!.GetValue<uint>());

        // "any item of a category": no item, so no name of one
        var any = Ops.RecipeStackJson(new RecipeStack(ItemId.None, 2, 0x1234), null, null, NoModNames);
        Assert.Null(any["name"]);
        Assert.False(any.ContainsKey("display"));
        Assert.Equal(0x1234u, any["category"]!.GetValue<uint>());
        Assert.IsType<JsonObject>(any);
    }
}
