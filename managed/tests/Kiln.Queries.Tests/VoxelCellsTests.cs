// SPDX-License-Identifier: MIT
// Real function-table calls through Services.Get, not CellOverride: pin the kiln.build prefix and missing/older cases.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace QueriesTests;

public sealed unsafe class VoxelCellsTests
{
    [StructLayout(LayoutKind.Sequential)]
    private struct BuildHead
    {
        public uint Size, Version;
        public nint Status;
        public delegate* unmanaged[Cdecl]<Grid*, int> GetGrid;
    }

    // kiln_build.h's KilnBuildGrid (Kiln ABI, not an engine layout).
    [StructLayout(LayoutKind.Sequential)]
    private struct Grid
    {
        public uint Size, Level;
        public double CellSize;
        public double OriginX, OriginY, OriginZ;
        public fixed int CellsMin[3], CellsMax[3];
        public fixed uint TileCells[2], Tiles[2];
        public uint Block, Reserved;
    }

    private sealed class BuildBackend(IKilnBackend inner, nint table) : IKilnBackend
    {
        public nint Table = table;
        public string Version => inner.Version;
        public bool IsTickThread => inner.IsTickThread;
        public bool HasFeature(string name) => inner.HasFeature(name);
        public void Log(ulong owner, LogLevel level, string text) => inner.Log(owner, level, text);
        public nint Service(string name, uint minVersion) => name == "kiln.build" ? Table : inner.Service(name, minVersion);
    }

    private static int _calls;
    private static double _cell;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GetGrid(Grid* grid)
    {
        _calls++;
        if (grid == null || grid->Size != sizeof(Grid)) return 1;
        grid->CellSize = _cell;
        return 0;
    }

    private static void WithTable(uint bytes, uint version, double cell, bool function, Action<BuildBackend> check)
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        var head = new BuildHead { Size = bytes, Version = version, GetGrid = function ? &GetGrid : null };
        var backend = new BuildBackend(Backend.Current, (nint)(&head));
        var previous = Backend.Current;
        (_calls, _cell) = (0, cell);
        try
        {
            Backend.Current = backend;
            kiln.Run(() =>
            {
                Capabilities.Report("kiln.build", CapabilityState.Available);
                check(backend);
            });
        }
        finally
        {
            Backend.Current = previous;
            kiln.Run(() => Capabilities.Report("kiln.build", CapabilityState.Unavailable, CapabilityReason.Offline, "the kit has no build service"));
        }
    }

    [Fact]
    public void The_mirrors_match_the_build_header_prefix_and_grid_record()
    {
        var flags = System.Reflection.BindingFlags.NonPublic;
        var table = typeof(VoxelCells).GetNestedType("Table", flags)!;
        var grid = typeof(VoxelCells).GetNestedType("Grid", flags)!;
        Assert.Equal(24, sizeof(BuildHead));
        Assert.Equal(88, sizeof(Grid));
        Assert.Equal(sizeof(BuildHead), Marshal.SizeOf(table));
        Assert.Equal(sizeof(Grid), Marshal.SizeOf(grid));
        Assert.Equal(16, Marshal.OffsetOf(table, "GetGrid").ToInt32());
        Assert.Equal(8, Marshal.OffsetOf(grid, "CellSize").ToInt32());
    }

    [Theory]
    [InlineData(8u, 1u, true)]
    [InlineData(16u, 1u, true)]
    [InlineData(24u, 0u, true)]
    [InlineData(24u, 1u, false)]
    public void An_older_short_or_missing_grid_member_is_not_called(uint bytes, uint version, bool function)
    {
        WithTable(bytes, version, 0.5, function, _ =>
        {
            Assert.Null(VoxelCells.Size());
            Assert.Equal(0, _calls);
        });
    }

    [Theory]
    [InlineData(0.5)]
    [InlineData(0.25)]
    public void A_current_table_supplies_the_cell_without_a_compiled_game_value(double cell)
    {
        WithTable(24, 1, cell, true, _ =>
        {
            Assert.Equal(cell, VoxelCells.Size());
            Assert.Equal(1, _calls);
        });
    }

    [Fact]
    public void Removing_a_previously_read_build_table_does_not_reuse_its_cell()
    {
        WithTable(24, 1, 0.5, true, backend =>
        {
            Assert.Equal(0.5, VoxelCells.Size());
            backend.Table = 0;
            Assert.Null(VoxelCells.Size());
        });
    }
}
