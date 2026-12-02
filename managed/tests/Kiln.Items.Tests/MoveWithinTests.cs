// SPDX-License-Identifier: MIT
// Items.MoveWithin and Items.MovesWithinAvailable (since 0.2.0-dev.32.11; asked for by Flamebound Ledger) offline, over a
// made-up kiln.items v3 table: what the call refuses itself, and what it hands kiln.items. The rules inside the inventory
// transaction (cells, move / merge / swap, the after-check) are native/services/items/tests/slotmove_logic_test.cpp and
// move_test.cpp's "within" cases.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.ItemsTests;

// swaps Items' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class MoveWithinTests : IDisposable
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
    private static byte _moves = 1;
    private static uint _reserved = ItemsNative.HasCheckedMove | Items.HasMoveWithinBit;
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
        s->Moves = _moves;
        s->Reserved = _reserved;
        var bytes = System.Text.Encoding.UTF8.GetBytes(_detail);
        for (var i = 0; i < bytes.Length && i < 159; i++) s->Detail[i] = bytes[i];
        return ItemsNative.Ok;
    }

    private static readonly BindingFlags Statics = BindingFlags.Static | BindingFlags.NonPublic;
    private readonly FieldInfo[] _fields = new[] { "_table", "_v3" }.Select(n => typeof(Items).GetField(n, Statics)!).ToArray();
    private readonly object?[] _previous;
    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ItemsNative.TableV3* _t;

    private static readonly EntityId Player = new(3);
    private static readonly SlotId BagA = SlotId.Of(new EntityId(4001), 2), BagB = SlotId.Of(new EntityId(4002), 5);
    private static readonly ItemId Wood = new(0x1111), Iron = new(0x3333), Sword = new(0x2222);

    public MoveWithinTests()
    {
        _previous = _fields.Select(f => f.GetValue(null)).ToArray();
        _t = (ItemsNative.TableV3*)NativeMemory.AllocZeroed((nuint)sizeof(ItemsNative.TableV3));
        _t->V2.V1.Header = new ServiceHeader { Size = (uint)sizeof(ItemsNative.TableV3), Version = 3 };
        _t->Move = &Move;
        _t->GetStatus2 = &Status2;
        _fields[0].SetValue(null, Pointer.Box(_t, typeof(ItemsNative.Table*)));
        _fields[1].SetValue(null, null);
        Kiln.Backend.Current = new Backend("items.move", "items.instances");
        (_calls, _moves, _reserved, _detail, _last) = (0, 1, ItemsNative.HasCheckedMove | Items.HasMoveWithinBit, "", default);
    }

    public void Dispose()
    {
        Kiln.Backend.Current = _was;
        for (var i = 0; i < _fields.Length; i++) _fields[i].SetValue(null, _previous[i]);
        NativeMemory.Free(_t);
    }

    private static InventorySlot Plain(SlotId slot, ItemId item, int count) =>
        new(slot, item, count, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0);

    private static InventorySlot Gear(SlotId slot, uint pide, ItemInstanceRef itemRef) =>
        new(slot, Sword, 1, new EntityId(pide), 3, ItemRarity.Rare, InventoryCategory.Generic, 0, true, false, false, 0) { Ref = itemRef };

    private static ItemInstanceRef RefOf(uint pide, uint stamp) =>
        new(new EntityRef(new EntityId(pide), IdentitySources.Stamp(EntitySourceOrder.Items, stamp)), Sword);

    [Fact]
    public void The_flag_and_the_status_bit_are_the_headers_and_bits_of_their_own()
    {
        // native kiln_items.h: KILN_ITEMS_MOVE_WITHIN 0x40, KILN_ITEMS_HAS_MOVE_WITHIN 0x08 (slotmove_logic.h asserts them)
        Assert.Equal((0x40u, 0x08u), (Items.MoveWithinFlag, Items.HasMoveWithinBit));
        Assert.Equal(0u, Items.MoveWithinFlag & (ItemsNative.MoveDryRun | ItemsNative.MoveEquipped | ItemsNative.MoveActionBar |
            ItemsNative.MoveSilent | ItemsNative.MoveChecked));
        Assert.Equal(0u, Items.HasMoveWithinBit & (ItemsNative.HasCheckedMove | ItemsNative.HasSortKeep));
    }

    [Fact]
    public void Null_slots_throw_ArgumentNullException()
    {
        var e = Assert.Throws<ArgumentNullException>(() => { _ = Items.MoveWithin(Player, null!, Plain(BagB, ItemId.None, 0), 1); });
        Assert.Equal("expected", e.ParamName);
        e = Assert.Throws<ArgumentNullException>(() => { _ = Items.MoveWithin(Player, Plain(BagA, Wood, 7), null!, 1); });
        Assert.Equal("destination", e.ParamName);
        Assert.Equal(0, _calls);
    }

    [Fact]
    public void A_runtime_without_moves_within_says_to_update_Kiln_and_moves_that_are_off_say_why()
    {
        _reserved = ItemsNative.HasCheckedMove;  // kiln.items before 0.2.0-dev.32.11: no bit, and its move refuses the flag
        Assert.True(Items.CheckedMovesAvailable);
        Assert.False(Items.MovesWithinAvailable);
        var old = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 7).Result;
        Assert.Equal(ItemsStatus.Unavailable, old.Status);
        Assert.Contains("update Kiln", old.Message);
        Assert.StartsWith("Items.MoveWithin: ", old.Message);

        (_reserved, _moves, _detail) = (ItemsNative.HasCheckedMove | Items.HasMoveWithinBit, 0, "the kiln_items program is not running yet");
        Assert.False(Items.MovesWithinAvailable);
        var off = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 7).Result;
        Assert.Equal(ItemsStatus.Unavailable, off.Status);
        Assert.Contains("the kiln_items program is not running yet", off.Message);
        Assert.DoesNotContain("update Kiln", off.Message);

        Kiln.Backend.Current = new Backend("items.instances");  // capability items.move off
        (_moves, _detail) = (1, "");
        Assert.False(Items.MovesWithinAvailable);
        Assert.Contains("items.move is off", Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 7).Result.Message);
        Assert.Equal(0, _calls);
    }

    [Fact]
    public void A_move_hands_kiln_items_both_flags_one_owner_both_slots_and_both_witnesses()
    {
        Assert.True(Items.MovesWithinAvailable);
        _ = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 3).Result;
        Assert.Equal(1, _calls);
        Assert.Equal((72u, ItemsNative.MoveChecked | Items.MoveWithinFlag, ItemsNative.MoveStack), (_last.Size, _last.Flags, _last.Kind));
        Assert.Equal((Player.Value, Player.Value, 3u, BagA.Value, BagB.Value), (_last.From, _last.To, _last.Count, _last.Slot, _last.ToSlot));
        Assert.Equal((Wood.Value, 7u, 0u, 0u), (_last.Source.Item, _last.Source.Count, _last.Source.Pide, _last.Source.Stamp));
        Assert.Equal(default, _last.Destination);  // an empty destination: all zeros, it must still be empty

        // onto a stack (a merge or a swap: kiln.items decides from what is there)
        _ = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, Iron, 40), 7).Result;
        Assert.Equal((Iron.Value, 40u, 0u, 0u), (_last.Destination.Item, _last.Destination.Count, _last.Destination.Pide, _last.Destination.Stamp));

        // two pieces of gear, each witnessed by its item entity and stamp
        _ = Items.MoveWithin(Player, Gear(BagA, 3077, RefOf(3077, 41)), Gear(BagB, 3078, RefOf(3078, 42)), 1).Result;
        Assert.Equal((Sword.Value, 1u, 3077u, 41u), (_last.Source.Item, _last.Source.Count, _last.Source.Pide, _last.Source.Stamp));
        Assert.Equal((Sword.Value, 1u, 3078u, 42u), (_last.Destination.Item, _last.Destination.Count, _last.Destination.Pide, _last.Destination.Stamp));
        Assert.Equal(3, _calls);
    }

    [Fact]
    public void DryRun_ActionBar_and_Silent_reach_kiln_items_and_nothing_else_is_taken()
    {
        _ = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 7,
            MoveOptions.DryRun | MoveOptions.ActionBar | MoveOptions.Silent).Result;
        Assert.Equal(ItemsNative.MoveChecked | Items.MoveWithinFlag | ItemsNative.MoveDryRun | ItemsNative.MoveActionBar | ItemsNative.MoveSilent,
            _last.Flags);
        Assert.Equal(1, _calls);
        foreach (var refused in new[] { MoveOptions.Equipped, MoveOptions.Equipped | MoveOptions.DryRun, MoveOptions.AsPickup,
                     MoveOptions.AsPickup | MoveOptions.DryRun, (MoveOptions)32, (MoveOptions)64 })
        {
            var r = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Plain(BagB, ItemId.None, 0), 7, refused).Result;
            Assert.Equal(ItemsStatus.Invalid, r.Status);
            Assert.Contains("DryRun, ActionBar and Silent", r.Message);
        }
        Assert.Equal(1, _calls);
    }

    public static TheoryData<string> Refusals => new()
    {
        "count 0", "count over the stack", "empty source", "the same slot", "destination without a slot", "no owner",
        "gear without an item entity",
    };

    [Theory]
    [MemberData(nameof(Refusals))]
    public void What_the_call_refuses_itself_never_reaches_kiln_items(string which)
    {
        var wood = Plain(BagA, Wood, 7);
        var empty = Plain(BagB, ItemId.None, 0);
        var r = (which switch
        {
            "count 0" => Items.MoveWithin(Player, wood, empty, 0),
            "count over the stack" => Items.MoveWithin(Player, wood, empty, 8),
            "empty source" => Items.MoveWithin(Player, Plain(BagA, ItemId.None, 0), empty, 1),
            "the same slot" => Items.MoveWithin(Player, wood, Plain(BagA, Wood, 7), 7),
            "destination without a slot" => Items.MoveWithin(Player, wood, Plain(default, ItemId.None, 0), 1),
            "no owner" => Items.MoveWithin(EntityId.None, wood, empty, 1),
            _ => Items.MoveWithin(Player, Plain(BagA, Sword, 1) with { IsGear = true }, empty, 1),
        }).Result;
        Assert.Equal(ItemsStatus.Invalid, r.Status);
        Assert.Empty(r.Changes);
        Assert.Equal(0, _calls);
    }

    [Fact]
    public void Gear_while_item_instances_are_off_is_unavailable_on_either_side()
    {
        Kiln.Backend.Current = new Backend("items.move");  // no read carries a stamp then
        var source = Items.MoveWithin(Player, Gear(BagA, 3077, ItemInstanceRef.None), Plain(BagB, ItemId.None, 0), 1).Result;
        Assert.Equal(ItemsStatus.Unavailable, source.Status);
        Assert.Contains("items.instances", source.Message);
        var destination = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Gear(BagB, 3078, ItemInstanceRef.None), 7).Result;
        Assert.Equal(ItemsStatus.Unavailable, destination.Status);

        // A view may still carry a stamp from before items.instances went off. It is unavailable, not a stale view.
        source = Items.MoveWithin(Player, Gear(BagA, 3077, RefOf(3077, 41)), Plain(BagB, ItemId.None, 0), 1).Result;
        Assert.Equal(ItemsStatus.Unavailable, source.Status);
        destination = Items.MoveWithin(Player, Plain(BagA, Wood, 7), Gear(BagB, 3078, RefOf(3078, 42)), 7).Result;
        Assert.Equal(ItemsStatus.Unavailable, destination.Status);
        Assert.Equal(0, _calls);
    }

    [Fact]
    public void Items_Move_still_refuses_the_same_owner_without_the_flag()
    {
        var r = Items.Move(Player, BagA, Player).Result;
        Assert.Equal(ItemsStatus.Invalid, r.Status);
        Assert.Contains("same entity", r.Message);
        r = Items.MoveChecked(Player, Plain(BagA, Wood, 7), Player, 7, Plain(BagB, ItemId.None, 0)).Result;
        Assert.Equal(ItemsStatus.Invalid, r.Status);
        Assert.Equal(0, _calls);
    }
}

/// <summary>The test kit does not model moves (items.move is offline there): a mod's test sees moves within one owner as
/// unavailable, as an answer, not an exception (docs/kiln/modding/inventory.md, "Moves within one owner").</summary>
public sealed class MoveWithinKitTests
{
    [Fact]
    public void In_the_test_kit_moves_within_one_owner_are_unavailable()
    {
        using var kiln = new KilnHarness();
        kiln.Step();
        var bag = new EntityId(4001);
        var (available, result) = kiln.Run(() => (Items.MovesWithinAvailable, Items.MoveWithin(new EntityId(3),
            new InventorySlot(SlotId.Of(bag, 0), new ItemId(0x1111), 5, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0),
            new InventorySlot(SlotId.Of(bag, 1), ItemId.None, 0, EntityId.None, 0, null, InventoryCategory.Generic, 0, false, false, false, 0),
            5).Result));
        Assert.False(available);
        Assert.Equal(ItemsStatus.Unavailable, result.Status);
        Assert.StartsWith("Items.MoveWithin: ", result.Message);
    }
}
