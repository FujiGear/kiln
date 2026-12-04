// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

// Since 0.2.0-dev.32.18 BuildSurface.FromCells makes Build.Surface's result from cells read earlier (the box and a
// one-cell shell), on any thread. Fails on the code before it: FromCells did not exist.
[Collection(nameof(BuildGuardTests))]
public sealed class SurfaceFromCellsTests
{
    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness();
        kiln.Capabilities.Override("build.read", true);
        kiln.Step(2);
        FakeBuildTable.Reset();
        return kiln;
    }

    private static CellBox Shell(CellBox box) => new(box.X - 1, box.Y - 1, box.Z - 1, box.SizeX + 2, box.SizeY + 2, box.SizeZ + 2);

    private static void AssertSame(BuildSurface expected, BuildSurface actual)
    {
        Assert.Equal(expected.Box, actual.Box);
        Assert.Equal(expected.TotalFaces, actual.TotalFaces);
        Assert.Equal(expected.Thinned, actual.Thinned);
        Assert.Equal(expected.Faces, actual.Faces);
        Assert.Equal(expected.DisplayName, actual.DisplayName);
        Assert.Equal(expected.Pages(200).SelectMany(p => p), actual.Pages(200).SelectMany(p => p));
    }

    [Fact]
    public async Task From_cells_equals_Build_Surface_for_the_same_world_on_a_worker_thread()
    {
        using var kiln = Start();
        var box = new CellBox(60, 97, 70, 5, 6, 7);  // straddles the fake ground at y = 100
        var shell = Shell(box);
        var random = new Random(32_18);
        var world = new Voxel[shell.Count];
        for (var i = 0; i < world.Length; i++)
            world[i] = random.Next(5) switch
            {
                0 => default,
                1 => Voxel.Of((byte)random.Next(1, 4), 0),           // zero-fill terrain reads as air
                2 => Voxel.Of((byte)random.Next(1, 4), (byte)random.Next(1, 256)),
                3 => Voxel.Of((byte)random.Next(128, 131), 0),       // zero-paint building block
                _ => Voxel.Of(2),
            };
        kiln.Run(() => Build.Write(shell, world, new() { Journal = false }));
        var cells = kiln.Run(() => Build.Read(shell));
        BuildSurfaceMask[] masks =
        [
            new(), new() { Classes = BuildSurfaceClasses.All }, new() { Classes = BuildSurfaceClasses.Air },
            new() { Classes = BuildSurfaceClasses.Air, SurfaceOnly = true }, new() { Classes = BuildSurfaceClasses.Building },
            new() { Materials = [2, 129], SurfaceOnly = true },
        ];
        foreach (var mask in masks)
        foreach (var budget in new[] { 50_000, 7, 0 })
        {
            var expected = kiln.Run(() => Build.Surface(box, mask, budget));
            Assert.NotEqual(0, expected.TotalFaces);
            var (actual, onTick) = await Task.Run(() => (BuildSurface.FromCells(box, cells, mask, budget), Game.IsTickThread));
            Assert.False(onTick);  // made on a worker thread, off the tick
            AssertSame(expected, actual);
        }
    }

    [Fact]
    public void The_shells_edges_and_corners_are_never_looked_at()
    {
        using var kiln = Start();
        var box = new CellBox(64, 99, 64, 3, 3, 3);
        var shell = Shell(box);
        var cells = kiln.Run(() => Build.Read(shell));
        var expected = BuildSurface.FromCells(box, cells, new() { Classes = BuildSurfaceClasses.All });
        Assert.Equal(kiln.Run(() => Build.Surface(box, new() { Classes = BuildSurfaceClasses.All })).Faces, expected.Faces);
        // every shell cell outside the box and its six face slabs (two or three coordinates on the shell's rim)
        var changed = 0;
        for (var z = 0; z < shell.SizeZ; z++)
        for (var y = 0; y < shell.SizeY; y++)
        for (var x = 0; x < shell.SizeX; x++)
        {
            var rim = (x == 0 || x == shell.SizeX - 1 ? 1 : 0) + (y == 0 || y == shell.SizeY - 1 ? 1 : 0) + (z == 0 || z == shell.SizeZ - 1 ? 1 : 0);
            if (rim < 2) continue;
            var i = shell.Index(x, y, z);
            cells[i] = cells[i].IsAir ? Voxel.Of(143) : Voxel.Air;
            changed++;
        }
        Assert.Equal(12 * 3 + 8, changed);
        AssertSame(expected, BuildSurface.FromCells(box, cells, new() { Classes = BuildSurfaceClasses.All }));
    }

    [Fact]
    public void Bad_arguments_have_the_same_refusals_as_Build_Surface_and_a_wrong_cell_count_is_refused()
    {
        using var kiln = Start();
        var box = new CellBox(64, 104, 64, 2, 1, 1);
        var cells = new Voxel[Shell(box).Count];
        Assert.Throws<ArgumentException>(() => BuildSurface.FromCells(box, cells.AsSpan(1), new()));
        Assert.Throws<ArgumentException>(() => BuildSurface.FromCells(box, new Voxel[box.Count], new()));
        Assert.Throws<ArgumentException>(() => BuildSurface.FromCells(default, cells, new()));
        Assert.Throws<ArgumentNullException>(() => BuildSurface.FromCells(box, cells, null!));
        Assert.Throws<ArgumentOutOfRangeException>(() => BuildSurface.FromCells(box, cells, new(), -1));
        Assert.Throws<ArgumentOutOfRangeException>(() => BuildSurface.FromCells(box, cells, new() { Classes = (BuildSurfaceClasses)8 }));
        Assert.Throws<ArgumentException>(() => BuildSurface.FromCells(box with { X = int.MinValue }, cells, new()));
        Assert.Throws<ArgumentException>(() => BuildSurface.FromCells(new CellBox(0, 0, 0, 4097, 1, 1), new Voxel[4099 * 9], new()));
        // all air: no face, one header page, as Build.Surface
        var empty = BuildSurface.FromCells(box, cells, new());
        Assert.Equal(0, empty.TotalFaces);
        Assert.Single(empty.Pages());
    }
}
