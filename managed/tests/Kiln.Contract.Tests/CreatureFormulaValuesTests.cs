// SPDX-License-Identifier: MIT
// Creatures.FormulaValues (since 0.2.0-dev.32.17; Kiln.Admin's creature_stats): the two numbers of the game's creature
// formulas that kiln.creatures read from the running exe (sigdb creatures.stats), through the service's status, on a fake
// kiln.creatures table. Nothing read is null, never a number of Kiln's. The status' layout is the header's
// (native/core/abi/services/kiln_creatures.h KilnCreaturesStatus).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed unsafe class CreatureFormulaValuesTests : FakeTableTest
{
    private static float _growth, _points;
    private static int _rc;
    private static uint _serviceBytes;  // how much of the status the fake service knows (an older one knows less)

    public CreatureFormulaValuesTests()
    {
        _growth = 0.25f;
        _points = 7.5f;
        _rc = CreaturesNative.Ok;
        _serviceBytes = (uint)sizeof(CreaturesNative.Status);
        var t = Alloc<CreaturesNative.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(CreaturesNative.Table), Version = 1 };
        t->GetStatus = &FakeStatus;
        Swap(typeof(CreaturesNative), "_t", Box(t));
    }

    // as kiln.creatures' t_status: its own struct, copied up to the caller's size
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeStatus(CreaturesNative.Status* status)
    {
        if (_rc != CreaturesNative.Ok) return _rc;
        var s = new CreaturesNative.Status { Size = (uint)sizeof(CreaturesNative.Status), Slots = 1, HealthGrowthPerLevel = _growth, AttributePointsPerLevel = _points };
        var keep = status->Size;
        Buffer.MemoryCopy(&s, status, keep, Math.Min(keep, _serviceBytes));
        status->Size = keep;
        return CreaturesNative.Ok;
    }

    [Fact]
    public void The_status_has_the_headers_layout()
    {
        Assert.Equal(104, sizeof(CreaturesNative.Status));
        Assert.Equal(96, (int)Marshal.OffsetOf<CreaturesNative.Status>(nameof(CreaturesNative.Status.HealthGrowthPerLevel)));
        Assert.Equal(100, (int)Marshal.OffsetOf<CreaturesNative.Status>(nameof(CreaturesNative.Status.AttributePointsPerLevel)));
    }

    [Fact]
    public void The_values_are_the_ones_the_service_read()
    {
        Assert.Equal((0.25f, 7.5f), Creatures.FormulaValues);
        Assert.True(Creatures.Status!.Slots);
    }

    [Fact]
    public void Nothing_read_is_null()
    {
        _growth = 0;
        Assert.Null(Creatures.FormulaValues);
        _growth = 0.25f;
        _points = 0;
        Assert.Null(Creatures.FormulaValues);
        _points = float.NaN;
        Assert.Null(Creatures.FormulaValues);
    }

    [Fact]
    public void An_older_service_or_none_is_null()
    {
        _serviceBytes = 96;  // a kiln.creatures before 0.2.0-dev.32.17 knows the status up to copy_reads
        Assert.Null(Creatures.FormulaValues);
        _serviceBytes = (uint)sizeof(CreaturesNative.Status);
        _rc = CreaturesNative.Unavailable;
        Assert.Null(Creatures.FormulaValues);
        Swap(typeof(CreaturesNative), "_t", Box<CreaturesNative.Table>(null));
        Assert.Null(Creatures.FormulaValues);
    }
}
