// SPDX-License-Identifier: MIT
using System.IO.Compression;
using System.Text;
using Kiln;
using Xunit;

namespace TerrainTests;

public sealed class SchematicLimitsTests
{
    [Fact]
    public void More_than_four_million_cells_round_trip_in_version_one()
    {
        var cells = new Voxel[(1 << 22) + 1];
        cells[^1] = Voxel.Of(7);
        var schematic = new Schematic(cells.Length, 1, 1, cells);
        var loaded = Schematic.FromBytes(schematic.ToBytes());
        Assert.Equal(cells.Length, loaded.Count);
        Assert.Equal(cells[^1], loaded[cells.Length - 1, 0, 0]);
        Assert.Equal(schematic.Hash, loaded.Hash);
    }

    [Fact]
    public void Header_and_packed_lengths_are_limited_by_arrays_not_sixty_four_megabytes()
    {
        var schematic = new Schematic(1, 1, 1, [Voxel.Of(3)]) { Description = new string('x', 64 << 20) };
        Assert.Equal(schematic.Description, Schematic.FromBytes(schematic.ToBytes()).Description);
        // Deflate permits trailing padding within the packed field. The v1 u32 length can represent it.
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var header = Encoding.UTF8.GetBytes("{\"size\":[1,1,1]}");
        writer.Write("KSCHEM\r\n"u8);
        writer.Write(1u);
        writer.Write((uint)header.Length);
        writer.Write(header);
        writer.Write((64u << 20) + 1);
        using (var packed = new DeflateStream(stream, CompressionLevel.Fastest, true)) packed.Write(new byte[2]);
        stream.SetLength(8 + 4 + 4 + header.Length + 4 + (64 << 20) + 1);
        stream.Position = 0;
        Assert.Equal(1, Schematic.Read(stream).Count);
    }

    [Theory]
    [InlineData(0, 1, 1)]
    [InlineData(int.MaxValue, int.MaxValue, int.MaxValue)]
    [InlineData(int.MaxValue, 1, 1)]
    public void Invalid_or_unrepresentable_dimensions_are_refused_without_overflow(int x, int y, int z)
    {
        Assert.Throws<ArgumentException>(() => new Schematic(x, y, z, []));
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var header = Encoding.UTF8.GetBytes($"{{\"size\":[{x},{y},{z}]}}");
        writer.Write("KSCHEM\r\n"u8);
        writer.Write(1u);
        writer.Write((uint)header.Length);
        writer.Write(header);
        stream.Position = 0;
        Assert.Throws<InvalidDataException>(() => Schematic.Read(stream));
    }
}
