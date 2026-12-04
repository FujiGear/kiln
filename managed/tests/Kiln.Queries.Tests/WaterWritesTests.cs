// SPDX-License-Identifier: MIT
// Kiln.Queries.WaterWrites (since 0.2.0-dev.32.17; internal, for Kiln.Build's water edits): the mirror is the header's
// records, the numbers are checked before kiln.queries is asked, every native answer maps to one status, and the calls
// reach the table with what was asked (a fake table here: the test kit's kiln.queries has no water members, so through
// it every write is Off).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace QueriesTests;

public sealed unsafe class WaterWritesTests
{
    private static readonly WorldPosition A = new(1000, 40, 2000);

    [Fact]
    public void The_mirror_is_the_headers_records()
    {
        Assert.Equal(48, sizeof(QueriesNative.WaterWriteRequest));
        Assert.Equal(56, sizeof(QueriesNative.WaterBoxRequest));
        Assert.Equal(80, sizeof(QueriesNative.WaterWriteResult));
        Assert.Equal(104, sizeof(QueriesNative.TableWaterWrites));
        Assert.Equal(256, WaterWrites.UnitsPerCell);
        Assert.Equal("queries.water_write", QueriesCaps.WaterWrite);
    }

    [Theory]
    [InlineData(0, 0u, (int)WaterWriteStatus.Ok)]
    [InlineData(0, 1u, (int)WaterWriteStatus.Outside)]
    [InlineData(0, 2u, (int)WaterWriteStatus.NotLoaded)]
    [InlineData(0, 3u, (int)WaterWriteStatus.OutOfMemory)]
    [InlineData(0, 4u, (int)WaterWriteStatus.NotReady)]
    [InlineData(0, 5u, (int)WaterWriteStatus.Fault)]    // BUDGET: reserved, never answered (no step budget)
    [InlineData(0, 6u, (int)WaterWriteStatus.Fault)]
    [InlineData(0, 99u, (int)WaterWriteStatus.Fault)]   // a status this Kiln does not know: never Ok
    [InlineData(1, 0u, (int)WaterWriteStatus.BadArgs)]  // KILN_ERR_INVALID_ARGUMENT
    [InlineData(3, 0u, (int)WaterWriteStatus.Off)]      // KILN_ERR_UNAVAILABLE
    [InlineData(4, 0u, (int)WaterWriteStatus.WrongThread)]
    [InlineData(7, 0u, (int)WaterWriteStatus.Fault)]    // any other code
    public void Every_native_answer_is_one_status(int rc, uint status, int want) =>  // int: the enum is internal
        Assert.Equal((WaterWriteStatus)want, WaterWrites.Map(rc, status));

    [Fact]
    public void The_numbers_are_checked_before_the_table_is_asked()
    {
        var t = FakeTable.Make();
        FakeTable.Reset();
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, 256, 0, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, 256, double.NaN, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, 256, double.PositiveInfinity, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, 256, 1e300, false));  // no float value: the game takes an f32
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, 0, 1, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, A, -5, 1, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Add(t, new WorldPosition(double.PositiveInfinity, 0, 0), 256, 1, false));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Remove(t, new WorldPosition(0, 3e9, 0), 256, 1));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.Remove(t, A, 256, -1));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.ClearBox(t, new(5, 0, 0), new(4, 1, 1), out _, out _));
        Assert.Equal((WaterWriteStatus.BadArgs, 0), WaterWrites.ClearBox(t, new(0, double.NaN, 0), new(1, 1, 1), out _, out _));
        Assert.Equal(0, FakeTable.Calls);
        // no caps (the old 8 m radius, 262,144 units and 128 m box are gone): large requests reach the table as asked
        Assert.Equal(WaterWriteStatus.Ok, WaterWrites.Add(t, A, int.MaxValue, 500, false).Status);
        Assert.Equal((int.MaxValue, 500.0), ((int)FakeTable.Request.Units, FakeTable.Request.Radius));
        Assert.Equal(WaterWriteStatus.Ok, WaterWrites.Remove(t, A, 10_000_000, float.MaxValue).Status);
        Assert.Equal((10_000_000u, (double)float.MaxValue), (FakeTable.Request.Units, FakeTable.Request.Radius));
        Assert.Equal(WaterWriteStatus.Ok, WaterWrites.ClearBox(t, new(-1e6, -9000, -1e6), new(1e6, 9000, 1e6), out _, out _).Status);
        Assert.Equal(new WorldPosition(1e6, 9000, 1e6), FakeTable.Box.Max.Position);
        Assert.Equal(WaterWriteStatus.Ok, WaterWrites.ClearBox(t, A, A, out _, out _).Status);  // a point box
        Assert.Equal(4, FakeTable.Calls);
        // no table: off, and nothing asked
        Assert.Equal((WaterWriteStatus.Off, 0), WaterWrites.Add(null, A, 256, 1, false));
        Assert.Equal((WaterWriteStatus.Off, 0), WaterWrites.ClearBox(null, A, A, out _, out _));
    }

    [Fact]
    public void The_calls_reach_the_table_with_what_was_asked()
    {
        var t = FakeTable.Make();
        FakeTable.Reset();
        FakeTable.Units = 300;
        Assert.Equal((WaterWriteStatus.Ok, 300), WaterWrites.Add(t, A, 512, 2.5, true));
        Assert.Equal("add", FakeTable.Last);
        Assert.Equal(1u, FakeTable.Request.Flags);
        Assert.Equal((uint)sizeof(QueriesNative.WaterWriteRequest), FakeTable.Request.Size);
        Assert.Equal(A, FakeTable.Request.At.Position);
        Assert.Equal(2.5, FakeTable.Request.Radius);
        Assert.Equal(512u, FakeTable.Request.Units);
        Assert.Equal((WaterWriteStatus.Ok, 300), WaterWrites.Remove(t, A, 1024, 0.25));
        Assert.Equal("remove", FakeTable.Last);
        Assert.Equal(0u, FakeTable.Request.Flags);
        Assert.Equal(1024u, FakeTable.Request.Units);
        // a refusal keeps no units
        FakeTable.Status = 2;
        Assert.Equal((WaterWriteStatus.NotLoaded, 0), WaterWrites.Add(t, A, 256, 1, false));
        FakeTable.Status = 0;
        FakeTable.Rc = 3;
        Assert.Equal((WaterWriteStatus.Off, 0), WaterWrites.Remove(t, A, 256, 1));
        FakeTable.Rc = 0;
        // ClearBox: the box as the game cleared it (clamped), or the box as asked when not Ok
        FakeTable.Units = 0;
        FakeTable.Clamp = (new(-20, 10, -30), new(10, 60, 30));
        var r = WaterWrites.ClearBox(t, new(-50, 0, -40), new(10, 70, 30), out var min, out var max);
        Assert.Equal((WaterWriteStatus.Ok, 0), r);
        Assert.Equal("clear", FakeTable.Last);
        Assert.Equal(new WorldPosition(-50, 0, -40), FakeTable.Box.Min.Position);
        Assert.Equal(new WorldPosition(10, 70, 30), FakeTable.Box.Max.Position);
        Assert.Equal(new WorldPosition(-20, 10, -30), min);
        Assert.Equal(new WorldPosition(10, 60, 30), max);
        FakeTable.Status = 1;
        r = WaterWrites.ClearBox(t, new(90, 20, 0), new(100, 30, 10), out min, out max);
        Assert.Equal((WaterWriteStatus.Outside, 0), r);
        Assert.Equal(new WorldPosition(90, 20, 0), min);
        Assert.Equal(new WorldPosition(100, 30, 10), max);
        FakeTable.Status = 0;
    }

    [Fact]
    public void On_the_test_kits_kiln_queries_the_writes_are_off()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        Assert.False(kiln.Run(() => WaterWrites.Available));
        Assert.Equal((WaterWriteStatus.Off, 0), kiln.Run(() => WaterWrites.Add(A, 256, 1)));
        Assert.Equal((WaterWriteStatus.Off, 0), kiln.Run(() => WaterWrites.Remove(A, 256, 1)));
        Assert.Equal((WaterWriteStatus.Off, 0), kiln.Run(() => WaterWrites.ClearBox(A, A)));
        // bad numbers say so first, off the tick thread says so before the table is looked at
        Assert.Equal((WaterWriteStatus.BadArgs, 0), kiln.Run(() => WaterWrites.Add(A, 256, double.NaN)));
        Assert.Equal((WaterWriteStatus.Off, 0), kiln.Run(() => WaterWrites.Add(A, 256, 9)));  // past the old 8 m cap: not a bad number
        Assert.Equal((WaterWriteStatus.WrongThread, 0), WaterWrites.Add(A, 256, 1));
        Assert.Equal((WaterWriteStatus.WrongThread, 0), WaterWrites.ClearBox(A, A));
    }

    // A kiln.queries table with the water writes: each records what it was asked and answers what the test set.
    private static class FakeTable
    {
        public static int Calls, Rc;
        public static uint Status, Units;
        public static string Last = "";
        public static QueriesNative.WaterWriteRequest Request;
        public static QueriesNative.WaterBoxRequest Box;
        public static (WorldPosition Min, WorldPosition Max) Clamp;
        private static QueriesNative.TableWaterWrites* _table;

        public static QueriesNative.TableWaterWrites* Make()
        {
            if (_table != null) return _table;
            var t = (QueriesNative.TableWaterWrites*)NativeMemory.AllocZeroed((nuint)sizeof(QueriesNative.TableWaterWrites));  // process lifetime
            t->Base.Base.Base.Header = new ServiceHeader { Size = (uint)sizeof(QueriesNative.TableWaterWrites), Version = QueriesNative.Version };
            t->WaterAdd = &Add;
            t->WaterRemove = &Remove;
            t->WaterClearBox = &Clear;
            return _table = t;
        }

        public static void Reset() => (Calls, Rc, Status, Units, Last, Clamp) = (0, 0, 0, 0, "", default);

        private static int Answer(string what, QueriesNative.WaterWriteResult* out_)
        {
            Calls++;
            Last = what;
            Assert.Equal((uint)sizeof(QueriesNative.WaterWriteResult), out_->Size);
            out_->Status = Status;
            out_->Ok = Status == 0 ? 1u : 0u;
            out_->Units = Status == 0 ? Units : 0;
            return Rc;
        }

        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static int Add(ulong owner, QueriesNative.WaterWriteRequest* request, QueriesNative.WaterWriteResult* out_)
        {
            Request = *request;
            return Answer("add", out_);
        }

        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static int Remove(ulong owner, QueriesNative.WaterWriteRequest* request, QueriesNative.WaterWriteResult* out_)
        {
            Request = *request;
            return Answer("remove", out_);
        }

        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static int Clear(ulong owner, QueriesNative.WaterBoxRequest* request, QueriesNative.WaterWriteResult* out_)
        {
            Box = *request;
            var rc = Answer("clear", out_);
            out_->Min = new QueriesNative.Vec3(Clamp.Min);
            out_->Max = new QueriesNative.Vec3(Clamp.Max);
            return rc;
        }
    }
}
