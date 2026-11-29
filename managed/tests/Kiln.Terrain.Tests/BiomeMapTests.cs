// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Terrain.Tests;

/// <summary>Biomes.At (since mod API 0.2.30) on a biome map of the game's shape (keen::BiomeMapResource: origin, size,
/// metres per cell, a BlobArray of one byte per cell), without a game.</summary>
public sealed class BiomeMapTests
{
    // a 4 x 3 map at origin (-16, 8), 8 m cells; row r, column c holds (r * 4 + c) % 9
    private static byte[] Map(int originX = -16, int originZ = 8, uint w = 4, uint h = 3, float scale = 8, int? count = null, int pad = 4)
    {
        var cells = (int)(w * h);
        var b = new byte[BiomeMap.HeaderSize + pad + cells];
        BitConverter.GetBytes(originX).CopyTo(b, 0);
        BitConverter.GetBytes(originZ).CopyTo(b, 4);
        BitConverter.GetBytes(w).CopyTo(b, 8);
        BitConverter.GetBytes(h).CopyTo(b, 12);
        BitConverter.GetBytes(scale).CopyTo(b, 16);
        BitConverter.GetBytes(BiomeMap.HeaderSize + pad - 20).CopyTo(b, 20);  // relative to the field
        BitConverter.GetBytes((uint)(count ?? cells)).CopyTo(b, 24);
        for (var i = 0; i < cells; i++) b[BiomeMap.HeaderSize + pad + i] = (byte)(i % 9);
        return b;
    }

    [Fact]
    public void ACellIsFoundByXAndZFromTheOrigin()
    {
        Assert.True(BiomeMap.Parse(Map(), out var m, out var problem), problem);
        Assert.Equal((4, 3, 8f), (m.Width, m.Height, m.Scale));
        Assert.Equal(Biome.Default, m.At(-16, 8));                 // row 0, column 0
        Assert.Equal(Biome.Default, m.At(-8.5, 15.9));             // still row 0, column 0 (column 0 ends at -8)
        Assert.Equal(Biome.Grassland, m.At(-8, 8));                // row 0, column 1
        Assert.Equal((Biome)3, m.At(15.99, 8));                    // row 0, column 3
        Assert.Equal((Biome)4, m.At(-16, 16));                     // row 1, column 0
        Assert.Equal((Biome)(11 % 9), m.At(15, 31.9));             // row 2, column 3
        Assert.Null(m.At(-16.01, 8));
        Assert.Null(m.At(16, 8));
        Assert.Null(m.At(0, 32));
        Assert.Null(m.At(double.NaN, 8));
    }

    [Theory]
    [InlineData(0u, 3u, 8f, null)]
    [InlineData(4u, 3u, 0f, null)]
    [InlineData(4u, 3u, 8f, 11)]
    public void AMapOfAnotherShapeIsRefused(uint w, uint h, float scale, int? count)
    {
        Assert.False(BiomeMap.Parse(Map(w: w, h: h, scale: scale, count: count), out _, out var problem));
        Assert.NotEmpty(problem);
        Assert.False(BiomeMap.Parse(new byte[10], out _, out _));
        var cut = Map();
        Assert.False(BiomeMap.Parse(cut.AsSpan(0, cut.Length - 1), out _, out _));
    }

    [Fact]
    public void TheApiReadsTheMapOnceAndSaysWhenItCannot()
    {
        var reads = 0;
        var old = Biomes.Read;
        try
        {
            Biomes.Forget();
            Biomes.Read = () => { reads++; return Map(); };
            Assert.Equal((Biome)5, Biomes.At(new WorldPosition(-8, 100, 16)));  // row 1, column 1; height does not matter
            Assert.True(Biomes.Available);
            Assert.Equal((-16d, 8d, 4, 3, 8d), Biomes.Extent);
            Assert.Equal(1, reads);
            Biomes.Forget();
            Biomes.Read = () => null;
            var x = Assert.Throws<KilnUnavailableException>(() => Biomes.At(new WorldPosition(0, 0, 0)));
            Assert.Equal(Biomes.Capability, x.Capability);
            Assert.False(Biomes.Available);
        }
        finally
        {
            Biomes.Read = old;
            Biomes.Forget();
        }
    }
}
