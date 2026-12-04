// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class SurfaceTests
{
    private static readonly CellBox Box = new(64, 104, 64, 2, 1, 1);

    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness();
        kiln.Capabilities.Override("build.read", true);
        kiln.Step(2);
        FakeBuildTable.Reset();
        return kiln;
    }

    private static void Put(CellPos cell, Voxel value) =>
        Build.Write(new(cell.X, cell.Y, cell.Z, 1, 1, 1), [value], new() { Journal = false });

    [Fact]
    public void Adjacent_solids_have_ten_exact_faces_and_no_internal_face()
    {
        using var kiln = Start();
        var surface = kiln.Run(() =>
        {
            Put(Box.Min, Voxel.Of(7));
            Put(Box.Min + new CellPos(1, 0, 0), Voxel.Of(143, 0)); // zero paint is still a block
            return Build.Surface(Box, new());
        });
        var expected = Enum.GetValues<BuildFaceDirection>()
            .Where(d => d != BuildFaceDirection.PositiveX).Select(d => new BuildSurfaceFace(Box.Min, d, 7, BuildBlockKind.Terrain))
            .Concat(Enum.GetValues<BuildFaceDirection>().Where(d => d != BuildFaceDirection.NegativeX)
                .Select(d => new BuildSurfaceFace(Box.Min + new CellPos(1, 0, 0), d, 143, BuildBlockKind.Building)));
        Assert.Equal(expected, surface.Faces);
        Assert.Equal(10, surface.TotalFaces);
        Assert.False(surface.Thinned);
        Assert.False(string.IsNullOrEmpty(surface.DisplayName));
        Assert.Equal(2, FakeBuildTable.Commits); // fixtures only; the preview never wrote
    }

    [Fact]
    public void Material_filter_does_not_expose_faces_against_unselected_solid_or_outside_the_box()
    {
        using var kiln = Start();
        var surface = kiln.Run(() =>
        {
            Put(Box.Min, Voxel.Of(7));
            Put(Box.Min + new CellPos(1, 0, 0), Voxel.Of(143));
            Put(Box.Min - new CellPos(1, 0, 0), Voxel.Of(8)); // halo occluder
            return Build.Surface(Box, new() { Materials = [7], SurfaceOnly = true });
        });
        Assert.Equal(new[] { BuildFaceDirection.NegativeY, BuildFaceDirection.PositiveY,
            BuildFaceDirection.NegativeZ, BuildFaceDirection.PositiveZ }, surface.Faces.Select(f => f.Direction));
        Assert.All(surface.Faces, f => Assert.Equal(Box.Min, f.Cell));
    }

    [Fact]
    public void Air_mask_returns_only_faces_toward_occupied_neighbors_and_fill_zero_is_air()
    {
        using var kiln = Start();
        var surface = kiln.Run(() =>
        {
            Put(Box.Min, Voxel.Of(7, 0)); // terrain paint left in air
            Put(Box.Min + new CellPos(1, 0, 0), Voxel.Of(143, 0));
            return Build.Surface(Box, new() { Classes = BuildSurfaceClasses.Air });
        });
        Assert.Equal(new[] { new BuildSurfaceFace(Box.Min, BuildFaceDirection.PositiveX, 7, BuildBlockKind.Air) }, surface.Faces);
        Assert.Empty(kiln.Run(() => Build.Surface(Box, new() { Classes = BuildSurfaceClasses.Terrain })).Faces);
        Assert.Equal(surface.Faces, kiln.Run(() => Build.Surface(Box, new() { Classes = BuildSurfaceClasses.Air, SurfaceOnly = true })).Faces);
        kiln.Run(() =>
        {
            Put(Box.Min - new CellPos(1, 0, 0), Voxel.Of(7));
            Put(Box.Min + new CellPos(0, -1, 0), Voxel.Of(7));
            Put(Box.Min + new CellPos(0, 1, 0), Voxel.Of(7));
            Put(Box.Min + new CellPos(0, 0, -1), Voxel.Of(7));
            Put(Box.Min + new CellPos(0, 0, 1), Voxel.Of(7));
            Assert.Empty(Build.Surface(Box, new() { Classes = BuildSurfaceClasses.Air, SurfaceOnly = true }).Faces);
        });
    }

    [Fact]
    public void Budget_is_exact_and_deterministically_samples_across_the_surface()
    {
        using var kiln = Start();
        kiln.Run(() => Put(Box.Min, Voxel.Of(7)));
        var all = kiln.Run(() => Build.Surface(Box, new()));
        var small = kiln.Run(() => Build.Surface(Box, new(), 3));
        Assert.Equal(6, small.TotalFaces);
        Assert.True(small.Thinned);
        Assert.Equal(new[] { all.Faces[0], all.Faces[2], all.Faces[4] }, small.Faces);
        var none = kiln.Run(() => Build.Surface(Box, new(), 0));
        Assert.True(none.Thinned);
        Assert.Empty(none.Faces);
        Assert.Equal(6, none.TotalFaces);
    }

    [Fact]
    public void Compact_pages_roundtrip_with_exact_counts_offsets_and_payload_limits()
    {
        using var kiln = Start();
        kiln.Run(() => Put(Box.Min, Voxel.Of(143, 0)));
        var surface = kiln.Run(() => Build.Surface(Box, new(), 5));
        var encoded = surface.Pages(60).ToArray(); // 48 byte header + two 6 byte faces
        Assert.Equal(3, encoded.Length);
        var pages = encoded.Select(bytes => BuildSurfacePage.Decode(bytes)).ToArray();
        Assert.All(encoded, bytes => Assert.InRange(bytes.Length, 48, 60));
        Assert.Equal(new[] { 0, 2, 4 }, pages.Select(p => p.Offset));
        Assert.All(pages, p =>
        {
            Assert.Equal(Box, p.Box);
            Assert.Equal(6, p.TotalFaces);
            Assert.Equal(5, p.RetainedFaces);
            Assert.True(p.Thinned);
            Assert.False(string.IsNullOrEmpty(p.DisplayName));
        });
        Assert.Equal(surface.Faces, pages.SelectMany(p => p.Faces));
        Assert.Single(kiln.Run(() => Build.Surface(Box, new() { Materials = [99] })).Pages(60));
        Assert.Throws<ArgumentOutOfRangeException>(() => surface.Pages(53).ToArray());
        Assert.Throws<ArgumentException>(() => BuildSurfacePage.Decode(encoded[0].AsSpan(1)));
        var corrupt = (byte[])encoded[0].Clone();
        corrupt[48 + 4] = 255;
        Assert.Throws<ArgumentException>(() => BuildSurfacePage.Decode(corrupt));
    }

    [Fact]
    public void Large_checkerboard_is_capped_and_each_page_fits_even_the_minimum_channel_limit()
    {
        using var kiln = Start();
        var box = Box with { SizeX = 32, SizeY = 32, SizeZ = 32 };
        var cells = new Voxel[box.Count];
        for (var z = 0; z < box.SizeZ; z++)
        for (var y = 0; y < box.SizeY; y++)
        for (var x = 0; x < box.SizeX; x++)
            if ((x + y + z) % 2 == 0) cells[box.Index(x, y, z)] = Voxel.Of(143, 0);
        var surface = kiln.Run(() =>
        {
            Build.Write(box, cells, new() { Journal = false });
            return Build.Surface(box, new());
        });
        Assert.Equal(98_304, surface.TotalFaces);
        Assert.Equal(50_000, surface.Faces.Count);
        Assert.True(surface.Thinned);
        var pages = surface.Pages(1000).ToArray(); // leave 24 bytes of a 1 KiB channel for the mod's envelope
        Assert.All(pages, p => Assert.InRange(p.Length, 48, 1000));
        Assert.Equal(surface.Faces, pages.SelectMany(p => BuildSurfacePage.Decode(p).Faces));
    }

    [Fact]
    public async Task Missing_tiles_never_become_air_and_async_wait_uses_the_existing_loader()
    {
        using var kiln = Start();
        FakeBuildTable.Loaded = false;
        kiln.Run(() => Assert.Throws<BuildException>(() => Build.Surface(Box, new())));
        var pending = kiln.Run(() => Build.SurfaceAsync(Box, new(), timeout: TimeSpan.FromSeconds(5)));
        Assert.False(pending.IsCompleted);
        FakeBuildTable.Loaded = true;
        kiln.Step(2);
        Assert.Empty((await pending.WaitAsync(TimeSpan.FromSeconds(10))).Faces);
        FakeBuildTable.Loaded = false;
        await Assert.ThrowsAsync<BuildException>(() => kiln.Run(() => Build.SurfaceAsync(Box, new(), timeout: TimeSpan.FromSeconds(-1))));
        Assert.Equal(0, FakeBuildTable.Commits);
    }

    // 32.18: SurfaceAsync added its timeout to the clock itself. TimeSpan.MaxValue threw ArgumentOutOfRangeException (a
    // faulted task at once) and Timeout.InfiniteTimeSpan had already run out (BuildException at once), so on the old code
    // pending is already complete and Assert.False fails for both. Both wait until the tiles are there now, as Build.Load
    // does.
    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public async Task Async_takes_any_timeout_and_an_infinite_one_waits_without_an_end(bool infinite)
    {
        using var kiln = Start();
        var wait = infinite ? Timeout.InfiniteTimeSpan : TimeSpan.MaxValue;
        FakeBuildTable.Loaded = false;
        var pending = kiln.Run(() => Build.SurfaceAsync(Box, new(), timeout: wait));
        kiln.Step(3);
        Assert.False(pending.IsCompleted);
        FakeBuildTable.Loaded = true;
        kiln.StepUntil(() => pending.IsCompleted, 20);
        Assert.Empty((await pending).Faces);
        Assert.Equal(0, FakeBuildTable.Commits);
    }

    [Fact]
    public void Invalid_arguments_and_unavailable_read_have_explicit_refusals()
    {
        using var kiln = Start();
        kiln.Run(() =>
        {
            Assert.True(Build.SurfaceAvailable);
            Assert.True(Capabilities.Is("build.surface"));
            Assert.Throws<ArgumentException>(() => Build.Surface(default, new()));
            Assert.Throws<ArgumentNullException>(() => Build.Surface(Box, null!));
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.Surface(Box, new(), -1));
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.Surface(Box, new() { Classes = (BuildSurfaceClasses)8 }));
            Assert.Throws<ArgumentException>(() => Build.Surface(Box with { X = int.MaxValue }, new()));
        });
        kiln.Capabilities.Override("build.read", false, "read held for test");
        kiln.Run(() =>
        {
            Assert.False(Build.SurfaceAvailable);
            Assert.Throws<KilnUnavailableException>(() => Build.Surface(Box, new()));
        });
        Assert.Equal(0, FakeBuildTable.Commits);
    }
}

[Collection(nameof(BuildGuardTests))]
public sealed class SurfaceReviewTests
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

    private static BuildBlockKind KindOf(Voxel v) => v.IsBuilding ? BuildBlockKind.Building :
        v.Material != 0 && !v.IsAir ? BuildBlockKind.Terrain : BuildBlockKind.Air;

    [Fact]
    public void Non_cubic_box_faces_match_a_brute_force_scan_including_every_neighbour_slab()
    {
        using var kiln = Start();
        var box = new CellBox(60, 98, 70, 3, 4, 5);                    // straddles the fake ground at y = 100
        var halo = new CellBox(box.X - 1, box.Y - 1, box.Z - 1, box.SizeX + 2, box.SizeY + 2, box.SizeZ + 2);
        var random = new Random(32_16);
        var world = new Voxel[halo.Count];
        for (var i = 0; i < world.Length; i++)
            world[i] = random.Next(5) switch
            {
                0 => default,
                1 => Voxel.Of((byte)random.Next(1, 4), 0),           // zero-fill terrain reads as air
                2 => Voxel.Of((byte)random.Next(1, 4), (byte)random.Next(1, 256)),
                3 => Voxel.Of((byte)random.Next(128, 131), 0),       // zero-paint building block
                _ => Voxel.Of(2),
            };
        kiln.Run(() => Build.Write(halo, world, new() { Journal = false }));
        Voxel At(int x, int y, int z) => world[halo.Index(x - halo.X, y - halo.Y, z - halo.Z)];

        BuildSurfaceFace[] Expected(BuildSurfaceMask mask)
        {
            var faces = new List<BuildSurfaceFace>();
            for (var z = box.Z; z < box.Z + box.SizeZ; z++)
            for (var y = box.Y; y < box.Y + box.SizeY; y++)
            for (var x = box.X; x < box.X + box.SizeX; x++)
            {
                var cell = At(x, y, z);
                var kind = KindOf(cell);
                if ((mask.Classes & (BuildSurfaceClasses)(1 << (int)kind)) == 0) continue;
                if (mask.Materials.Count > 0 && !mask.Materials.Contains(cell.Material)) continue;
                Voxel[] around = [At(x - 1, y, z), At(x + 1, y, z), At(x, y - 1, z), At(x, y + 1, z), At(x, y, z - 1), At(x, y, z + 1)];
                if (mask.SurfaceOnly && kind == BuildBlockKind.Air && around.All(n => KindOf(n) != BuildBlockKind.Air)) continue;
                for (var d = 0; d < 6; d++)
                    if ((kind == BuildBlockKind.Air) != (KindOf(around[d]) == BuildBlockKind.Air))
                        faces.Add(new(new(x, y, z), (BuildFaceDirection)d, cell.Material, kind));
            }
            return faces.ToArray();
        }

        BuildSurfaceMask[] masks =
        [
            new(), new() { Classes = BuildSurfaceClasses.All }, new() { Classes = BuildSurfaceClasses.Air },
            new() { Classes = BuildSurfaceClasses.Air, SurfaceOnly = true }, new() { Classes = BuildSurfaceClasses.Building },
            new() { Materials = [2, 129], SurfaceOnly = true },
        ];
        foreach (var mask in masks)
        {
            var expected = Expected(mask);
            var surface = kiln.Run(() => Build.Surface(box, mask));
            Assert.NotEmpty(expected);
            Assert.Equal(expected, surface.Faces);
            Assert.Equal(expected.Length, surface.TotalFaces);
            Assert.Equal(expected, surface.Pages(200).SelectMany(p => BuildSurfacePage.Decode(p).Faces));
        }
        // every slab took part: faces toward each of the six outside neighbours exist for the default mask
        var outward = Expected(new()).Where(f =>
            (f.Direction == BuildFaceDirection.NegativeX && f.Cell.X == box.X) || (f.Direction == BuildFaceDirection.PositiveX && f.Cell.X == box.X + box.SizeX - 1) ||
            (f.Direction == BuildFaceDirection.NegativeY && f.Cell.Y == box.Y) || (f.Direction == BuildFaceDirection.PositiveY && f.Cell.Y == box.Y + box.SizeY - 1) ||
            (f.Direction == BuildFaceDirection.NegativeZ && f.Cell.Z == box.Z) || (f.Direction == BuildFaceDirection.PositiveZ && f.Cell.Z == box.Z + box.SizeZ - 1));
        Assert.Equal(6, outward.Select(f => f.Direction).Distinct().Count());
    }

    [Fact]
    public void Page_size_is_refused_when_called_not_when_enumerated()
    {
        using var kiln = Start();
        var surface = kiln.Run(() => Build.Surface(new CellBox(64, 104, 64, 1, 1, 1), new()));
        Assert.Throws<ArgumentOutOfRangeException>(() => surface.Pages(53));
    }

    [Fact]
    public void Mutated_pages_decode_or_throw_only_argument_exceptions()
    {
        using var kiln = Start();
        var box = new CellBox(64, 98, 64, 4, 4, 4);
        var page = kiln.Run(() => Build.Surface(box, new() { Classes = BuildSurfaceClasses.All })).Pages(400).First();
        var random = new Random(7);
        for (var i = 0; i < 5_000; i++)
        {
            var bytes = (byte[])page.Clone();
            for (var k = random.Next(1, 4); k > 0; k--) bytes[random.Next(bytes.Length)] = (byte)random.Next(256);
            var cut = random.Next(8) == 0 ? random.Next(bytes.Length) : bytes.Length;
            try { BuildSurfacePage.Decode(bytes.AsSpan(0, cut)); }
            catch (ArgumentException) { }
        }
    }
}
