// SPDX-License-Identifier: MIT
// A take that never destroys a socketed gem (0.2.0-dev.32.11, checked-take) offline, over a made-up kiln.items table: the
// layout the managed mirror shares with the C header, what Items.TakeChecked hands kiln.items (an exact-slot take of the
// slot as read, the checked flag, the item entity and its stamp), what it refuses itself, and a native GemSocketed result.
// The checks in the transaction are native/services/items/tests/move_test.cpp (mode "checked-take").
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.ItemsTests;

// swaps Items' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class TakeCheckedTests : IDisposable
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
    private static readonly ItemId Sword = new(0x43108313), Wood = new(0x10);
    private static readonly SlotId Where = SlotId.Of(new EntityId(3), 4);

    private static int _takes, _gives;
    private static ItemsNative.CheckedTakeRequest _last;
    private static uint _lastSize;
    private static uint _reserved;
    private static int _status;  // what the made-up kiln.items' take completes with (synchronously); -1: refuse at submit

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Take(ulong owner, ItemsNative.Request* request, delegate* unmanaged[Cdecl]<ItemsNative.Result*, void*, void> done,
        void* user, ulong* ticket)
    {
        _takes++;
        _lastSize = request->Size;
        _last = request->Size >= (uint)sizeof(ItemsNative.CheckedTakeRequest)
            ? *(ItemsNative.CheckedTakeRequest*)request
            : new ItemsNative.CheckedTakeRequest { Base = *request };
        if (_status < 0) return ItemsNative.InvalidArgument;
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
        void* user, ulong* ticket)
    {
        _gives++;
        return ItemsNative.InvalidArgument;
    }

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

    private static readonly BindingFlags Statics = BindingFlags.Static | BindingFlags.NonPublic;
    private readonly FieldInfo[] _fields = new[] { "_table", "_v3", "_v4" }.Select(n => typeof(Items).GetField(n, Statics)!).ToArray();
    private readonly object?[] _previous;
    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ItemsNative.TableV4* _t;

    public TakeCheckedTests()
    {
        _previous = _fields.Select(f => f.GetValue(null)).ToArray();
        _t = (ItemsNative.TableV4*)NativeMemory.AllocZeroed((nuint)sizeof(ItemsNative.TableV4));
        _t->V3.V3.V2.V1.Header = new ServiceHeader { Size = (uint)sizeof(ItemsNative.TableV4), Version = 4 };
        _t->V3.V3.V2.V1.Take = &Take;
        _t->V3.V3.V2.V1.Give = &Give;
        _t->V3.V3.Move = &Move;
        _t->V3.V3.GetStatus2 = &Status2;
        _fields[0].SetValue(null, Pointer.Box(_t, typeof(ItemsNative.Table*)));
        _fields[1].SetValue(null, null);
        _fields[2].SetValue(null, null);
        Kiln.Backend.Current = new Backend("kiln.items", "items.instances");
        (_takes, _gives, _last, _lastSize, _reserved, _status) =
            (0, 0, default, 0, ItemsNative.HasCheckedMove | ItemsNative.HasReplaceLinked | ItemsNative.HasCheckedTake, 0);
    }

    public void Dispose()
    {
        Kiln.Backend.Current = _was;
        for (var i = 0; i < _fields.Length; i++) _fields[i].SetValue(null, _previous[i]);
        NativeMemory.Free(_t);
    }

    // a slot as Items.Read gives it: gear with its item entity and (items.instances on) its stamped Ref
    private static InventorySlot GearSlot(uint stamp = Stamp, ushort state = 0x110) =>
        new(Where, Sword, 1, new EntityId(Pide), 20, ItemRarity.Rare, InventoryCategory.Generic, 0, true, false, false, state)
        {
            Ref = stamp == 0 ? ItemInstanceRef.None : ItemRefs.Of(Pide, Sword.Value, stamp),
        };

    private static InventorySlot PlainSlot(int count) =>
        new(Where, Wood, count, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0);

    [Fact]
    public void The_mirror_has_the_headers_layout()
    {
        // kiln_items.h: KilnItemsCheckedTakeRequest 48 bytes (stamp 40, reserved 44), KILN_ITEMS_TAKE_CHECKED 0x8000,
        // KILN_ITEMS_HAS_CHECKED_TAKE 0x20, KILN_ITEMS_GEM_SOCKETED 11
        Assert.Equal(48, sizeof(ItemsNative.CheckedTakeRequest));
        Assert.Equal(40, (int)Marshal.OffsetOf<ItemsNative.CheckedTakeRequest>(nameof(ItemsNative.CheckedTakeRequest.Stamp)));
        Assert.Equal(44, (int)Marshal.OffsetOf<ItemsNative.CheckedTakeRequest>(nameof(ItemsNative.CheckedTakeRequest.R0)));
        Assert.Equal((0x8000u, 0x20u, 11), (ItemsNative.TakeChecked, ItemsNative.HasCheckedTake, ItemsNative.GemSocketedStatus));
        Assert.Equal(ItemsNative.GemSocketedStatus, (int)ItemsStatus.GemSocketed);
    }

    [Fact]
    public void TakeChecked_sends_an_exact_slot_take_of_the_slot_with_its_item_entity_and_stamp()
    {
        Assert.True(Items.CheckedTakesAvailable);
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.Done, r.Status);
        Assert.Equal(1, _takes);
        Assert.Equal((uint)sizeof(ItemsNative.CheckedTakeRequest), _lastSize);
        var q = _last.Base;
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked, q.Flags);
        Assert.Equal((Holder, Sword.Value, 1u, Where.Value, Pide), (q.Entity, q.Item, q.Count, q.Slot, q.Pide));
        Assert.Equal((Stamp, 0u), (_last.Stamp, _last.R0));
        _ = Items.TakeChecked(new EntityId(Holder), GearSlot(), dryRun: true).Result;
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked | ItemsNative.DryRun, _last.Base.Flags);
        // a read without item instances (no Ref): the gem slot is still checked, the stamp is not
        _ = Items.TakeChecked(new EntityId(Holder), GearSlot(stamp: 0)).Result;
        Assert.Equal((Pide, 0u), (_last.Base.Pide, _last.Stamp));
        // a plain stack: all of it, no item entity, no stamp
        _ = Items.TakeChecked(new EntityId(Holder), PlainSlot(40)).Result;
        Assert.Equal((Wood.Value, 40u, 0u, 0u), (_last.Base.Item, _last.Base.Count, _last.Base.Pide, _last.Stamp));
        Assert.Equal(ItemsNative.ExactSlot | ItemsNative.TakeChecked, _last.Base.Flags);
        Assert.Equal(0, _gives);
    }

    [Fact]
    public void A_gem_kiln_items_finds_in_the_gem_slot_is_GemSocketed()
    {
        _status = ItemsNative.GemSocketedStatus;
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.GemSocketed, r.Status);
        Assert.Equal(1, _takes);
    }

    [Fact]
    public void TakeChecked_on_an_older_kiln_items_is_unavailable_and_never_sent()
    {
        _reserved = ItemsNative.HasCheckedMove | ItemsNative.HasReplaceLinked;  // kiln.items before 0.2.0-dev.32.11
        Assert.False(Items.CheckedTakesAvailable);
        var r = Items.TakeChecked(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal(ItemsStatus.Unavailable, r.Status);
        Assert.Contains("update Kiln", r.Message);
        Assert.Equal(0, _takes);
    }

    [Fact]
    public void An_empty_slot_is_invalid_and_never_sent()
    {
        var empty = new InventorySlot(Where, ItemId.None, 0, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0);
        Assert.Equal(ItemsStatus.Invalid, Items.TakeChecked(new EntityId(Holder), empty).Result.Status);
        Assert.Equal(0, _takes);
    }

    [Fact]
    public void The_plain_take_is_unchanged()
    {
        // Items.TakeSlot / Items.Take send the v1 request without the checked flag, as before
        _ = Items.TakeSlot(new EntityId(Holder), GearSlot()).Result;
        Assert.Equal((uint)sizeof(ItemsNative.Request), _lastSize);
        Assert.Equal(ItemsNative.ExactSlot, _last.Base.Flags);
        Assert.Equal(Pide, _last.Base.Pide);
    }
}
