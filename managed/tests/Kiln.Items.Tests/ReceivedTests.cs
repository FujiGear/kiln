// SPDX-License-Identifier: MIT
// Items received and moves like a pickup (0.2.0-dev.32.11) offline, over made-up kiln.items tables: the layouts the
// managed mirrors share with the C headers, what MoveOptions.AsPickup hands kiln.items (and refuses itself on an older
// one), and the event built from a native row. The hook and the arming are native/services/items/tests/move_test.cpp
// ("received"), the rule received_test.cpp; the game's side is the lane's lab.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.ItemsTests;

// swaps Items' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class ReceivedTests : IDisposable
{
    private sealed class Backend(params string[] features) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => features.Contains(name);
        public nint Service(string name, uint minVersion) => 0;
        public void Log(ulong owner, LogLevel level, string text) { }
    }

    private static int _calls;
    private static ItemsNative.MoveRequest _last;
    private static uint _reserved;
    private static byte _available;
    private static string _detail = "";

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Move(ulong owner, ItemsNative.MoveRequest* request,
        delegate* unmanaged[Cdecl]<ItemsNative.MoveResult*, void*, void> callback, void* user, ulong* ticket)
    {
        _calls++;
        _last = *request;
        return ItemsNative.InvalidArgument;  // completes at once: the request is what these tests look at
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status2(ItemsNative.Status2* s)
    {
        s->Moves = 1;
        s->Reserved = _reserved;
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReceivedStatus(ReceivedNative.Status* s)
    {
        s->Available = _available;
        var bytes = System.Text.Encoding.UTF8.GetBytes(_detail);
        for (var i = 0; i < bytes.Length && i < 159; i++) s->Detail[i] = bytes[i];
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Listen(ulong owner, delegate* unmanaged[Cdecl]<ReceivedNative.Row*, uint, void*, void> fn, void* user, ulong* handle)
    {
        *handle = 1;
        return ItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int End(ulong handle) => ItemsNative.Ok;

    private static readonly BindingFlags Statics = BindingFlags.Static | BindingFlags.NonPublic;
    private readonly FieldInfo[] _fields = new[] { "_table", "_v3" }.Select(n => typeof(Items).GetField(n, Statics)!).ToArray();
    private readonly object?[] _previous;
    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ItemsNative.TableV3* _t;
    private readonly ReceivedNative.Table* _r;

    private static readonly EntityId Chest = new(5000), Player = new(3);
    private static readonly SlotId ChestSlot = SlotId.Of(new EntityId(5001), 2);

    public ReceivedTests()
    {
        _previous = _fields.Select(f => f.GetValue(null)).ToArray();
        _t = (ItemsNative.TableV3*)NativeMemory.AllocZeroed((nuint)sizeof(ItemsNative.TableV3));
        _t->V2.V1.Header = new ServiceHeader { Size = (uint)sizeof(ItemsNative.TableV3), Version = 3 };
        _t->Move = &Move;
        _t->GetStatus2 = &Status2;
        _fields[0].SetValue(null, Pointer.Box(_t, typeof(ItemsNative.Table*)));
        _fields[1].SetValue(null, null);
        _r = (ReceivedNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(ReceivedNative.Table));
        _r->Header = new ServiceHeader { Size = (uint)sizeof(ReceivedNative.Table), Version = 1 };
        _r->Listen = &Listen;
        _r->End = &End;
        _r->GetStatus = &ReceivedStatus;
        ReceivedNative.UseForTests(_r);
        Kiln.Backend.Current = new Backend("items.move", "items.move.pickup", "items.received", "items.instances");
        (_calls, _reserved, _available, _detail, _last) = (0, ItemsNative.HasCheckedMove | ItemsNative.HasPickupMove, 1, "", default);
    }

    public void Dispose()
    {
        Kiln.Backend.Current = _was;
        for (var i = 0; i < _fields.Length; i++) _fields[i].SetValue(null, _previous[i]);
        ReceivedNative.ResetForTests();
        NativeMemory.Free(_t);
        NativeMemory.Free(_r);
    }

    [Fact]
    public void The_mirrors_have_the_headers_layouts()
    {
        // kiln_items_received.h: KilnItemsReceived 72 bytes, KilnItemsReceivedStatus 216, the table 32 on x64;
        // kiln_items.h: KILN_ITEMS_MOVE_AS_PICKUP 0x20, KILN_ITEMS_HAS_PICKUP_MOVE 0x04
        Assert.Equal((72, 216, 32), (sizeof(ReceivedNative.Row), sizeof(ReceivedNative.Status), sizeof(ReceivedNative.Table)));
        Assert.Equal(16, (int)Marshal.OffsetOf<ReceivedNative.Row>(nameof(ReceivedNative.Row.Slot)));
        Assert.Equal(32, (int)Marshal.OffsetOf<ReceivedNative.Row>(nameof(ReceivedNative.Row.Source)));
        Assert.Equal(40, (int)Marshal.OffsetOf<ReceivedNative.Row>(nameof(ReceivedNative.Row.Level)));
        Assert.Equal(48, (int)Marshal.OffsetOf<ReceivedNative.Row>(nameof(ReceivedNative.Row.Owner)));
        Assert.Equal(64, (int)Marshal.OffsetOf<ReceivedNative.Row>(nameof(ReceivedNative.Row.Step)));
        Assert.Equal(16, (int)Marshal.OffsetOf<ReceivedNative.Status>(nameof(ReceivedNative.Status.Commits)));
        Assert.Equal(56, (int)Marshal.OffsetOf<ReceivedNative.Status>("Detail"));
        Assert.Equal((0x20u, 0x04u, 16), (ItemsNative.MoveAsPickup, ItemsNative.HasPickupMove, (int)MoveOptions.AsPickup));
    }

    [Fact]
    public void AsPickup_sends_the_flag_and_a_plain_move_does_not()
    {
        Assert.True(Items.PickupMovesAvailable);
        _ = Items.Move(Chest, ChestSlot, Player, 3, MoveOptions.AsPickup).Result;
        Assert.Equal(1, _calls);
        Assert.Equal(ItemsNative.MoveAsPickup, _last.Flags & ItemsNative.MoveAsPickup);
        Assert.Equal((3u, Chest.Value, Player.Value), (_last.Count, _last.From, _last.To));
        _ = Items.Move(Chest, ChestSlot, Player).Result;
        Assert.Equal(2, _calls);
        Assert.Equal(0u, _last.Flags & ItemsNative.MoveAsPickup);
        _ = Items.MoveAll(Chest, Player, MoveOptions.AsPickup | MoveOptions.ActionBar).Result;
        Assert.Equal(ItemsNative.MoveAsPickup | ItemsNative.MoveActionBar, _last.Flags);
    }

    [Fact]
    public void AsPickup_on_an_older_kiln_items_is_unavailable_and_never_sent()
    {
        _reserved = ItemsNative.HasCheckedMove;  // kiln.items before 0.2.0-dev.32.11: no pickup bit, and its move refuses the flag
        Assert.True(Items.MovesAvailable);
        Assert.False(Items.PickupMovesAvailable);
        var r = Items.Move(Chest, ChestSlot, Player, 0, MoveOptions.AsPickup).Result;
        Assert.Equal(ItemsStatus.Unavailable, r.Status);
        Assert.Contains("update Kiln", r.Message);
        Assert.Equal(0, _calls);
        // the capability row off (this game build): the same, never sent
        _reserved = ItemsNative.HasPickupMove;
        Kiln.Backend.Current = new Backend("items.move");
        Assert.False(Items.PickupMovesAvailable);
        Assert.Equal(ItemsStatus.Unavailable, Items.QuickStack(Chest, Player, MoveOptions.AsPickup).Result.Status);
        Assert.Equal(0, _calls);
    }

    [Fact]
    public void ReceivedEventsAvailable_follows_the_capability_and_kiln_items_received()
    {
        Assert.True(Items.ReceivedEventsAvailable);
        _available = 0;
        Assert.False(Items.ReceivedEventsAvailable);
        _available = 1;
        ReceivedNative.UseForTests(null);  // an older kiln-items.dll: no table
        Assert.False(Items.ReceivedEventsAvailable);
        ReceivedNative.UseForTests(_r);
        Kiln.Backend.Current = new Backend("items.move");
        Assert.False(Items.ReceivedEventsAvailable);
    }

    private static ReceivedNative.Row Row(uint kind, uint flags, uint pide = 0, ulong owner = 0, ushort level = 0, byte rarity = 0xFF) => new()
    {
        Player = 3, Item = 0x43108313, Count = 1, Kind = kind, Slot = SlotId.Of(new EntityId(3), 4).Value, Pide = pide,
        Source = kind == ReceivedNative.KindCreated ? 0u : 5000u, Flags = flags, Level = level, Rarity = rarity, Owner = owner, Step = 77,
    };

    [Fact]
    public void A_gear_row_becomes_an_event_with_its_item_entity_level_and_rarity()
    {
        var mods = new ItemsReceived.ModNames();
        var e = ItemsReceived.Of(Row(ReceivedNative.KindInventory, ReceivedNative.FlagGear | ReceivedNative.FlagLevel | ReceivedNative.FlagPickup,
            pide: 2543, level: 20, rarity: 3), mods);
        Assert.Equal((Player, new ItemId(0x43108313), 1, ReceivedKind.Inventory, new EntityId(5000)), (e.Player, e.Item, e.Count, e.Kind, e.Source));
        Assert.Equal(new EntityId(2543), e.ItemEntity);
        Assert.Equal(ItemInstanceRef.None, e.Ref);  // stamp 0: items.instances off for this row
        Assert.Equal((20, ItemRarity.Epic), (e.Level, e.Rarity));
        Assert.True(e.Pickup);
        Assert.Null(e.Mod);  // the game did it (no BY_KILN)
        Assert.Equal(SlotId.Of(new EntityId(3), 4), e.Slot);
        Assert.Equal(77ul, e.Step);
        // the name: this test's made-up table has no catalog functions, so ask without a kiln.items table (Kiln's shipped
        // names, else one made from the id): never null or empty
        _fields[0].SetValue(null, null);
        _fields[1].SetValue(null, null);
        Assert.False(string.IsNullOrEmpty(e.DisplayName));
        Assert.Contains("received 1 x", e.ToString());
    }

    [Fact]
    public void A_plain_row_has_no_item_entity_level_or_rarity_and_Kiln_rows_name_kiln()
    {
        var mods = new ItemsReceived.ModNames();
        var plain = ItemsReceived.Of(Row(ReceivedNative.KindCreated, ReceivedNative.FlagByKiln | ReceivedNative.FlagLevel, level: 9, rarity: 1), mods);
        Assert.Equal(EntityId.None, plain.ItemEntity);
        Assert.Null(plain.Level);
        Assert.Null(plain.Rarity);
        Assert.Equal(ReceivedKind.Created, plain.Kind);
        Assert.Equal(EntityId.None, plain.Source);
        Assert.Equal("kiln", plain.Mod);  // owner 0: Kiln's own work
        Assert.Equal("kiln", mods.Of(0xDEAD));  // an owner no loaded mod has (a native plugin)
        var odd = ItemsReceived.Of(Row(9, ReceivedNative.FlagGear, pide: 7, rarity: 9), mods);
        Assert.Equal(ReceivedKind.Unknown, odd.Kind);  // a code this Kiln does not know
        Assert.Null(odd.Level);  // no LEVEL flag: not read
        Assert.Null(odd.Rarity);
    }
}
