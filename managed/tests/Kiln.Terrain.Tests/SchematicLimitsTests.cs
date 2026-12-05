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
    public void Header_and_packed_lengths_can_exceed_sixty_four_megabytes()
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

    private sealed class Pipe(byte[] data) : MemoryStream(data)
    {
        public override bool CanSeek => false;
    }

    private static void WritePrefix(Stream stream, int cells, uint packedLength)
    {
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var header = Encoding.UTF8.GetBytes($"{{\"size\":[{cells},1,1]}}");
        writer.Write("KSCHEM\r\n"u8);
        writer.Write(1u);
        writer.Write((uint)header.Length);
        writer.Write(header);
        writer.Write(packedLength);
    }

    [Fact]
    public void Packed_fields_follow_the_v1_unsigned_length_and_stop_before_the_next_record()
    {
        // Sparse padding: this exercises a real u32 field without allocating or writing gigabytes.
        using var file = new FileStream(Path.GetRandomFileName(), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None, 4096, FileOptions.DeleteOnClose);
        WritePrefix(file, 1, uint.MaxValue);
        var end = file.Position + uint.MaxValue;
        using (var z = new DeflateStream(file, CompressionLevel.Fastest, true)) z.Write(new byte[2]);
        file.Position = end;
        file.WriteByte(42);
        file.Position = 0;
        Assert.Equal(1, Schematic.Read(file).Count);
        Assert.Equal(42, file.ReadByte());
    }

    private sealed class WritePipe : MemoryStream { public override bool CanSeek => false; }

    [Fact]
    public void Writing_to_a_pipe_keeps_the_same_v1_bytes_as_a_seekable_stream()
    {
        var schematic = new Schematic(2, 1, 1, [Voxel.Of(1), Voxel.Of(2)]);
        using var pipe = new WritePipe();
        schematic.Write(pipe);
        Assert.Equal(schematic.ToBytes(), pipe.ToArray());
        using var input = new Pipe(pipe.ToArray());
        Assert.Equal(schematic.Hash, Schematic.Read(input).Hash);
    }

    [Fact]
    public void A_pipe_cannot_end_in_the_middle_of_the_advertised_packed_field()
    {
        using var buffer = new MemoryStream();
        WritePrefix(buffer, 1, 1024);
        using (var z = new DeflateStream(buffer, CompressionLevel.Fastest, true)) z.Write(new byte[2]);
        using var pipe = new Pipe(buffer.ToArray());
        Assert.Throws<InvalidDataException>(() => Schematic.Read(pipe));
    }

    [Fact]
    public void A_short_cell_field_does_not_allocate_the_entire_declared_grid()
    {
        using var buffer = new MemoryStream();
        WritePrefix(buffer, 10_000_000, 0);
        buffer.Position = 0;
        var before = GC.GetAllocatedBytesForCurrentThread();
        Assert.Throws<InvalidDataException>(() => Schematic.Read(buffer));
        Assert.InRange(GC.GetAllocatedBytesForCurrentThread() - before, 0, 3_000_000);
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
