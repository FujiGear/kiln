// SPDX-License-Identifier: MIT
// ClientItems (0.2.0-dev.32.13) offline, over a made-up kiln.items.client table: the mirrors' layouts against
// kiln_items_client.h, what each move shape hands kiln.items.client, and how its answers become refusals. The queue, the
// pacing, the command a move becomes and the move's rules are native/services/items/tests/client_items_test.cpp; the
// game's side is unverified in a game (docs/kiln/services/items.md, "From a joined client").
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.ItemsTests;

// swaps ClientItems' table for a made-up one: never at the same time as another test that does
[Collection("items table")]
public sealed unsafe class ClientItemsTests : IDisposable
{
    private sealed class Backend(params string[] features) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => features.Contains(name);
        public nint Service(string name, uint minVersion) => 0;
        public void Log(ulong owner, LogLevel level, string text) { }
    }

    private static int _calls, _rc;
    private static ulong _owner;
    private static ClientItemsNative.Move _last;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Submit(ulong owner, ulong session, ClientItemsNative.Move* move, uint* id)
    {
        _calls++;
        _owner = owner;
        _last = *move;
        if (_rc == ClientItemsNative.Ok) *id = 7;
        return _rc;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GetStatus(ClientItemsNative.Status* s)
    {
        s->Reads = 1;
        s->Moves = 1;
        return ClientItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int MoveStatus(ulong owner, uint id, ClientItemsNative.MoveStatus* s)
    {
        if (owner != 11 || id != 7) return ClientItemsNative.NotFound;
        s->State = 2;  // KILN_ITEMS_CLIENT_MOVE_SENT
        s->Step = 99;
        return ClientItemsNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Cancel(ulong owner, uint id, uint* cancelled)
    {
        *cancelled = owner == 11 && id == 7 ? 1u : 0u;
        return ClientItemsNative.Ok;
    }

    private readonly IKilnBackend _was = Kiln.Backend.Current;
    private readonly ModContext? _caller = ModContext.CurrentMod;
    private readonly ClientItemsNative.Table* _t;

    private static readonly EntityId Chest = new(5000), Player = new(3);
    private static readonly SlotId From = SlotId.Of(new EntityId(3), 4), To = SlotId.Of(new EntityId(5001), 2);

    public ClientItemsTests()
    {
        _t = (ClientItemsNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(ClientItemsNative.Table));
        _t->Header = new ServiceHeader { Size = (uint)sizeof(ClientItemsNative.Table), Version = 1 };
        _t->GetStatus = &GetStatus;
        _t->Submit = &Submit;
        _t->GetMoveStatus = &MoveStatus;
        _t->CancelFn = &Cancel;
        ClientItemsNative.UseForTests(_t);
        Kiln.Backend.Current = new Backend(ClientItems.ReadCapability, ClientItems.MoveCapability);
        ModContext.CurrentMod = HostAccess.CreateContext(new ModInfo("mod-a", "mod-a", "1", ""), 11, "");
        (_calls, _rc, _owner, _last) = (0, ClientItemsNative.Ok, 0, default);
    }

    public void Dispose()
    {
        ModContext.CurrentMod = _caller;
        Kiln.Backend.Current = _was;
        ClientItemsNative.ResetForTests();
        NativeMemory.Free(_t);
    }

    [Fact]
    public void The_mirrors_have_the_headers_layouts()
    {
        // kiln_items_client.h: KilnItemsClientMove 40 bytes, KilnItemsClientStatus 184, KilnItemsClientMoveStatus 64, the
        // table 72 on x64
        Assert.True(ClientItemsNative.LayoutOk);
        Assert.Equal((40, 184, 64, 72), (sizeof(ClientItemsNative.Move), sizeof(ClientItemsNative.Status),
            sizeof(ClientItemsNative.MoveStatus), sizeof(ClientItemsNative.Table)));
        Assert.Equal(8, (int)Marshal.OffsetOf<ClientItemsNative.Move>(nameof(ClientItemsNative.Move.SourceSlot)));
        Assert.Equal(24, (int)Marshal.OffsetOf<ClientItemsNative.Move>(nameof(ClientItemsNative.Move.Source)));
        Assert.Equal(36, (int)Marshal.OffsetOf<ClientItemsNative.Move>(nameof(ClientItemsNative.Move.Flag)));
        Assert.Equal(24, (int)Marshal.OffsetOf<ClientItemsNative.Status>("Detail"));
        Assert.Equal(24, (int)Marshal.OffsetOf<ClientItemsNative.MoveStatus>(nameof(ClientItemsNative.MoveStatus.Move)));
        Assert.Equal(48, (int)Marshal.OffsetOf<ClientItemsNative.Table>(nameof(ClientItemsNative.Table.Submit)));
    }

    [Fact]
    public void Move_sends_the_slots_and_the_amount()
    {
        var r = ClientItems.Move(From, To);
        Assert.True(r.Ok);
        Assert.Equal(ClientMoveRefusal.None, r.Refusal);
        Assert.Equal((1, 11ul), (_calls, _owner));
        Assert.Equal((From.Value, To.Value, 0u, 0u), (_last.SourceSlot, _last.TargetSlot, _last.Source, _last.Target));
        Assert.Equal((2u, 0u, 0u, 40u), (_last.Amount, _last.Count, _last.Flag, _last.Size));  // All, no count, no flag
        Assert.Equal(7u, r.Move!.Id);
        Assert.Equal((ClientMoveState.Sent, true, 99ul), (r.Move.State, r.Move.IsFinal, r.Move.Step));
        Assert.True(r.Move.Cancel());
        Assert.Equal(ClientTransferAmount.All, r.Move.Request.Amount);

        Assert.True(ClientItems.Move(From, To, 5).Ok);
        Assert.Equal((3u, 5u), (_last.Amount, _last.Count));  // CustomAmount 5: a split
        Assert.Throws<ArgumentOutOfRangeException>(() => ClientItems.Move(From, To, 70000));
        Assert.Throws<ArgumentException>(() => ClientItems.Move(default, To));
        Assert.Equal(2, _calls);
    }

    [Fact]
    public void Transfer_sends_the_games_fields_with_one_flag()
    {
        var quick = new ClientTransfer { Source = Player, Target = Chest, Amount = ClientTransferAmount.All, RefillStacks = true };
        Assert.True(ClientItems.Transfer(quick).Ok);
        Assert.Equal((Player.Value, Chest.Value, 2u, 1u), (_last.Source, _last.Target, _last.Amount, _last.Flag));
        Assert.True(ClientItems.Transfer(quick with { RefillStacks = false, MoveAllStacks = true }).Ok);
        Assert.Equal(2u, _last.Flag);
        Assert.True(ClientItems.Transfer(quick with { RefillStacks = false, Gifting = true }).Ok);
        Assert.Equal(5u, _last.Flag);  // KILN_ITEMS_CLIENT_FLAG_GIFTING
        Assert.True(ClientItems.Transfer(new ClientTransfer { SourceSlot = From, Target = Chest, Amount = ClientTransferAmount.Destroy }).Ok);
        Assert.Equal((4u, 0u), (_last.Amount, _last.Flag));
        // a custom amount out of range goes to kiln.items.client as no count, which refuses it
        Assert.True(ClientItems.Transfer(quick with { RefillStacks = false, Amount = ClientTransferAmount.CustomAmount, CustomAmount = -1 }).Ok);
        Assert.Equal(uint.MaxValue, _last.Count);
        Assert.Equal(5, _calls);
        // two flags: the game's command carries one
        Assert.Throws<ArgumentException>(() => ClientItems.Transfer(quick with { MoveAllStacks = true }));
        Assert.Equal(5, _calls);
    }

    [Fact]
    public void Refusals_say_why_and_an_off_row_throws()
    {
        (int Rc, ClientMoveRefusal Refusal)[] cases =
        [
            (ClientItemsNative.ErrBusy, ClientMoveRefusal.Busy), (ClientItemsNative.ErrStale, ClientMoveRefusal.Stale),
            (ClientItemsNative.Revoked, ClientMoveRefusal.ModUnloaded), (ClientItemsNative.InvalidArgument, ClientMoveRefusal.Rejected),
        ];
        foreach (var (rc, refusal) in cases)
        {
            _rc = rc;
            var r = ClientItems.Move(From, To);
            Assert.False(r.Ok);
            Assert.Equal(refusal, r.Refusal);
            Assert.False(string.IsNullOrEmpty(r.Reason));
            Assert.Null(r.Move);
        }
        _rc = ClientItemsNative.Unavailable;
        Assert.Throws<KilnUnavailableException>(() => ClientItems.Move(From, To));
        // no local player here: quick stack is refused stale, never sent
        _rc = ClientItemsNative.Ok;
        var calls = _calls;
        Assert.Equal(ClientMoveRefusal.Stale, ClientItems.QuickStack(Chest).Refusal);
        Assert.Equal(calls, _calls);
        // the row off (this game build), or no kiln.items.client (an older Kiln): unavailable, never sent
        Kiln.Backend.Current = new Backend(ClientItems.ReadCapability);
        Assert.Throws<KilnUnavailableException>(() => ClientItems.Move(From, To));
        Kiln.Backend.Current = new Backend(ClientItems.ReadCapability, ClientItems.MoveCapability);
        ClientItemsNative.UseForTests(null);
        Assert.Throws<KilnUnavailableException>(() => ClientItems.MoveAll(Chest));
        Assert.False(ClientItems.MovesAvailable);
        Assert.Null(ClientItems.Status);
        Assert.Equal(calls, _calls);
    }
}
