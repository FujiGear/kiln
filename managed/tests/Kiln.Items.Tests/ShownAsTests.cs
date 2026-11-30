// SPDX-License-Identifier: MIT
// dev.32 items-shownas (Flamebound Ledger, Oryx593): a building tool's slot stores the shape or brush last picked with it,
// and the game's item view (client 26430625 0xd3e130) names and draws it as the tool, by the item's flags. Items.ShownAs,
// ItemInfo.ShownAs and InventorySlot.ShownItem give that item, and the display-name chain names it everywhere: ItemInfo,
// InventorySlot, Items.DisplayName, the registries' entries and Kiln.Api's DisplayNames.Item agree. Ids, names and flags are
// the game's (items.tsv; the flags read from the client's data).
using Xunit;

namespace Kiln;

[Collection("game names")]
public sealed class ShownAsTests : IDisposable
{
    private static readonly ItemId Hammer = new(0x2950da8d);           // Tool_Quickbuilder_Hammer, flags 0x8
    private static readonly ItemId HammerImproved = new(0x57855b62);   // Tool_Quickbuilder_Hammer_Improved, flags 0x8
    private static readonly ItemId TerrainBlock = new(3261257614);     // Blueprint_Terrain_05m, flags 0x8
    private static readonly ItemId DecayTool = new(0xc3dd790f);        // Tool_Building_Decay, flags 0xa0
    private static readonly ItemId DecayBig = new(379859676);          // Building_Decay_Shape_Big, flags 0xa0
    private static readonly ItemId Overgrowth = new(0xbe8b0750);       // Tool_Building_Overgrowth, flags 0x90
    private static readonly ItemId OvergrowthSmall = new(439089072);   // Building_Overgrowth_Shape_Small, flags 0x90
    private static readonly ItemId Sparkworks = new(0x8501d2a1);       // Tool_Building_Screwdriver, flags 0x40
    private static readonly ItemId Summoner = new(0x46783e00);         // NpcSummoner_Intro, flags 0x100
    private static readonly ItemId Logs = new(722268629);              // Material_T1_Wood_Logs

    private static readonly Dictionary<uint, uint> GameFlags = new()
    {
        [Hammer.Value] = 0x8, [HammerImproved.Value] = 0x8, [TerrainBlock.Value] = 0x8, [DecayTool.Value] = 0xa0,
        [DecayBig.Value] = 0xa0, [Overgrowth.Value] = 0x90, [OvergrowthSmall.Value] = 0x90, [Sparkworks.Value] = 0x40,
        [Summoner.Value] = 0x100, [Logs.Value] = 0,
    };

    public ShownAsTests()
    {
        Reset();
        // a server: English from the catalog Kiln ships, no game texts
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        GameLanguageSource.Override = () => "en-us";
    }

    public void Dispose()
    {
        Reset();
        GameLanguageSource.ResetForTests();
    }

    private static void Reset()
    {
        GameTextStore.ResetForTests();
        GameItemTexts.ResetForTests();
        GameNames.ResetForTests();
        DefinedNames.ResetForTests();
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = _ => null;
        DisplayNames.EntryProvidersEnabled = false;
        ItemRegistryNames.ResetForTests();
        ShownItems.ResetForTests();
    }

    private static void KnowGameFlags() => ShownItems.FlagsOverride = id => GameFlags.TryGetValue(id, out var f) ? f : null;

    private static ItemInfo Info(ItemId id, string name, string? catalog, uint flags) =>
        new(id, name, catalog, 1, ItemCategory.Blueprints, ItemRarity.Common, false, 1, 1, 3, flags, Guid.Empty);

    private static InventorySlot Slot(ItemId item) =>
        new(new SlotId(1), item, 1, EntityId.None, 1, null, InventoryCategory.Generic, 0, false, false, false, 0);

    [Fact]
    public void The_item_view_s_flags_pick_the_tool_shown_first_match_first()
    {
        Assert.Equal(Hammer.Value, ShownItems.ShownOf(TerrainBlock.Value, 0x8));        // IsBlueprint
        Assert.Equal(Hammer.Value, ShownItems.ShownOf(Hammer.Value, 0x8));              // the hammer is itself
        Assert.Equal(Hammer.Value, ShownItems.ShownOf(HammerImproved.Value, 0x8));      // the improved one too, as the game shows it
        Assert.Equal(Overgrowth.Value, ShownItems.ShownOf(OvergrowthSmall.Value, 0x90)); // IsBuildingOvergrowthTool (+IsTerraformer)
        Assert.Equal(DecayTool.Value, ShownItems.ShownOf(DecayBig.Value, 0xa0));        // IsBuildingDecayTool (+IsTerraformer)
        Assert.Equal(Sparkworks.Value, ShownItems.ShownOf(0x7c82dca6, 0x80040));        // Prop_Logic_Spawner: IsBuildingScrewdriverTool
        Assert.Equal(Summoner.Value, ShownItems.ShownOf(0x834e9968, 0x100));            // a villager (IsNpc)
        Assert.Equal(Hammer.Value, ShownItems.ShownOf(0x1234, 0x8 | 0x20 | 0x100));     // the first flag in the view's order wins
        Assert.Equal(DecayTool.Value, ShownItems.ShownOf(0x1234, 0x20 | 0x40));
        Assert.Equal(Logs.Value, ShownItems.ShownOf(Logs.Value, 0x2 | 0x80 | 0x200));   // HasPIDE, IsTerraformer, IsCookable: itself
        Assert.Equal(0u, ShownItems.ShownOf(0, 0x8));                                     // no item
    }

    [Fact]
    public void An_item_is_shown_as_itself_when_its_flags_are_not_known()
    {
        // no world registry, no game data (a test, a server before its world): nothing to swap by
        Assert.Equal(TerrainBlock, Items.ShownAs(TerrainBlock));
        Assert.Equal("Single Terrain Block 0,5m", Items.DisplayName(TerrainBlock));
        Assert.Equal(ItemId.None, Items.ShownAs(ItemId.None));
    }

    [Fact]
    public void A_tool_s_slot_is_named_as_its_tool_everywhere()
    {
        KnowGameFlags();
        Assert.Equal(Hammer, Items.ShownAs(TerrainBlock));
        Assert.Equal(DecayTool, Items.ShownAs(DecayBig));
        Assert.Equal(Overgrowth, Items.ShownAs(OvergrowthSmall));
        Assert.Equal(Logs, Items.ShownAs(Logs));

        var hammerSlot = Slot(TerrainBlock);
        Assert.Equal(TerrainBlock, hammerSlot.Item);                                  // what it holds: moves and gives use it
        Assert.Equal(Hammer, hammerSlot.ShownItem);
        Assert.Equal("Construction Hammer", hammerSlot.DisplayName);
        Assert.Equal(DisplayNameSource.Catalog, hammerSlot.DisplayNameSource);
        Assert.Equal("Decay Tool", Slot(DecayBig).DisplayName);
        Assert.Equal("Overgrowth Tool", Slot(OvergrowthSmall).DisplayName);
        Assert.Equal("Wood Logs", Slot(Logs).DisplayName);
        Assert.Equal(ItemId.None, (hammerSlot with { Item = ItemId.None, Count = 0 }).ShownItem);

        Assert.Equal("Construction Hammer", Items.DisplayName(TerrainBlock));
        Assert.Equal("Construction Hammer", Items.DisplayNameIn(TerrainBlock, "en-us"));
        Assert.Equal("Decay Tool", Items.DisplayName(DecayBig));
        Assert.Equal("Construction Hammer", Items.DisplayName(HammerImproved));
        // Kiln.Api's DisplayNames.Item (PlayerItem.DisplayName in Kiln.Players) through the same chain
        Assert.Equal(("Construction Hammer", DisplayNameSource.Catalog), DisplayNames.Item(TerrainBlock.Value, "Blueprint_Terrain_05m"));
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Item(Logs.Value, "Material_T1_Wood_Logs"));
    }

    [Fact]
    public void An_item_definition_is_shown_by_its_own_flags()
    {
        // no override: ItemInfo has its flags itself
        var block = Info(TerrainBlock, "Blueprint_Terrain_05m", "Single Terrain Block 0,5m", 0x8);
        Assert.Equal(Hammer, block.ShownAs);
        Assert.Equal("Construction Hammer", block.DisplayName);
        Assert.Equal(DisplayNameSource.Catalog, block.DisplayNameSource);
        Assert.Equal("Construction Hammer", block.Label);
        Assert.Equal("Single Terrain Block 0,5m", block.CatalogName);                  // lookups by name keep the item's own
        var decay = Info(DecayBig, "Building_Decay_Shape_Big", "Big Shape", 0xa0);
        Assert.Equal(DecayTool, decay.ShownAs);
        Assert.Equal("Decay Tool", decay.DisplayName);
        var logs = Info(Logs, "Material_T1_Wood_Logs", "Wood Logs", 0);
        Assert.Equal(Logs, logs.ShownAs);
        Assert.Equal("Wood Logs", logs.DisplayName);
        // a mod's clone of a shape (no name of its own anywhere) is shown as the hammer too, as the game shows it
        var clone = Info(new ItemId(0xdeadbeef), "Kiln_MyMod_Shape", null, 0x8);
        Assert.Equal("Construction Hammer", clone.DisplayName);
    }

    [Fact]
    public void A_registry_entry_of_a_shape_has_the_tool_s_name()
    {
        ItemRegistryNames.ListOverride = () =>
        [
            Info(TerrainBlock, "Blueprint_Terrain_05m", "Single Terrain Block 0,5m", 0x8),
            Info(DecayBig, "Building_Decay_Shape_Big", "Big Shape", 0xa0),
            Info(Logs, "Material_T1_Wood_Logs", "Wood Logs", 0),
        ];
        ItemRegistryNames.Register();
        Assert.Equal(("Construction Hammer", DisplayNameSource.Catalog), DisplayNames.Entry("items", "game:blueprint_terrain_05m"));
        Assert.Equal(("Decay Tool", DisplayNameSource.Catalog), DisplayNames.Entry("itemInfo", "game:building_decay_shape_big"));
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Entry("items", "game:material_t1_wood_logs"));
        // the same answer as the definition's and a slot's
        Assert.Equal(DisplayNames.Entry("items", "game:blueprint_terrain_05m").Name,
            Info(TerrainBlock, "Blueprint_Terrain_05m", "Single Terrain Block 0,5m", 0x8).DisplayName);
    }

    [Fact]
    public void A_client_reads_the_flags_from_the_item_s_own_data()
    {
        // what a client that joined another's world reads: keen::ItemInfo.flags (+0x5d8 on 26430625) of the item's resource
        var bytes = new byte[0x5d8 + 8];
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(0x5d8), 0xa0);
        Assert.Equal(0xa0u, ShownItems.FlagsIn(bytes, ShownItems.MeasuredFlagsOffset));
        Assert.Null(ShownItems.FlagsIn(bytes, bytes.Length - 3));                         // past the bytes
        Assert.Null(ShownItems.FlagsIn(bytes, -1));                                       // a build without the field
        Assert.Equal(DecayTool.Value, ShownItems.ShownOf(DecayBig.Value, ShownItems.FlagsIn(bytes, 0x5d8)!.Value));
    }
}
