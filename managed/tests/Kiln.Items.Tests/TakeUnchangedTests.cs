// SPDX-License-Identifier: MIT
// Move marks (0.2.0-dev.32.12, take-unchanged) offline, over a made-up kiln.items table: the layout the managed mirror shares
// with the C header, Items.Read filling InventorySlot.MoveMark from read_marked (and 0 from an older table), what
// Items.TakeChecked hands kiln.items for a slot read with a mark (the unmoved take: the flag and the mark) and without one
// (the 32.11 checked take), what it refuses itself, and a native SlotChanged result. The move history itself (an item moved
// A -> B -> A by Kiln or by the game's own transaction is refused) is native/services/items/tests/move_test.cpp (mode
// "take-unchanged").
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.ItemsTests;

// swaps Items' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class TakeUnchangedTests : IDisposable
{
    private sealed class Backend(params string[] features) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => features.Contains(name);
        public nint Service(string name, uint minVersion) => 0;
        public void Log(ulong owner, LogLevel level, string text) { }
    }

    private const uint Pide = 5100, Stamp = 77, Holder = 3;
    private const ulong Mark = 0x1234_5678_9ABCUL;
    private static readonly ItemId Sword = new(0x43108313), Wood = new(0x10);
    private static readonly SlotId Where = SlotId.Of(new EntityId(3), 4), WoodSlot = SlotId.Of(new EntityId(3), 0);

    private static int _takes, _reads, _marked;
    private static ItemsNative.UnmovedTakeRequest _last;
    private static uint _lastSize;
    private static uint _reserved;
    private static int _status;  // what the made-up kiln.items' take completes with (synchronously)

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Take(ulong owner, ItemsNative.Request* request, delegate* unmanaged[Cdecl]<ItemsNative.Result*, void*, void> done,
        void* user, ulong* ticket)
    {
        _takes++;
        _lastSize = request->Size;
        _last = default;
        if (request->Size >= (uint)sizeof(ItemsNative.UnmovedTakeRequest)) _last = *(ItemsNative.UnmovedTakeRequest*)request;
        else if (request->Size >= (uint)sizeof(ItemsNative.CheckedTakeRequest)) _last.Checked = *(ItemsNative.CheckedTakeRequest*)request;
        else _last.Checked.Base = *request;
        var r = new ItemsNative.Result
        {
            Size = (uint)sizeof(ItemsNative.Result), Status = _status, Entity = request->Entity, Item = request->Item,
            Requested = request->Count, Flags = request->Flags,
        };
        *ticket = 1;
        done(&r, user);
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Give(ulong owner, ItemsNative.Request* request, delegate* unmanaged[Cdecl]<ItemsNative.Result*, void*, void> done,
        void* user, ulong* ticket) => ItemsNative.InvalidArgument;

    // the v3 table counts only with its move function (Items.V3): kiln.items always fills it
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Move(ulong owner, ItemsNative.MoveRequest* request,
        delegate* unmanaged[Cdecl]<ItemsNative.MoveResult*, void*, void> callback, void* user, ulong* ticket) => ItemsNative.InvalidArgument;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status2(ItemsNative.Status2* s)
    {
        s->Moves = 1;
        s->Reserved = _reserved;
        return ItemsNative.Ok;
    }

    // a chest with 9 wood in slot 0 and a sword (its item entity, stamped) in slot 4
    private static void Fill(ItemsNative.Inventory* info, ItemsNative.Slot* slots, uint capacity, uint* count)
    {
        info->Entity = Holder;
        info->Initialized = 1;
        info->InventoryCount = 1;
        info->Inventories[0] = Holder;
        info->SlotTotal = 2;
        info->UsedSlots = 2;
        if (capacity >= 2)
        {
            slots[0] = new ItemsNative.Slot { Id = WoodSlot.Value, Item = Wood.Value, Count = 9 };
            slots[1] = new ItemsNative.Slot { Id = Where.Value, Item = Sword.Value, Count = 1, Pide = Pide, Level = 20, Rarity = 2, Reserved = Stamp };
        }
        *count = capacity >= 2 ? 2u : 0u;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Read(uint entity, ItemsNative.Inventory* info, ItemsNative.Slot* slots, uint capacity, uint* count)
    {
        _reads++;
        Fill(info, slots, capacity, count);
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReadMarked(uint entity, ItemsNative.Inventory* info, ItemsNative.Slot* slots, ulong* marks, uint capacity, uint* count)
    {
        _marked++;
        Fill(info, slots, capacity, count);
        for (var i = 0; i < capacity; i++) marks[i] = 0;
        if (capacity >= 2) marks[1] = Mark;  // gear only: a plain stack has no mark
        return ItemsNative.Ok;
    }

    private static readonly BindingFlags Statics = BindingFlags.Static | BindingFlags.NonPublic;
    private readonly FieldInfo[] _fields = new[] { "_table", "_v3", "_v4" }.Select(n => typeof(Items).GetField(n, Statics)!).ToArray();
    private readonly object?[] _previous;
    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ItemsNative.TableWithReadMarked* _t;

    public TakeUnchangedTests()
    {
        _previous = _fields.Select(f => f.GetValue(null)).ToArray();
        _t = (ItemsNative.TableWithReadMarked*)NativeMemory.AllocZeroed((nuint)sizeof(ItemsNative.TableWithReadMarked));
        var v4 = (ItemsNative.TableV4*)_t;  // the tables grow at their end: every older one is a prefix
        v4->V3.V3.V2.V1.Header = new ServiceHeader { Size = (uint)sizeof(ItemsNative.TableWithReadMarked), Version = 4 };
        v4->V3.V3.V2.V1.Take = &Take;
        v4->V3.V3.V2.V1.Give = &Give;
        v4->V3.V3.V2.V1.Read = &Read;
        v4->V3.V3.Move = &Move;
        v4->V3.V3.GetStatus2 = &Status2;
        _t->ReadMarked = &ReadMarked;
        _fields[0].SetValue(null, Pointer.Box(_t, typeof(ItemsNative.Table*)));
        _fields[1].SetValue(null, null);
        _fields[2].SetValue(null, null);
        Kiln.Backend.Current = new Backend("kiln.items", "items.instances");
        (_takes, _reads, _marked, _last, _lastSize, _status) = (0, 0, 0, default, 0, 0);
        _reserved = ItemsNative.HasCheckedMove | ItemsNative.HasReplaceLinked | ItemsNative.HasCheckedTake | ItemsNative.HasMoveMarks;
    }

    public void Dispose()
    {
        Kiln.Backend.Current = _was;
        for (var i = 0; i < _fields.Length; i++) _fields[i].SetValue(null, _previous[i]);
        NativeMemory.Free(_t);
    }

    private ref ServiceHeader Header => ref ((ItemsNative.TableV4*)_t)->V3.V3.V2.V1.Header;

    // a slot as Items.Read gives it: gear with its item entity, its stamped Ref and (the history on) its move mark
    private static InventorySlot GearSlot(ulong mark = Mark) =>
        new(Where, Sword, 1, new EntityId(Pide), 20, ItemRarity.Rare, InventoryCategory.Generic, 0, true, false, false, 0x110)
        {
            Ref = ItemRefs.Of(Pide, Sword.Value, Stamp),
            MoveMark = mark,
        };

    [Fact]
    public void The_mirror_has_the_headers_layout()
    {
        // kiln_items.h: KilnItemsUnmovedTakeRequest 56 bytes (checked 0, mark 48), read_marked at 400 of a 408-byte
        // KilnItemsApi, KILN_ITEMS_TAKE_UNMOVED 0x10000, KILN_ITEMS_HAS_MOVE_MARKS 0x40
        Assert.Equal(56, sizeof(ItemsNative.UnmovedTakeRequest));
        Assert.Equal(0, (int)Marshal.OffsetOf<ItemsNative.UnmovedTakeRequest>(nameof(ItemsNative.UnmovedTakeRequest.Checked)));
        Assert.Equal(48, (int)Marshal.OffsetOf<ItemsNative.UnmovedTakeRequest>(nameof(ItemsNative.UnmovedTakeRequest.Mark)));
        Assert.Equal(408, sizeof(ItemsNative.TableWithReadMarked));
        Assert.Equal(400, (int)Marshal.OffsetOf<ItemsNative.TableWithReadMarked>(nameof(ItemsNative.TableWithReadMarked.ReadMarked)));
        Assert.Equal((0x10000u, 0x40u), (ItemsNative.TakeUnmoved, ItemsNative.HasMoveMarks));
    }

    [Fact]
    public void Read_gives_each_slot_its_move_mark_from_read_marked()
    {
        var bag = Items.Read(new EntityId(Holder))!;
        Assert.Equal((1, 0), (_marked, _reads));
        Assert.Equal(2, bag.Slots.Count);
        Assert.Equal((Pide, Mark), (bag.Slots[1].ItemEntity.Value, bag.Slots[1].MoveMark));
        Assert.Equal(0UL, bag.Slots[0].MoveMark);  // a plain stack: no mark
        // the same item unmoved: the same mark, so a read again equals the first (records compare MoveMark too)
        Assert.Equal(bag.Slots[1], Items.Read(new EntityId(Holder))!.Slots[1]);
    }

    [Theory]
    [InlineData(400u)]  // kiln.items before 0.2.0-dev.32.12
    [InlineData(407u)]  // even one missing tail byte must prevent dereferencing read_marked
    public void An_older_kiln_items_is_read_as_before_with_no_marks(uint size)
    {
        Header.Size = size;
        var bag = Items.Read(new EntityId(Holder))!;
        Assert.Equal((0, 1), (_marked, _reads));
        Assert.All(bag.Slots, s => Assert.Equal(0UL, s.MoveMark));
        Assert.Equal(Pide, bag.Slots[1].ItemEntity.Value);
    }

    [Fact]
    public void A_null_read_marked_tail_falls_back_to_the_older_read()
    {
        _t->ReadMarked = null;
        var bag = Items.Read(new EntityId(Holder))!;
        Assert.Equal((0, 1), (_marked, _reads));
        Assert.All(bag.Slots, s => Assert.Equal(0UL, s.MoveMark));
    }

    [Fact]
    public void MoveMarksAvailable_is_kiln_items_own_answer()
    {
        Assert.True(Items.MoveMarksAvailable);
        _reserved &= ~ItemsNative.HasMoveMarks;
        Assert.False(Items.MoveMarksAvailable);
        Assert.True(Items.CheckedTakesAvailable);  // checked takes go on (without the move check)
    }

    [Fact]
    public void TakeChecked_of_a_slot_read_with_a_mark_sends_the_unmoved_take()
    {
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.Done, r.Status);
        Assert.Equal(1, _takes);
        Assert.Equal((uint)sizeof(ItemsNative.UnmovedTakeRequest), _lastSize);
        var q = _last.Checked.Base;
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked | ItemsNative.TakeUnmoved, q.Flags);
        Assert.Equal((Holder, Sword.Value, 1u, Where.Value, Pide), (q.Entity, q.Item, q.Count, q.Slot, q.Pide));
        Assert.Equal((Stamp, 0u, Mark), (_last.Checked.Stamp, _last.Checked.R0, _last.Mark));
        _ = Items.TakeChecked(new EntityId(Holder), GearSlot(), dryRun: true).Result;
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked | ItemsNative.TakeUnmoved | ItemsNative.DryRun, _last.Checked.Base.Flags);
        Assert.Equal(Mark, _last.Mark);
    }

    [Fact]
    public void A_slot_without_a_mark_is_the_checked_take_of_32_11()
    {
        _ = Items.TakeChecked(new EntityId(Holder), GearSlot(mark: 0)).Result;
        Assert.Equal((uint)sizeof(ItemsNative.CheckedTakeRequest), _lastSize);
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked, _last.Checked.Base.Flags);
        Assert.Equal((Pide, Stamp, 0UL), (_last.Checked.Base.Pide, _last.Checked.Stamp, _last.Mark));
        // a plain stack has no item entity to follow: a mark on one (made up by a mod) is not sent
        var wood = new InventorySlot(WoodSlot, Wood, 9, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0)
        {
            MoveMark = 5,
        };
        _ = Items.TakeChecked(new EntityId(Holder), wood).Result;
        Assert.Equal((uint)sizeof(ItemsNative.CheckedTakeRequest), _lastSize);
        Assert.Equal((Wood.Value, 9u, 0u), (_last.Checked.Base.Item, _last.Checked.Base.Count, _last.Checked.Base.Pide));
        Assert.Equal(2, _takes);
    }

    [Fact]
    public void A_mark_kiln_items_cannot_check_now_is_unavailable_and_never_sent()
    {
        _reserved &= ~ItemsNative.HasMoveMarks;  // the history turned itself off after the read (or an older runtime)
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.Unavailable, r.Status);
        Assert.Contains("move mark", r.Message);
        Assert.Equal(0, _takes);
    }

    [Fact]
    public void An_item_kiln_items_finds_moved_since_the_read_is_SlotChanged()
    {
        _status = (int)ItemsStatus.SlotChanged;  // the native check: the item's mark is not the read's any more
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.SlotChanged, r.Status);
        Assert.Equal(1, _takes);
    }

    [Fact]
    public void The_plain_take_never_sends_a_mark()
    {
        _ = Items.TakeSlot(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal((uint)sizeof(ItemsNative.Request), _lastSize);
        Assert.Equal(ItemsNative.ExactSlot, _last.Checked.Base.Flags);
    }
}

// No synthetic native table installed: this test must actually reach TestKit's service table.
[Collection("items table")]
public sealed class TakeUnchangedKitTests
{
    [Fact]
    public void The_real_TestKit_fake_still_reads_gear_without_move_marks()
    {
        using var kit = new Kiln.TestKit.KilnHarness();
        var sword = kit.Items.AddItem("Weapon_TestSword", 1, ItemCategory.Weapons, gear: true);
        var chest = kit.Entities.Create(new WorldPosition(0, 0, 0));
        kit.Items.AddContainer(chest).Put(sword, 1);
        var bag = kit.Run(() => Items.Read(chest))!;
        Assert.Contains(bag.Slots, s => s.Item == sword && !s.ItemEntity.IsNone);
        Assert.All(bag.Slots, s => Assert.Equal(0UL, s.MoveMark));
        Assert.False(kit.Run(() => Items.MoveMarksAvailable));
    }
}
