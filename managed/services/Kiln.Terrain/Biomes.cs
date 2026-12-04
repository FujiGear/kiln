// SPDX-License-Identifier: MIT
// The biome of a place (since 0.2.0-dev.31.33, mod API 0.2.30; Living Legends' Sidekick lines): a read of the game's own
// biome map, keen::BiomeMapResource (type 0x6287e034, GUID 509feadb-4c60-425f-9c7c-deeefd9b6920, the same bytes on the
// server and the client): a 28-byte header (origin int2 +0, size uint2 +8, metres per cell u32 +0x10, a BlobArray of one
// keen::Biome byte per cell +0x14: its offset from the field, then the count) and the cells, row by row along Z, each
// row along X (docs/re/build.md "Baked base"; lab 0.2.0-dev.31.33: origin 0 0, 1280 x 1280, 8, offset 8, 1,638,400).
// Read once per game session through kiln.assets; nothing is hooked or written. terrain.biomes (editing) stays off.
namespace Kiln;

/// <summary>The game's biomes (<c>keen::Biome</c>), as its biome map names them. The regions players know take their
/// look from these; a region's own name is the map's label, not this. Since mod API 0.2.30.</summary>
// kiln-game-value: not a game value: stable Kiln ids; Biomes names each raw cell through keen::Biome on the running build.
public enum Biome : byte
{
    /// <summary>No biome painted (the game's Default).</summary>
    Default = 0,
    /// <summary>Grassland.</summary>
    Grassland = 1,
    /// <summary>Desert.</summary>
    Desert = 2,
    /// <summary>Wetland.</summary>
    Wetland = 3,
    /// <summary>Steppes.</summary>
    Steppes = 4,
    /// <summary>Deep forest.</summary>
    Deepforest = 5,
    /// <summary>Cold heights.</summary>
    ColdHeights = 6,
    /// <summary>Tall trees.</summary>
    TallTrees = 7,
    /// <summary>The ancient land.</summary>
    AncientLand = 8,
}

/// <summary>Which biome a place is in: a read of the game's biome map (1280 x 1280 cells of 8 m on this game build). Works
/// on a dedicated server, in a game that hosts and on a joined client alike (the map is the same game data everywhere).
/// Since mod API 0.2.30.</summary>
public static class Biomes
{
    /// <summary>The capability: the game's biome map was read on this build (kiln.assets reads resources).</summary>
    public const string Capability = "terrain.biome_map";

    internal static readonly Guid MapGuid = new("509feadb-4c60-425f-9c7c-deeefd9b6920");
    internal const uint MapType = 0x6287e034;

    private static readonly object Gate = new();
    private static BiomeMap? _map;
    private static string? _why;
    private static long _retryAt;
    private static readonly ReflectedEnum<Biome> Names = new("keen::Biome", sizeof(byte));

    // Test seam for parser-only fixtures; the production mapping is cached once per backend.
    internal static Func<byte, (Biome? Biome, string Why)> NameOf = Name;
    private static (Biome? Biome, string Why) Name(byte raw) =>
        Names.TryFrom(raw, out var biome, out var why) ? (biome, "") : (null, why);

    /// <summary>Test seam: the resource's bytes (null: not there).</summary>
    internal static Func<byte[]?> Read = static () => Assets.ReadResource(new AssetKey(MapGuid, MapType));

    /// <summary>The biome at <paramref name="position"/> (its X and Z; height does not matter), or null outside the map.
    /// The first call reads the game's map (about 1.6 MB, once per game session). Any thread.</summary>
    /// <exception cref="KilnUnavailableException"><c>terrain.biome_map</c> is off: kiln.assets cannot read the map here,
    /// or it is not the shape this version reads.</exception>
    [AnyThread]
    [RequiresCapability(Capability)]
    public static Biome? At(WorldPosition position)
    {
        var map = Map() ?? throw ServiceCaps.Unavailable(Capability, _why ?? "the game's biome map could not be read");
        if (map.RawAt(position.X, position.Z) is not { } raw) return null;
        var named = NameOf(raw);
        // One unnameable cell refuses this answer, not other cells or the resource's capability.
        return named.Biome ?? throw new KilnUnavailableException(Capability, named.Why);
    }

    /// <summary>True when <see cref="At"/> can answer here (the map is read, or can be). Any thread.</summary>
    [AnyThread]
    public static bool Available => Map() is not null;

    /// <summary>The map's extent: its first corner (X, Z), its cells across and down, and the metres per cell; null when
    /// it cannot be read. Any thread.</summary>
    [AnyThread]
    public static (double MinX, double MinZ, int Columns, int Rows, double CellSize)? Extent =>
        Map() is { } m ? (m.OriginX, m.OriginZ, m.Width, m.Height, m.Scale) : null;

    private static BiomeMap? Map()
    {
        lock (Gate)
        {
            if (_map is not null) return _map;
            var now = Environment.TickCount64;
            if (_why is not null && now < _retryAt) return null;
            _retryAt = now + 10_000;  // a failed read is tried again after 10 s, not at every call
            try
            {
                var bytes = Read();
                if (bytes is null) _why = "the game's biome map is not loaded here (no resource 509feadb… of keen::BiomeMapResource)";
                else if (BiomeMap.Parse(bytes, out var m, out var problem)) _map = m;
                else _why = "the game's biome map is not the shape this Kiln reads: " + problem;
            }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException or DllNotFoundException)
            {
                _why = "kiln.assets cannot read resources here: " + e.Message;
            }
            if (_map is not null)
            {
                _why = null;
                ServiceCaps.Report(Capability, CapabilityState.Available);
            }
            else ServiceCaps.Report(Capability, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, _why!);
            return _map;
        }
    }

    /// <summary>The row before the first call (Kiln.Terrain's rows): pending, the map is read then; after it, what it found.</summary>
    internal static void ReportRow()
    {
        lock (Gate)
        {
            if (_map is not null) ServiceCaps.Report(Capability, CapabilityState.Available);
            else if (_why is not null) ServiceCaps.Report(Capability, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, _why);
            else ServiceCaps.Report(Capability, CapabilityState.Pending, CapabilityReason.Session, "the game's biome map is read at the first Biomes call");
        }
    }

    /// <summary>Tests: forget the map read.</summary>
    internal static void Forget()
    {
        lock (Gate)
        {
            _map = null;
            _why = null;
            _retryAt = 0;
        }
    }
}

/// <summary>keen::BiomeMapResource as read: the header and the cells.</summary>
internal sealed class BiomeMap
{
    public const int HeaderSize = 28;
    public int OriginX, OriginZ, Width, Height;
    public uint Scale;
    public byte[] Cells = [];

    public static bool Parse(ReadOnlySpan<byte> b, out BiomeMap map, out string problem)
    {
        map = new BiomeMap();
        problem = "";
        if (b.Length < HeaderSize) return Fail("shorter than its 28-byte header", out problem);
        map.OriginX = BitConverter.ToInt32(b[0..]);
        map.OriginZ = BitConverter.ToInt32(b[4..]);
        var w = BitConverter.ToUInt32(b[8..]);
        var h = BitConverter.ToUInt32(b[12..]);
        map.Scale = BitConverter.ToUInt32(b[16..]);  // whole metres (a float here read 1.1e-44, which the game's FPU mode made 0)
        var rel = BitConverter.ToInt32(b[20..]);
        var count = BitConverter.ToUInt32(b[24..]);
        if (w == 0 || h == 0 || w > 16384 || h > 16384) return Fail($"a size of {w} x {h} cells", out problem);
        if (map.Scale is 0 or > 1024) return Fail($"{map.Scale} m per cell", out problem);
        if ((ulong)w * h != count) return Fail($"{count} cells for {w} x {h}", out problem);
        var at = 20L + rel;  // a BlobArray's offset counts from the field itself
        if (at < HeaderSize || at + count > b.Length) return Fail($"cells at {at} ({count}) outside the {b.Length} bytes", out problem);
        map.Width = (int)w;
        map.Height = (int)h;
        map.Cells = b.Slice((int)at, (int)count).ToArray();
        return true;
    }

    private static bool Fail(string why, out string problem)
    {
        problem = why;
        return false;
    }

    /// <summary>The cell of a point (X, Z): column along X, row along Z, from the origin; null outside.</summary>
    public byte? RawAt(double x, double z)
    {
        if (!double.IsFinite(x) || !double.IsFinite(z)) return null;
        var col = Math.Floor((x - OriginX) / Scale);
        var row = Math.Floor((z - OriginZ) / Scale);
        if (col < 0 || row < 0 || col >= Width || row >= Height) return null;
        return Cells[(int)row * Width + (int)col];
    }
}
