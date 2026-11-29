// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Admin.Tests;

/// <summary>The <c>displayName</c> of KAP answers (since 0.2.0-dev.31.35, docs/kiln/launcher/admin-protocol.md): what
/// players call a thing, never null and never its debug name as it stands. Here item_search hits (Ops.Items.cs): the
/// item's <see cref="ItemInfo.DisplayName"/>, with a mod's definition name before a derived one; <c>name</c> keeps its
/// meaning (a name a source has, else the mod's, else the debug name) although DisplayName is never null since then.</summary>
public sealed class DisplayNameTests
{
    private static readonly Dictionary<string, string> NoModNames = new(StringComparer.Ordinal);

    private static ItemInfo Item(uint id, string name, string? catalog) =>
        new(new ItemId(id), name, catalog, 20, ItemCategory.Materials, ItemRarity.Common, false, 0, 0, 0, 0, Guid.Empty);

    [Fact]
    public void An_item_hit_has_a_display_name_that_is_never_the_debug_name()
    {
        // Kiln's shipped name
        Assert.Equal("Wood Logs", Ops.ItemHitJson(Item(0x7, "Material_T1_Wood_Logs", "Wood Logs"), NoModNames)["displayName"]!.GetValue<string>());

        // a mod's item: its definition's name; "name" keeps what it said before (the debug name without a mod name)
        var shard = Item(0x9, "Kiln_Sample_FrostShard", null);
        var named = Ops.ItemHitJson(shard, new Dictionary<string, string> { ["Kiln_Sample_FrostShard"] = "Frost Shard" });
        Assert.Equal("Frost Shard", named["displayName"]!.GetValue<string>());
        Assert.Equal("Frost Shard", named["name"]!.GetValue<string>());
        var unnamed = Ops.ItemHitJson(shard, NoModNames);
        Assert.Equal("Kiln_Sample_FrostShard", unnamed["name"]!.GetValue<string>());
        Assert.Equal("Kiln Sample Frost Shard", unnamed["displayName"]!.GetValue<string>());

        // the owner's example: nobody names it, so a readable name is made
        var copper = Ops.ItemHitJson(Item(0x1234, "Material_T2_Ore_Copper", null), NoModNames);
        Assert.Equal("Copper Ore (T2)", copper["displayName"]!.GetValue<string>());
        Assert.Equal("Material_T2_Ore_Copper", copper["name"]!.GetValue<string>());  // not a made name: the debug name, as before
    }

    [Fact]
    public void A_known_name_wins_over_a_mods_name_by_debug_name()
    {
        var logs = Item(0x7, "Material_T1_Wood_Logs", "Wood Logs");
        Assert.Equal("Wood Logs", Ops.ItemDisplayName(logs, new Dictionary<string, string> { ["Material_T1_Wood_Logs"] = "Mod Logs" }));
    }
}
