// SPDX-License-Identifier: MIT
using System.Numerics;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Contract.Tests;

/// <summary>Vfx.Move (since 0.2.0-dev.32.12) by the contract: its checks come first and never throw, every answer of
/// kiln.vfx has its result, the member is appended at the end of kiln.vfx's table, the relay's message round-trips, and the
/// thread rule is the side's (no attribute), as for the other relayed calls.</summary>
public sealed unsafe class VfxMoveContractTests : FakeTableTest
{
    private static readonly WorldPosition Here = new(10, 20, 30);

    [Fact]
    public void A_move_checks_its_position_and_rotation_first()
    {
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), new WorldPosition(double.NaN, 0, 0)));
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), new WorldPosition(0, double.PositiveInfinity, 0)));
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), Here, new Quaternion(0, 0, 0, 0)));
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), Here, new Quaternion(float.NaN, 0, 0, 1)));
        Assert.Equal(VfxMoveResult.NotFound, Vfx.Move(VfxHandle.None, Here));
    }

    [Theory]
    [InlineData(2147483648d)]
    [InlineData(-2147483649d)]
    [InlineData(double.MaxValue)]
    public void A_move_rejects_positions_outside_signed_32_32(double coordinate)
    {
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), new WorldPosition(coordinate, 0, 0)));
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), new WorldPosition(0, coordinate, 0)));
        Assert.Equal(VfxMoveResult.Invalid, Vfx.Move(new VfxHandle(5), new WorldPosition(0, 0, coordinate)));
    }

    [Fact]
    public void Without_kiln_vfx_nothing_moves_and_the_guard_says_so()
    {
        StartRows(typeof(Vfx).Assembly);
        Assert.False(Vfx.MoveAvailable);
        Assert.Equal(VfxMoveResult.Unavailable, Vfx.Move(new VfxHandle(7), Here));
        Assert.Equal(VfxMoveResult.Unavailable, Vfx.Move(new VfxHandle(7), Here, Quaternion.Identity));
        // a server handle with no relay channel and no copy on this host
        Assert.Equal(VfxMoveResult.Unavailable, Vfx.Move(new VfxHandle(VfxCore.RemoteBit | 3), Here));
    }

    [Theory]
    [InlineData(VfxNative.Ok, VfxMoveResult.Moved)]
    [InlineData(VfxNative.NotFound, VfxMoveResult.NotFound)]
    [InlineData(VfxNative.InvalidArgument, VfxMoveResult.Attached)]  // the position and rotation were checked before the call
    [InlineData(VfxNative.Unavailable, VfxMoveResult.Unavailable)]
    [InlineData(7, VfxMoveResult.Unavailable)]
    public void Every_answer_of_kiln_vfx_has_its_result(int rc, VfxMoveResult result) => Assert.Equal(result, VfxCore.MoveResultOf(rc));

    [Fact]
    public void Move_is_appended_after_the_budget_members()
    {
        Assert.Equal(136, (int)Marshal.OffsetOf<VfxNative.MoveTable>(nameof(VfxNative.MoveTable.Move)));
        Assert.Equal(144, sizeof(VfxNative.MoveTable));
        Assert.Equal(136, sizeof(VfxNative.BudgetTable));  // what an older kiln.vfx's header covers: no move
        Assert.Equal(32u, VfxNative.HasMove);
    }

    [Fact]
    public void The_header_must_cover_the_entire_move_pointer()
    {
        var table = Alloc<VfxNative.MoveTable>();
        // A non-null sentinel must never be read or called through an older table's prefix.
        table->Move = (delegate* unmanaged[Cdecl]<uint, VfxNative.Vec3*, float*, int>)(nint)1;
        Swap(typeof(VfxNative), "_table", Box((VfxNative.Table*)table));
        foreach (var size in new uint[] { 112, 136, 137, 143 })
        {
            table->Budget.V1.Header.Size = size;
            Assert.True(VfxNative.MoveFn == null);
        }
        table->Budget.V1.Header.Size = 144;
        Assert.True(VfxNative.MoveFn == table->Move);
        table->Move = null;
        Assert.True(VfxNative.MoveFn == null);
    }

    [Fact]
    public void The_relay_message_round_trips_with_and_without_a_rotation()
    {
        var turned = new VfxRelay.MoveMsg(VfxCore.RemoteBit | 9, new WorldPosition(-1.5, 2.25, 1e6), Quaternion.CreateFromYawPitchRoll(1, 0, 0));
        var kept = new VfxRelay.MoveMsg(VfxCore.RemoteBit | 10, Here, null);
        foreach (var m in new[] { turned, kept })
        {
            var w = new NetWriter();
            VfxRelay.EncodeMove(m, w);
            var r = new NetReader(w.ToArray());
            Assert.Equal(m, VfxRelay.DecodeMove(ref r));
        }
        var a = new NetWriter();
        VfxRelay.EncodeMove(turned, a);
        var b = new NetWriter();
        VfxRelay.EncodeMove(kept, b);
        Assert.Equal(16, a.ToArray().Length - b.ToArray().Length);  // the rotation only when there is one
    }

    [Fact]
    public void Move_follows_the_side_like_the_other_relayed_calls()
    {
        var move = Method(typeof(Vfx), "Move", typeof(VfxHandle), typeof(WorldPosition), typeof(Quaternion?));
        Assert.Empty(move.GetCustomAttributes(typeof(TickThreadOnlyAttribute), false));
        Assert.Empty(move.GetCustomAttributes(typeof(AnyThreadAttribute), false));
        Assert.Equal(typeof(VfxMoveResult), move.ReturnType);
    }
}
