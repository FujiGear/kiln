// SPDX-License-Identifier: MIT
// Queries.WaterAt / WaterDepth / WaterArea (since 0.2.0-dev.32.14) on the test kit's kiln.queries, which has no water
// member: the numbers are checked first, then the row names itself; the mirror is the header's records.
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace QueriesTests;

public sealed unsafe class WaterTests
{
    private static readonly WorldPosition A = new(1000, 40, 2000);

    private sealed class WaterBackend(IKilnBackend inner, nint table) : IKilnBackend
    {
        public string Version => inner.Version;
        public bool IsTickThread => inner.IsTickThread;
        public bool HasFeature(string name) => inner.HasFeature(name);
        public void Log(ulong owner, LogLevel level, string text) => inner.Log(owner, level, text);
        public nint Service(string name, uint version) => name == QueriesNative.Service ? table : inner.Service(name, version);
    }

    [System.Runtime.InteropServices.UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int Water(ulong owner, QueriesNative.WaterRequest* request, QueriesNative.WaterResult* result)
    {
        result->Ok = result->Wet = result->Surface = 1;
        result->Depth = request->MaxRise;
        return 0;
    }

    [Fact]
    public void The_legacy_constants_remain_usable_without_compiler_diagnostics()
    {
        foreach (var name in new[] { nameof(Queries.MaxWaterRise), nameof(Queries.MaxWaterPoints) })
            Assert.False(typeof(Queries).GetField(name)!.IsDefined(typeof(ObsoleteAttribute), false));
    }

    [Fact]
    public void An_unavailable_water_read_does_not_allocate_the_whole_requested_grid()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        kiln.Run(() =>
        {
            var before = GC.GetAllocatedBytesForCurrentThread();
            Assert.Throws<KilnUnavailableException>(() => Queries.WaterArea(A, 512, 1));
            Assert.InRange(GC.GetAllocatedBytesForCurrentThread() - before, 0, 512_000);
        });
    }

    [Fact]
    public void Water_reads_accept_more_than_sixteen_metres_and_1024_points()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        var table = new QueriesNative.TableWater();
        table.Base.Base.Header = new ServiceHeader { Size = (uint)sizeof(QueriesNative.TableWater), Version = QueriesNative.Version };
        table.Water = &Water;
        var previous = Backend.Current;
        try
        {
            Backend.Current = new WaterBackend(previous, (nint)(&table));
            QueriesNative.Forget();
            kiln.Run(() =>
            {
                Capabilities.Report(QueriesCaps.Water, CapabilityState.Available);
                Assert.Equal(32, Queries.WaterDepth(A, 32).Depth);
                var area = Queries.WaterArea(A, 16, 1, 32);
                Assert.True(area.Ok);
                Assert.Equal(1089, area.Points);
                Assert.Equal(area.Points, area.Samples.Count);
                Assert.Equal(32, area.Samples[^1].Depth);
            });
        }
        finally { Backend.Current = previous; QueriesNative.Forget(); }
    }

    [Fact]
    public void The_mirror_is_the_headers_records()
    {
        Assert.Equal(40, sizeof(QueriesNative.WaterRequest));
        Assert.Equal(48, sizeof(QueriesNative.WaterResult));
        Assert.Equal(80, sizeof(QueriesNative.TableWater));
    }

    [Fact]
    public void Without_the_water_member_the_numbers_are_checked_and_then_the_row_names_itself()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        Assert.False(kiln.Run(() => Queries.WaterAvailable));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterAt(new WorldPosition(double.NaN, 0, 0))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterAt(new WorldPosition(0, 3e9, 0))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterDepth(A, -1)));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterDepth(A, 3e9)));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 10, 0)));
        // grids whose point count overflows a long: 2^32 a side (its square wraps to 0), and more than a long holds
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 1 - Math.Pow(2, -32), Math.Pow(2, -31))));
        Assert.Throws<ArgumentException>(() => kiln.Run(() => Queries.WaterArea(A, 1, 1e-19)));
        Assert.Equal("queries.water", Assert.Throws<KilnUnavailableException>(() => kiln.Run(() => Queries.WaterAt(A))).Capability);
        Assert.Equal("queries.water", Assert.Throws<KilnUnavailableException>(() => kiln.Run(() => Queries.WaterArea(A, 4, 2))).Capability);
    }
}
