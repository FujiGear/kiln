// SPDX-License-Identifier: MIT
// Replacing an item so other mods can follow it (0.2.0-dev.32.12) offline, over a made-up kiln.items table: the layouts the
// managed mirrors share with the C headers, what Items.Replace hands kiln.items (the give in place of the old item, its
// slot, item entity, item and stamp), what it refuses itself, and ItemsReceivedEvent.Replaces built from a v2 row. The
// checks and the transaction are native/services/items/tests/move_test.cpp (mode "replace"), the link received_test.cpp
// and mode "received".
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.ItemsTests;

// swaps Items' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class ReplaceTests : IDisposable
{
    private sealed class Backend(params string[] features) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => features.Contains(name);
        public nint Service(string name, uint minVersion) => 0;
        public void Log(ulong owner, LogLevel level, string text) { }
    }

    private const uint OldPide = 4100, Stamp = 77, Holder = 3;
    private static readonly ItemId Sword = new(0x43108313), NextTier = new(0x43108314);
    private static readonly SlotId Where = SlotId.Of(new EntityId(3), 4);

    private static int _gives;
    private static ItemsNative.ReplaceRequest _last;
    private static uint _reserved;
    private static uint _found;      // ReadInstances' flags for OldPide
    private static uint _readStamp;  // ... and its stamp now
    private static uint _gem;        // ... its gem slot: InstGem set when _socketed, Gem = _gem
    private static bool _socketed;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Give(ulong owner, ItemsNative.Request* request, delegate* unmanaged[Cdecl]<ItemsNative.Result*, void*, void> done,
        void* user, ulong* ticket)
    {
        _gives++;
        _last = request->Size >= (uint)sizeof(ItemsNative.ReplaceRequest) ? *(ItemsNative.ReplaceRequest*)request : default;
        return ItemsNative.InvalidArgument;  // completes at once: the request is what these tests look at
    }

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

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReadInstances(ItemsNative.Instance* items, uint count, uint size, uint flags)
    {
        for (var i = 0u; i < count; i++)
        {
            var x = (ItemsNative.Instance*)((byte*)items + i * size);
            var entity = x->Entity;
            *x = default;
            x->Entity = entity;
            if (entity != OldPide) continue;
            x->Flags = _found;
            x->Stamp = _readStamp;
            x->Item = Sword.Value;
            x->Slot = Where.Value;
            x->Holder = Holder;
            if (_socketed)
            {
                x->Flags |= ItemsNative.InstGem;
                x->Gem = _gem;
            }
        }
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int InstancesStatus(ItemsNative.InstancesStatus* s)
    {
        s->Flags = ItemsNative.InstancesOn;
        return ItemsNative.Ok;
    }

    private static readonly BindingFlags Statics = BindingFlags.Static | BindingFlags.NonPublic;
    private readonly FieldInfo[] _fields = new[] { "_table", "_v3", "_v4" }.Select(n => typeof(Items).GetField(n, Statics)!).ToArray();
    private readonly object?[] _previous;
    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ItemsNative.TableV4* _t;

    public ReplaceTests()
    {
        _previous = _fields.Select(f => f.GetValue(null)).ToArray();
        _t = (ItemsNative.TableV4*)NativeMemory.AllocZeroed((nuint)sizeof(ItemsNative.TableV4));
        _t->V3.V3.V2.V1.Header = new ServiceHeader { Size = (uint)sizeof(ItemsNative.TableV4), Version = 4 };
        _t->V3.V3.V2.V1.Give = &Give;
        _t->V3.V3.Move = &Move;
        _t->V3.V3.GetStatus2 = &Status2;
        _t->ReadInstances = &ReadInstances;
        _t->GetInstancesStatus = &InstancesStatus;
        _fields[0].SetValue(null, Pointer.Box(_t, typeof(ItemsNative.Table*)));
        _fields[1].SetValue(null, null);
        _fields[2].SetValue(null, null);
        Kiln.Backend.Current = new Backend("kiln.items", "items.instances", "items.received");
        (_gives, _last, _reserved, _found, _readStamp, _gem, _socketed) =
            (0, default, ItemsNative.HasCheckedMove | ItemsNative.HasReplaceLinked, ItemsNative.InstFound | ItemsNative.InstPlaced, Stamp,
             0, false);
    }

    public void Dispose()
    {
        Kiln.Backend.Current = _was;
        for (var i = 0; i < _fields.Length; i++) _fields[i].SetValue(null, _previous[i]);
        NativeMemory.Free(_t);
    }

    private static ItemInstanceRef Old(uint stamp = Stamp) => ItemRefs.Of(OldPide, Sword.Value, stamp);

    [Fact]
    public void The_mirrors_have_the_headers_layouts()
    {
        // kiln_items.h: KilnItemsReplaceRequest 72 bytes (old_item 56, old_stamp 60), KILN_ITEMS_REPLACE_LINKED 0x4000,
        // KILN_ITEMS_HAS_REPLACE_LINKED 0x10; kiln_items_received.h v2: KilnItemsReceivedV2 96 bytes (replaces 72, stamp 76,
        // item 80, slot 88), the table 40 bytes, KILN_RECEIVED_REPLACES 0x10
        Assert.Equal(72, sizeof(ItemsNative.ReplaceRequest));
        Assert.Equal(56, (int)Marshal.OffsetOf<ItemsNative.ReplaceRequest>(nameof(ItemsNative.ReplaceRequest.OldItem)));
        Assert.Equal(60, (int)Marshal.OffsetOf<ItemsNative.ReplaceRequest>(nameof(ItemsNative.ReplaceRequest.OldStamp)));
        // gem-slot-replace: old_socket 64, KILN_ITEMS_REPLACE_SOCKET_NONE 0, _EMPTY 1
        Assert.Equal(64, (int)Marshal.OffsetOf<ItemsNative.ReplaceRequest>(nameof(ItemsNative.ReplaceRequest.OldSocket)));
        Assert.Equal((0u, 1u), (ItemsNative.ReplaceSocketNone, ItemsNative.ReplaceSocketEmpty));
        Assert.Equal((0x4000u, 0x10u, 0x10u), (ItemsNative.ReplaceLinked, ItemsNative.HasReplaceLinked, ReceivedNative.FlagReplaces));
        Assert.Equal((96, 40), (sizeof(ReceivedNative.RowV2), sizeof(ReceivedNative.TableV2)));
        Assert.Equal(72, (int)Marshal.OffsetOf<ReceivedNative.RowV2>(nameof(ReceivedNative.RowV2.Replaces)));
        Assert.Equal(76, (int)Marshal.OffsetOf<ReceivedNative.RowV2>(nameof(ReceivedNative.RowV2.ReplacesStamp)));
        Assert.Equal(80, (int)Marshal.OffsetOf<ReceivedNative.RowV2>(nameof(ReceivedNative.RowV2.ReplacesItem)));
        Assert.Equal(88, (int)Marshal.OffsetOf<ReceivedNative.RowV2>(nameof(ReceivedNative.RowV2.ReplacesSlot)));
        Assert.Equal(32, (int)Marshal.OffsetOf<ReceivedNative.TableV2>(nameof(ReceivedNative.TableV2.ListenV2)));
    }

    [Fact]
    public void Replace_sends_the_give_with_the_old_items_slot_entity_item_and_stamp()
    {
        Assert.True(Items.ReplacesAvailable);
        var r = Items.Replace(new EntityId(Holder), Old(), NextTier, gear: new Gear(Level: 30, Rarity: ItemRarity.Epic),
            options: GiveOptions.Notify | GiveOptions.AllOrNothing).Result;
        Assert.Equal(1, _gives);
        Assert.Equal(ItemsStatus.Invalid, r.Status);  // this made-up kiln.items refuses every give at once
        var g = _last.Ex.Base;
        Assert.Equal((uint)sizeof(ItemsNative.ReplaceRequest), g.Size);
        Assert.Equal(ItemsNative.ReplaceLinked | ItemsNative.Level | ItemsNative.Rarity | ItemsNative.Notify, g.Flags);
        Assert.Equal((Holder, NextTier.Value, 1u, 30u, (byte)ItemRarity.Epic), (g.Entity, g.Item, g.Count, g.Level, g.Rarity));
        Assert.Equal((Where.Value, OldPide), (g.Slot, g.Pide));
        Assert.Equal((Sword.Value, Stamp, ItemsNative.ReplaceSocketNone, 0u), (_last.OldItem, _last.OldStamp, _last.OldSocket, _last.R1));
        Assert.Equal((0u, 0u), (_last.Ex.R0, _last.Ex.R1));
        _ = Items.Replace(new EntityId(Holder), Old(), Sword, options: GiveOptions.DryRun).Result;
        Assert.Equal(ItemsNative.ReplaceLinked | ItemsNative.DryRun, _last.Ex.Base.Flags);
        Assert.Equal(Sword.Value, _last.Ex.Base.Item);
    }

    [Fact]
    public void Replace_on_an_older_kiln_items_or_without_item_instances_is_unavailable_and_never_sent()
    {
        _reserved = ItemsNative.HasCheckedMove;  // kiln.items before 0.2.0-dev.32.12: no bit, and its give refuses the flag
        Assert.False(Items.ReplacesAvailable);
        var r = Items.Replace(new EntityId(Holder), Old(), NextTier).Result;
        Assert.Equal(ItemsStatus.Unavailable, r.Status);
        Assert.Contains("update Kiln", r.Message);
        _reserved = ItemsNative.HasReplaceLinked;
        Kiln.Backend.Current = new Backend("kiln.items");  // items.instances off on this build
        Assert.False(Items.ReplacesAvailable);
        Assert.Equal(ItemsStatus.Unavailable, Items.Replace(new EntityId(Holder), Old(), NextTier).Result.Status);
        Assert.Equal(0, _gives);
    }

    [Fact]
    public void Replace_refuses_a_stale_or_gone_item_or_a_ref_that_is_no_item_entitys_before_sending()
    {
        var owner = new EntityId(Holder);
        var forged = Items.Replace(owner, Old(Stamp + 1), NextTier).Result;  // the item entity's stamp now is Stamp
        Assert.Equal(ItemsStatus.SlotChanged, forged.Status);
        _found = 0;  // gone
        Assert.Equal(ItemsStatus.SlotChanged, Items.Replace(owner, Old(), NextTier).Result.Status);
        _found = ItemsNative.InstFound;  // an item entity in no slot
        var nowhere = Items.Replace(owner, Old(), NextTier).Result;
        Assert.Equal(ItemsStatus.SlotChanged, nowhere.Status);
        Assert.Contains("no inventory slot", nowhere.Message);
        _found = ItemsNative.InstFound | ItemsNative.InstPlaced;
        Assert.Equal(ItemsStatus.Invalid, Items.Replace(owner, ItemInstanceRef.None, NextTier).Result.Status);
        var notAnItem = new ItemInstanceRef(new EntityRef(new EntityId(OldPide), 5), Sword);  // a serial that is no kiln.items stamp
        Assert.Equal(ItemsStatus.Invalid, Items.Replace(owner, notAnItem, NextTier).Result.Status);
        Assert.Equal(ItemsStatus.Invalid, Items.Replace(owner, Old(), NextTier, gear: new Gear(Level: 300)).Result.Status);
        Assert.Equal(0, _gives);
    }

    [Fact]
    public void Replace_names_an_empty_gem_slot_it_saw_and_refuses_a_gem_in_it_before_sending()
    {
        var owner = new EntityId(Holder);
        _socketed = true;  // an empty gem slot: sent, naming it (kiln.items replaces it only if it is still empty then)
        _ = Items.Replace(owner, Old(), NextTier).Result;
        Assert.Equal(1, _gives);
        Assert.Equal(ItemsNative.ReplaceSocketEmpty, _last.OldSocket);
        Assert.Equal((Where.Value, OldPide, Sword.Value, Stamp), (_last.Ex.Base.Slot, _last.Ex.Base.Pide, _last.OldItem, _last.OldStamp));
        _gem = 0x43200001;  // a gem in it: refused here, never sent
        var gem = Items.Replace(owner, Old(), NextTier).Result;
        Assert.Equal(ItemsStatus.Refused, gem.Status);
        Assert.Contains("gem", gem.Message);
        Assert.Equal(1, _gives);
        _socketed = false;  // no gem slot: sent as none
        _ = Items.Replace(owner, Old(), NextTier).Result;
        Assert.Equal(2, _gives);
        Assert.Equal(ItemsNative.ReplaceSocketNone, _last.OldSocket);
    }

    private static ReceivedNative.RowV2 RowV2(uint flags, uint replaces) => new()
    {
        Row = new ReceivedNative.Row
        {
            Player = Holder, Item = NextTier.Value, Count = 1, Kind = ReceivedNative.KindCreated, Slot = Where.Value, Pide = 5000,
            Flags = flags, Rarity = 0xFF, Owner = 0, Step = 90,
        },
        Replaces = replaces, ReplacesStamp = Stamp, ReplacesItem = Sword.Value, ReplacesSlot = Where.Value,
    };

    [Fact]
    public void A_v2_row_names_the_item_it_replaced_and_a_row_without_the_flag_names_none()
    {
        var mods = new ItemsReceived.ModNames();
        var e = ItemsReceived.Of(RowV2(ReceivedNative.FlagReplaces | ReceivedNative.FlagByKiln | ReceivedNative.FlagGear, OldPide), mods);
        Assert.Equal(ItemRefs.Of(OldPide, Sword.Value, Stamp), e.Replaces);
        Assert.Equal((new EntityId(OldPide), Sword), (e.Replaces.Entity.Id, e.Replaces.Item));
        Assert.Equal(ReceivedKind.Created, e.Kind);
        Assert.Equal("kiln", e.Mod);
        // the names: this test's made-up table has no catalog functions, so ask without a kiln.items table (Kiln's shipped
        // names, else one made from the id): never null or empty
        _fields[0].SetValue(null, null);
        _fields[1].SetValue(null, null);
        _fields[2].SetValue(null, null);
        Assert.False(string.IsNullOrEmpty(e.ReplacesDisplayName));
        Assert.NotEqual("Nothing", e.ReplacesDisplayName);
        Assert.Contains("replacing", e.ToString());
        // no flag, or the flag without an item entity: none
        Assert.True(ItemsReceived.Of(RowV2(ReceivedNative.FlagByKiln | ReceivedNative.FlagGear, OldPide), mods).Replaces.IsNone);
        Assert.True(ItemsReceived.Of(RowV2(ReceivedNative.FlagReplaces | ReceivedNative.FlagGear, 0), mods).Replaces.IsNone);
        // a v1 row (an older kiln-items.dll, or a v1 listener): none, and the name says so
        var v1 = ItemsReceived.Of(RowV2(ReceivedNative.FlagReplaces | ReceivedNative.FlagGear, OldPide).Row, mods);
        Assert.True(v1.Replaces.IsNone);
        Assert.Equal("Nothing", v1.ReplacesDisplayName);
        Assert.DoesNotContain("replacing", v1.ToString());
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ListenV1(ulong owner, delegate* unmanaged[Cdecl]<ReceivedNative.Row*, uint, void*, void> fn, void* user, ulong* handle) =>
        ItemsNative.Ok;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ListenV2(ulong owner, uint size, delegate* unmanaged[Cdecl]<ReceivedNative.RowV2*, uint, void*, void> fn, void* user,
        ulong* handle) => ItemsNative.Ok;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int End(ulong handle) => ItemsNative.Ok;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReceivedStatus(ReceivedNative.Status* s)
    {
        s->Available = 1;
        return ItemsNative.Ok;
    }

    [Fact]
    public void The_v2_table_is_used_only_when_kiln_items_received_serves_it()
    {
        var r = (ReceivedNative.TableV2*)NativeMemory.AllocZeroed((nuint)sizeof(ReceivedNative.TableV2));
        try
        {
            r->V1.Header = new ServiceHeader { Size = (uint)sizeof(ReceivedNative.Table), Version = 1 };
            r->V1.Listen = &ListenV1;
            r->V1.End = &End;
            r->V1.GetStatus = &ReceivedStatus;
            ReceivedNative.UseForTests(&r->V1);
            Assert.True(ReceivedNative.V2 == null);  // a v1 table (0.2.0-dev.32.11): its 32 bytes only
            r->V1.Header = new ServiceHeader { Size = (uint)sizeof(ReceivedNative.TableV2), Version = 2 };
            Assert.True(ReceivedNative.V2 == null);  // v2's size, but no listen_v2
            r->ListenV2 = &ListenV2;
            Assert.True(ReceivedNative.V2 == r);
        }
        finally
        {
            ReceivedNative.ResetForTests();
            NativeMemory.Free(r);
        }
    }
}
