// SPDX-License-Identifier: MIT
// Names for players on Kiln.Taming's types (owner 11-29: every type that names a game thing has DisplayName, never null or
// empty, with its DisplayNameSource; docs/kiln/modding/display-names.md): a choice names its slot's item and its menu label
// leads with that name, never the slot's id; an owner view's spent cost names its item.
using Kiln;
using Xunit;

namespace Kiln.TamingTests;

public sealed class TamingDisplayNameTests : IDisposable
{
    private static readonly ItemId CatBait = new(786589544);   // Food_T2_Cat_Bait, "Cat Food Bait" in Kiln.Items' items.tsv

    // never a developer's own client catalog in a unit test
    public TamingDisplayNameTests() => DisplayNames.EnglishOverride = _ => null;

    public void Dispose() => DisplayNames.ResetForTests();

    private static InventorySlot Slot(int slot, ItemId item, int count) =>
        new(new SlotId((ulong)slot), item, count, EntityId.None, 0, null, default, 0, false, false, false, 0);

    [Fact]
    public void A_choice_names_its_item_and_its_label_leads_with_that_name()
    {
        var f = new TamingFixture().With(TamingFixture.Def(new FeedStep(CatBait, 2)));
        f.Costs.Inventory = [Slot(2, CatBait, 4)];
        var p = f.Begin().Progress!;
        var c = f.Engine.Choices(f.A, p.Id).Choices.Single();
        Assert.Equal("Cat Food Bait", c.DisplayName);
        Assert.Equal(DisplayNameSource.Catalog, c.DisplayNameSource);
        Assert.Equal("Cat Food Bait x4", c.Label);                     // red: the slot's id and count
    }

    [Fact]
    public void An_item_no_source_names_still_has_a_readable_name()
    {
        var f = new TamingFixture().With(TamingFixture.Def(new FeedStep(TamingFixture.Other, 2)));   // 0x99: no item Kiln knows
        f.Costs.Inventory = [Slot(3, TamingFixture.Other, 5)];
        var p = f.Begin().Progress!;
        var c = f.Engine.Choices(f.A, p.Id).Choices.Single();
        Assert.Equal("Item 00000099", c.DisplayName);                  // made from its id: never empty
        Assert.Equal(DisplayNameSource.Derived, c.DisplayNameSource);
        Assert.Equal("Item 00000099 x5", c.Label);
        Assert.Equal("Nothing", (c with { Selection = c.Selection with { ExpectedItem = ItemId.None } }).DisplayName);
    }

    [Fact]
    public void A_long_name_loses_its_end_never_the_count()
    {
        var label = TamingEngine.ChoiceLabel(new string('a', 80), 12);
        Assert.Equal(64, label.Length);
        Assert.EndsWith("a x12", label);
        Assert.Equal("Cat Food Bait x1", TamingEngine.ChoiceLabel("Cat Food Bait", 1));
        // a surrogate pair across the cut goes whole, never half of it
        Assert.Equal(new string('a', 60) + " x3", TamingEngine.ChoiceLabel(new string('a', 60) + "\U0001F43A" + "tail", 3));
    }

    [Fact]
    public void A_spent_cost_in_the_owners_view_names_its_item()
    {
        var spent = new TamingCostView(CatBait, 2, CostState.Committed);
        Assert.Equal("Cat Food Bait", spent.DisplayName);
        Assert.Equal(DisplayNameSource.Catalog, spent.DisplayNameSource);
        Assert.Equal("Nothing", new TamingCostView(ItemId.None, 0, CostState.Refused).DisplayName);
        Assert.Equal(DisplayNameSource.Derived, new TamingCostView(ItemId.None, 0, CostState.Refused).DisplayNameSource);
    }
}
