// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

/// <summary>An item_search hit (Ops.Items.cs): what the admin pages' item picker shows for an item. Since
/// 0.2.0-dev.31.34 a hit says the item's category, rarity, stack size and level range besides its id, names and
/// whether it is gear (docs/kiln/launcher/admin-protocol.md).</summary>
public sealed class ItemSearchTests
{
    private static readonly Dictionary<string, string> NoModNames = new(StringComparer.Ordinal);

    [Fact]
    public void A_hit_says_what_a_picker_shows()
    {
        var sword = new ItemInfo(new ItemId(328060575), "Weapon_Sword_T2", "Iron Sword", 1, ItemCategory.Weapons, ItemRarity.Rare,
            IsGear: true, LevelMin: 5, LevelMax: 12, EquipSlot: 3, Flags: 0, Guid: Guid.Empty);
        var o = Ops.ItemHitJson(sword, NoModNames);
        Assert.Equal(328060575u, o["id"]!.GetValue<uint>());
        Assert.Equal("Iron Sword", o["name"]!.GetValue<string>());
        Assert.Equal("Weapon_Sword_T2", o["debug"]!.GetValue<string>());
        Assert.True(o["gear"]!.GetValue<bool>());
        Assert.Equal("Weapons", o["category"]!.GetValue<string>());
        Assert.Equal("Rare", o["rarity"]!.GetValue<string>());
        Assert.Equal(1, o["maxStack"]!.GetValue<int>());
        Assert.Equal(5, o["levelMin"]!.GetValue<int>());
        Assert.Equal(12, o["levelMax"]!.GetValue<int>());
        Assert.False(o["blueprint"]!.GetValue<bool>());
    }

    [Fact]
    public void A_stackable_item_a_mod_item_and_values_the_enums_do_not_name()
    {
        var logs = new ItemInfo(new ItemId(7), "Material_T1_Wood_Logs", "Wood Logs", 500, ItemCategory.Materials, ItemRarity.Common,
            IsGear: false, LevelMin: 0, LevelMax: 0, EquipSlot: 0, Flags: 0x8, Guid: Guid.Empty);
        var o = Ops.ItemHitJson(logs, NoModNames);
        Assert.False(o["gear"]!.GetValue<bool>());
        Assert.Equal("Materials", o["category"]!.GetValue<string>());
        Assert.Equal("Common", o["rarity"]!.GetValue<string>());
        Assert.Equal(500, o["maxStack"]!.GetValue<int>());
        Assert.True(o["blueprint"]!.GetValue<bool>());

        // a mod's item: the catalog Kiln ships does not know it, its definition's display name is what players see
        var shard = new ItemInfo(new ItemId(9), "Kiln_Sample_FrostShard", null, 20, ItemCategory.Materials, ItemRarity.Uncommon,
            IsGear: false, LevelMin: 0, LevelMax: 0, EquipSlot: 0, Flags: 0, Guid: Guid.Empty);
        var named = Ops.ItemHitJson(shard, new Dictionary<string, string> { ["Kiln_Sample_FrostShard"] = "Frost Shard" });
        Assert.Equal("Frost Shard", named["name"]!.GetValue<string>());
        Assert.Equal("Kiln_Sample_FrostShard", Ops.ItemHitJson(shard, NoModNames)["name"]!.GetValue<string>());

        // a category or rarity a game update added: its number as text, never a wrong name
        var odd = shard with { Category = (ItemCategory)14, Rarity = (ItemRarity)9 };
        var json = Ops.ItemHitJson(odd, NoModNames);
        Assert.Equal("14", json["category"]!.GetValue<string>());
        Assert.Equal("9", json["rarity"]!.GetValue<string>());
        Assert.IsType<JsonObject>(json);
    }
}
