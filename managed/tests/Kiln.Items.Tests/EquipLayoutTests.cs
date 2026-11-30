// SPDX-License-Identifier: MIT
// Equipment layouts offline (GitHub issue 168): the argument rules (a bad argument throws, a stale state is a result),
// the wire form, the native mirrors against kiln_items_layout.h and the result model (the indeterminate result apart).
// The native checks, planner and executor have their host test (native/services/items/tests/layout_test.cpp); what the
// game does with a layout is not shown offline.
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.ItemsTests;

public sealed unsafe class EquipLayoutTests
{
    private static readonly Guid Session = Guid.Parse("01234567-89ab-4cde-8123-0123456789ab");
    private static readonly EventEntityKey Player = new(1, true, 123, 9, 4, 20);
    private static readonly EquipmentSetScope Scope = new(Session, 7, Player);
    private static readonly EntityId Storage1 = new(2101), Storage2 = new(2102);

    private static ItemInstanceRef Ref(uint entity, uint item) => EquipmentSetTests.Ref(entity, item, entity - 4000);
    private static SlotId Cell(EntityId page, int i) => SlotId.Of(page, i);

    private static readonly ItemInstanceRef Helm = Ref(5001, 0x10000001), Ring = Ref(5002, 0x20000001), Buckler = Ref(5003, 0x30000001);
    private static readonly ItemInstanceRef Crown = Ref(5011, 0x10000002), Ring2 = Ref(5012, 0x20000001);

    // the issue's A -> B: two occupied replacements (each worn item returns into its replacement's cell) and one clear
    private static GearLayout ToB() => new(Scope, [
        GearLayoutSlot.Replace(EquipmentSlot.ArmourHead, Helm, Cell(Storage1, 0), Crown, Cell(Storage1, 0)),
        GearLayoutSlot.Replace(EquipmentSlot.Ring0, Ring, Cell(Storage1, 1), Ring2, Cell(Storage1, 1)),
        GearLayoutSlot.Clear(EquipmentSlot.Shield, Buckler, Cell(Storage2, 0)),
    ]);

    private static void Bad(GearLayout? layout, string contains)
    {
        var e = Assert.Throws<ArgumentException>(() => GearLayoutRules.Check(layout, "layout"));
        Assert.Contains(contains, e.Message);
    }

    [Fact]
    public void TheIssuesLayoutsAreValidAndCopied()
    {
        var slots = new List<GearLayoutSlot>(ToB().Slots);
        var layout = new GearLayout(Scope, slots, [Cell(Storage2, 5)]);
        slots.Clear();
        Assert.Equal(3, layout.Slots.Count);
        Assert.Single(layout.ExpectEmpty);
        var (wire, empties) = GearLayoutRules.Check(layout, "layout");
        Assert.Equal(3, wire.Length);
        Assert.Single(empties);
        Assert.Empty(new GearLayout(Scope, [GearLayoutSlot.Empty(EquipmentSlot.Glider)]).ExpectEmpty);
    }

    [Fact]
    public void TheFactoriesSayWhatASlotHoldsAndGets()
    {
        var r = GearLayoutSlot.Replace(EquipmentSlot.Ring1, Ring, Cell(Storage2, 1), Ring2, Cell(Storage1, 1));
        Assert.Equal((Ring, Cell(Storage2, 1), Ring2, Cell(Storage1, 1)), (r.Worn, r.ReturnTo, r.Incoming, r.Source));
        var f = GearLayoutSlot.Fill(EquipmentSlot.Shield, Buckler, Cell(Storage2, 0));
        Assert.True(f.Worn.IsNone && f.ReturnTo.IsNone && f.Incoming == Buckler);
        var c = GearLayoutSlot.Clear(EquipmentSlot.Shield, Buckler, Cell(Storage2, 0));
        Assert.True(c.Incoming.IsNone && c.Source.IsNone && c.Worn == Buckler);
        var e = GearLayoutSlot.Empty(EquipmentSlot.Glider);
        Assert.True(e.Worn.IsNone && e.Incoming.IsNone);
    }

    [Fact]
    public void TheArgumentMatrixThrows()
    {
        Assert.Throws<ArgumentNullException>(() => GearLayoutRules.Check(null, "layout"));
        Bad(new GearLayout(Scope with { WorldEpoch = 0 }, [GearLayoutSlot.Empty(EquipmentSlot.Glider)]), "epoch 0");
        Bad(new GearLayout(Scope, []), "1 to 20 slots");
        Bad(new GearLayout(Scope, [null!]), "slot 0 is null");
        // the ranged weapon too (review): the game selects a ranged weapon where it lies, as arrows, spells and bait
        foreach (var s in new[] { EquipmentSlot.RangedWeapon, EquipmentSlot.Arrow, EquipmentSlot.Spell, EquipmentSlot.FishingBait, EquipmentSlot.Backpack })
            Bad(new GearLayout(Scope, [GearLayoutSlot.Empty(s)]), "not a gear slot");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Empty(EquipmentSlot.Ring0), GearLayoutSlot.Empty(EquipmentSlot.Ring0)]), "named twice");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Clear(EquipmentSlot.Shield, Buckler, default(SlotId))]), "return cell");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Fill(EquipmentSlot.Shield, Buckler, default(SlotId))]), "source cell");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Fill(EquipmentSlot.Shield, new ItemInstanceRef(new EntityRef(new EntityId(5003), 0), new ItemId(1)), Cell(Storage2, 0))]),
            "no kiln.items stamp");
        Bad(new GearLayout(Scope, [new GearLayoutSlot(EquipmentSlot.Shield, ItemInstanceRef.None, Cell(Storage2, 0), ItemInstanceRef.None, default(SlotId))]),
            "an empty slot has no return cell");
        Bad(new GearLayout(Scope, [
            GearLayoutSlot.Clear(EquipmentSlot.Shield, Buckler, Cell(Storage2, 0)),
            GearLayoutSlot.Clear(EquipmentSlot.ArmourHead, Helm, Cell(Storage2, 0))]), "share a return cell");
        Bad(new GearLayout(Scope, [
            GearLayoutSlot.Fill(EquipmentSlot.Ring0, Ring2, Cell(Storage1, 1)),
            GearLayoutSlot.Fill(EquipmentSlot.Ring1, Ring2, Cell(Storage1, 2))]), "comes in twice");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Replace(EquipmentSlot.Ring0, Ring, Cell(Storage2, 0), Ring, Cell(Storage1, 1))]), "worn and comes in");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Fill(EquipmentSlot.Ring0, Ring2, Cell(Storage1, 1))], [Cell(Storage1, 1)]), "source cell");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Empty(EquipmentSlot.Glider)], [Cell(Storage1, 1), Cell(Storage1, 1)]), "named twice");
        Bad(new GearLayout(Scope, [GearLayoutSlot.Empty(EquipmentSlot.Glider)], Enumerable.Range(0, 33).Select(i => Cell(new EntityId(3000 + (uint)i), 0)).ToArray()),
            "at most 32");
    }

    [Fact]
    public void TheWireFormCarriesTheStampsAndCells()
    {
        var (wire, empties) = GearLayoutRules.Check(new GearLayout(Scope, ToB().Slots, [Cell(Storage2, 4)]), "layout");
        Assert.Equal(56u, wire[0].Size);
        Assert.Equal((byte)5, wire[0].EquipmentSlot);  // ArmourHead
        Assert.Equal((byte)1, wire[0].WornKind);
        Assert.Equal((5001u, 0x10000001u, 1001ul), (wire[0].WornEntity, wire[0].WornItem, wire[0].WornStamp));
        Assert.Equal(Cell(Storage1, 0).Value, wire[0].ReturnCell);
        Assert.Equal((byte)1, wire[0].IncomingKind);
        Assert.Equal((5011u, 0x10000002u, 1011ul, Cell(Storage1, 0).Value), (wire[0].IncomingEntity, wire[0].IncomingItem, wire[0].IncomingStamp, wire[0].SourceCell));
        Assert.Equal((byte)13, wire[2].EquipmentSlot);  // Shield
        Assert.Equal((byte)0, wire[2].IncomingKind);
        Assert.Equal(0ul, wire[2].SourceCell);
        Assert.Equal(Cell(Storage2, 4).Value, empties[0]);
        var glider = GearLayoutRules.Check(new GearLayout(Scope, [GearLayoutSlot.Empty(EquipmentSlot.Glider)]), "layout").Slots[0];
        Assert.Equal((byte)22, glider.EquipmentSlot);
    }

    [Fact]
    public void RangedLayoutsCarryTheirIdentityAndCellIntent()
    {
        var selected = Ref(5021, 0x50000001);
        var incoming = Ref(5022, 0x50000001);
        var backpack = Cell(new EntityId(2001), 0);
        var source = Cell(Storage1, 3);
        var ranged = RangedLayout.Select(selected, backpack, incoming, source, backpack, source);
        var layout = new GearLayout(Scope, [], [Cell(Storage2, 4)]) { Ranged = ranged };
        var (slots, _) = GearLayoutRules.Check(layout, "layout");
        Assert.Empty(slots);
        var wire = GearLayoutRules.CheckRanged(ranged, "layout");
        Assert.Equal(72u, wire.Size);
        Assert.Equal((5021u, 0x50000001u, 1021ul, backpack.Value), (wire.ExpectEntity, wire.ExpectItem, wire.ExpectStamp, wire.ExpectCell));
        Assert.Equal((5022u, 0x50000001u, 1022ul, source.Value), (wire.WantEntity, wire.WantItem, wire.WantStamp, wire.SourceCell));
        Assert.Equal((backpack.Value, source.Value), (wire.FinalCell, wire.OldReturn));
        var clear = RangedLayout.Clear(selected, backpack);
        var c = GearLayoutRules.CheckRanged(clear, "layout");
        Assert.Equal((0u, 0ul, 0ul, 0ul), (c.WantEntity, c.WantStamp, c.SourceCell, c.FinalCell));
        Bad(layout with { Ranged = ranged with { Incoming = new ItemInstanceRef(new EntityRef(new EntityId(5022), 0), new ItemId(1)) } }, "stamp");
        Bad(layout with { Ranged = ranged with { SelectedCell = default } }, "selected cell");
        Bad(layout with { Ranged = ranged with { FinalCell = default } }, "final cell");
    }

    [Fact]
    public void RangedCapabilityRequiresTheNativeRequestTail()
    {
        var old = new LayoutNative.Table { Header = new ServiceHeader { Size = 24, Version = 1 } };
        Assert.False(LayoutNative.SupportsRanged(&old));
        var current = new LayoutNative.RangedTable { Base = old, RequestSize = 120 };
        current.Base.Header.Size = (uint)sizeof(LayoutNative.RangedTable);
        Assert.True(LayoutNative.SupportsRanged(&current.Base));
        current.RequestSize = 112;
        Assert.False(LayoutNative.SupportsRanged(&current.Base));
        using var kiln = new KilnHarness();
        kiln.Run(() =>
        {
            var layout = new GearLayout(Scope, []) { Ranged = RangedLayout.Clear(Ref(5021, 0x50000001), Cell(new EntityId(2001), 0)) };
            var result = Items.EquipLayout(new EntityId(1), layout).GetAwaiter().GetResult();
            Assert.Equal(GearLayoutStatus.Unsupported, result.Status);
            Assert.Contains("Unsupported", result.Reason);
            Assert.False(result.Ok);
            Assert.False(Capabilities.Is("items.equip_layouts.ranged"));
        });
    }

    [Fact]
    public void RangedCellComesFromTheRequestWithoutGrowingTheNativeResult()
    {
        var final = Cell(new EntityId(2001), 0);
        var n = Native(0, 2);
        n.Set.ChangeCount = 1;
        var change = (ItemsNative.SetChange*)n.Set.Changes;
        change[0].Size = 72;
        change[0].EquipmentSlot = 12;
        change[0].After = new ItemsNative.SetSlotValue { ItemId = 0x50000001, ItemEntity = 5022, Count = 1, InstanceStamp = 1022, InventorySlot = final.Value };
        var done = Items.ToLayoutResult(n, final);
        Assert.Equal(final, done.RangedCell);
        Assert.Equal(EquipmentSlot.RangedWeapon, Assert.Single(done.Slots).Slot);
        Assert.Equal(final, done.Slots[0].After.Source);
        Assert.Equal(final, Items.ToLayoutResult(Native(2, 1), final).RangedCell);
        foreach (var status in new uint[] { 1, 3, 4, 5, 6, 7, 8, 9 }) Assert.True(Items.ToLayoutResult(Native(status), final).RangedCell.IsNone);
        Assert.True(Items.ToLayoutResult(Native(0, 2), default).RangedCell.IsNone); // clear, or no ranged intent
    }

    [Fact]
    public void TheMirrorsMatchTheHeader()
    {
        Assert.Equal(56, sizeof(LayoutNative.Slot));
        Assert.Equal(120, sizeof(LayoutNative.Request));
        Assert.Equal(72, sizeof(LayoutNative.Ranged));
        Assert.Equal(112, (int)Marshal.OffsetOf<LayoutNative.Request>("Ranged"));
        Assert.Equal(32, sizeof(LayoutNative.RangedTable));
        Assert.Equal(72, sizeof(LayoutNative.CellChange));
        Assert.Equal(1760 + 8 + 72 * 64, sizeof(LayoutNative.Result));
        Assert.Equal(24, sizeof(LayoutNative.Table));
        Assert.Equal(40, (int)Marshal.OffsetOf<LayoutNative.Request>("OriginOwner"));
        Assert.Equal(56, (int)Marshal.OffsetOf<LayoutNative.Request>("ProcessSession"));
        Assert.Equal(72, (int)Marshal.OffsetOf<LayoutNative.Request>("Identity"));
        Assert.Equal(1760, (int)Marshal.OffsetOf<LayoutNative.Result>("CellCount"));
        Assert.Equal(1768, (int)Marshal.OffsetOf<LayoutNative.Result>("Cells"));
        Assert.Equal("kiln.items.layout", LayoutNative.Service);
    }

    private static LayoutNative.Result Native(uint status, uint flags = 0, string reason = "", uint refusal = 0)
    {
        var n = new LayoutNative.Result();
        n.Set.Size = (uint)sizeof(ItemsNative.SetResult);
        n.Set.Status = status;
        n.Set.Flags = flags;
        n.Set.Player = 1;
        n.Set.Ticket = 44;
        n.Set.FailedOperation = uint.MaxValue;
        n.Set.Refusal = refusal;
        var bytes = System.Text.Encoding.UTF8.GetBytes(reason);
        for (var i = 0; i < bytes.Length; i++) n.Set.Reason[i] = bytes[i];
        return n;
    }

    [Fact]
    public void TheResultSaysWhichStatusChangedNothingAndWhichIsIndeterminate()
    {
        Assert.Equal(GearLayoutStatus.Done, Items.ToLayoutResult(Native(0, 2)).Status);
        Assert.True(Items.ToLayoutResult(Native(0, 2)).Ok);
        Assert.True(Items.ToLayoutResult(Native(1)).Ok);
        Assert.True(Items.ToLayoutResult(Native(2, 1)).Ok && Items.ToLayoutResult(Native(2, 1)).DryRun);
        var stale = Items.ToLayoutResult(Native(4, 0, "source cell 2101:0 does not hold item entity 5011", 5));
        Assert.Equal(GearLayoutStatus.Stale, stale.Status);
        Assert.False(stale.Ok || stale.Indeterminate);
        Assert.StartsWith("Stale: source cell", stale.Reason);
        var room = Items.ToLayoutResult(Native(5, 0, "an exchange needs a cell", 8));
        Assert.Equal(GearLayoutStatus.Refused, room.Status);
        Assert.StartsWith("NoRoom:", room.Reason);
        Assert.StartsWith("Filtered:", Items.ToLayoutResult(Native(5, 0, "the filter", 15)).Reason);
        var lost = Items.ToLayoutResult(Native(8, 4 | 2, "after the commit the worn gear and the storages are neither as asked nor as they were"));
        Assert.Equal(GearLayoutStatus.Indeterminate, lost.Status);
        Assert.True(lost.Indeterminate && lost.Committed && !lost.Ok);
        var before = Items.ToLayoutResult(Native(8, 0, "the game faulted reading the inventory before the transaction opened: nothing was changed"));
        Assert.Equal(GearLayoutStatus.Unavailable, before.Status);  // nothing changed; sets and layouts went off
        Assert.False(before.Indeterminate);
        Assert.Equal(GearLayoutStatus.Dropped, Items.ToLayoutResult(Native(7)).Status);
        Assert.Equal(GearLayoutStatus.CommitRolledBack, Items.ToLayoutResult(Native(6)).Status);
        Assert.Equal(GearLayoutStatus.Canceled, Items.ToLayoutResult(Native(3)).Status);
    }

    [Fact]
    public void TheResultCarriesTheChangedSlotsAndCells()
    {
        var n = Native(0, 2);
        n.Set.ChangeCount = 1;
        var change = (ItemsNative.SetChange*)n.Set.Changes;
        change[0].Size = 72;
        change[0].EquipmentSlot = 13;  // Shield
        change[0].Before = new ItemsNative.SetSlotValue { ItemId = 0x30000001, ItemEntity = 5003, Count = 1, InstanceStamp = 1003, InventorySlot = Cell(new EntityId(2005), 5).Value };
        n.CellCount = 1;
        var cells = (LayoutNative.CellChange*)n.Cells;
        cells[0].Cell = Cell(Storage2, 0).Value;
        cells[0].After = new ItemsNative.SetSlotValue { ItemId = 0x30000001, ItemEntity = 5003, Count = 1, InstanceStamp = 1003, InventorySlot = Cell(Storage2, 0).Value };
        var r = Items.ToLayoutResult(n);
        Assert.Single(r.Slots);
        Assert.Equal(EquipmentSlot.Shield, r.Slots[0].Slot);
        Assert.Equal(Buckler, r.Slots[0].Before.Instance);
        Assert.True(r.Slots[0].After.Item.IsNone);
        Assert.Single(r.Cells);
        Assert.Equal(Cell(Storage2, 0), r.Cells[0].Cell);
        Assert.True(r.Cells[0].Before.Item.IsNone);
        Assert.Equal(Buckler, r.Cells[0].After.Instance);
        Assert.Throws<NotSupportedException>(() => ((IList<GearLayoutCellChange>)r.Cells).Add(r.Cells[0]));
    }
}
