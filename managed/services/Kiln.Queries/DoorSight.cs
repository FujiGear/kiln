// SPDX-License-Identifier: MIT
// Doors on a line of sight (VoxelSightOptions.SeeDoors; docs/kiln/services/queries.md#doors). An index of the world's
// doors by where they stand (a 16 m grid in x and z), rebuilt when first asked and then at most every RefreshSteps
// steps; for one segment, the nearest closed door whose shape it crosses and the nearest door it cannot judge. A door's
// state and transform are read live at every question; only the list of doors and their shapes are kept.
//
// A door's shape is the box the game blocks water with (BlockWater.customColliderOffset/customColliderSize, in voxel
// cells): its own program puts it at cell * (offset + size / 2) in the door's frame, half extents cell * size / 2,
// rotated by the door's rotation, scale not applied (block_water_server, server 27054986). The cell is kiln.build's
// grid cell (read once, per build). A door without that box has no shape Kiln can read: it counts for a line that passes
// within UnknownShapeReach of its position, and only as "cannot judge".
using System.Numerics;
using System.Runtime.InteropServices;
namespace Kiln;

internal static class DoorSight
{
    /// <summary>Steps between two rebuilds of the list of doors (a door placed since is not seen until then).</summary>
    internal const int RefreshSteps = 16;
    /// <summary>Metres: a door whose shape Kiln cannot read counts for a line that passes this close to its position.</summary>
    internal const double UnknownShapeReach = 3;
    /// <summary>The largest water box side, in cells, taken as a door's shape (Kiln's sanity bound, not the game's).</summary>
    internal const int MaxCells = 256;
    private const double GridMetres = 16;
    private const double MovedMetres = 0.01;

    /// <summary>Tests: the voxel cell in metres (the kit has no kiln.build); null: kiln.build's grid.</summary>
    internal static Func<double?>? CellOverride;

    /// <summary>A door on the segment. <paramref name="T"/>: where along it (0 at the start, 1 at the end).</summary>
    internal readonly record struct Found(EntityId Door, DoorOpenState State, string? Why, double T, bool Shaped);

    /// <summary>The nearest closed door that blocks the segment, and the nearest door it cannot judge (state unknown,
    /// or closed without a shape Kiln can read).</summary>
    internal readonly record struct Answer(Found? Closed, Found? Unknown);

    private sealed class Entry
    {
        public EntityId Id;
        public WorldPosition At;
        public bool Shaped;
        public double CX, CY, CZ, HX, HY, HZ;  // the box in the door's frame, metres
        public double Reach;                     // how far from At any of it reaches
        public int Stamp;
    }

    private static readonly Dictionary<(int X, int Z), List<Entry>> Cells = new();
    private static readonly string[] Parts = [DoorReads.Directional, DoorReads.Water, DoorReads.PathGrid];
    private static bool _built;
    private static ulong _builtAt;
    private static int _builtIn = -1;
    private static int _stamp;

    /// <summary>How many doors the list holds (tests, measurements).</summary>
    internal static int Count { get; private set; }

    /// <summary>Drops the list: the next question rebuilds it (tests).</summary>
    internal static void Invalidate() => _built = false;

    /// <summary>The doors on the segment from <paramref name="from"/> to <paramref name="to"/>, not counting the
    /// entities <paramref name="a"/> and <paramref name="b"/> (the two that look at each other). Tick thread.</summary>
    internal static Answer On(WorldPosition from, WorldPosition to, EntityId a, EntityId b, DoorLayout layout)
    {
        Ensure(layout);
        if (Count == 0) return default;
        var stamp = ++_stamp;
        Found? closed = null, unknown = null;
        int x0 = Grid(Math.Min(from.X, to.X)), x1 = Grid(Math.Max(from.X, to.X));
        int z0 = Grid(Math.Min(from.Z, to.Z)), z1 = Grid(Math.Max(from.Z, to.Z));
        for (var x = x0; x <= x1; x++)
            for (var z = z0; z <= z1; z++)
            {
                if (!Cells.TryGetValue((x, z), out var list)) continue;
                foreach (var e in list)
                {
                    if (e.Stamp == stamp) continue;
                    e.Stamp = stamp;
                    if (e.Id == a || e.Id == b) continue;
                    var (near, along) = Closest(from, to, e.At);
                    if (near > e.Reach) continue;
                    // gone, or another entity under a used id: skipped until the next rebuild
                    if (World.Transform(e.Id) is not { } t || Distance(t.Position, e.At) > MovedMetres) continue;
                    var (state, why) = DoorReads.ReadState(e.Id, layout);
                    if (state == DoorOpenState.Open) continue;
                    double? hit = e.Shaped ? Crosses(from, to, t, e) : near <= UnknownShapeReach ? (double?)along : null;
                    if (hit is not { } th) continue;
                    var found = new Found(e.Id, state, why, th, e.Shaped);
                    if (state == DoorOpenState.Closed && e.Shaped)
                    {
                        if (closed is not { } c || th < c.T) closed = found;
                    }
                    else if (unknown is not { } u || th < u.T) unknown = found;
                }
            }
        return new Answer(closed, unknown);
    }

    private static void Ensure(DoorLayout layout)
    {
        var (step, generation) = (ServiceTick.Step, ServiceTick.Generation);
        if (_built && generation == _builtIn && step >= _builtAt && step - _builtAt < RefreshSteps) return;
        Build(layout);
        (_built, _builtAt, _builtIn) = (true, step, generation);
    }

    private static void Build(DoorLayout layout)
    {
        Cells.Clear();
        Count = 0;
        var cell = CellOverride is { } o ? o() : VoxelCells.Size();
        var seen = new HashSet<uint>();
        foreach (var component in Parts)
            foreach (var id in World.Find(component))
            {
                if (!seen.Add(id.Value) || !DoorReads.IsDoor(id, layout) || !World.TryGetPosition(id, out var at)) continue;
                var e = new Entry { Id = id, At = at, Reach = UnknownShapeReach };
                if (cell is { } c && c > 0 && double.IsFinite(c) && DoorReads.WaterBox(id, layout) is { } box)
                {
                    var (corner, size) = box;
                    e.Shaped = true;
                    (e.HX, e.HY, e.HZ) = (c * size[0] / 2, c * size[1] / 2, c * size[2] / 2);
                    (e.CX, e.CY, e.CZ) = (c * corner[0] + e.HX, c * corner[1] + e.HY, c * corner[2] + e.HZ);
                    e.Reach = Math.Sqrt(e.CX * e.CX + e.CY * e.CY + e.CZ * e.CZ) + Math.Sqrt(e.HX * e.HX + e.HY * e.HY + e.HZ * e.HZ);
                }
                for (var x = Grid(at.X - e.Reach); x <= Grid(at.X + e.Reach); x++)
                    for (var z = Grid(at.Z - e.Reach); z <= Grid(at.Z + e.Reach); z++)
                    {
                        if (!Cells.TryGetValue((x, z), out var list)) Cells[(x, z)] = list = [];
                        list.Add(e);
                    }
                Count++;
            }
    }

    private static int Grid(double metres) => (int)Math.Floor(metres / GridMetres);

    private static double Distance(WorldPosition p, WorldPosition q)
    {
        double dx = p.X - q.X, dy = p.Y - q.Y, dz = p.Z - q.Z;
        return Math.Sqrt(dx * dx + dy * dy + dz * dz);
    }

    /// <summary>How far the segment passes from <paramref name="p"/>, and where along it (0..1) it is nearest.</summary>
    internal static (double Distance, double Along) Closest(WorldPosition from, WorldPosition to, WorldPosition p)
    {
        double dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
        var len2 = dx * dx + dy * dy + dz * dz;
        var t = len2 > 0 ? Math.Clamp(((p.X - from.X) * dx + (p.Y - from.Y) * dy + (p.Z - from.Z) * dz) / len2, 0, 1) : 0;
        return (Distance(p, new WorldPosition(from.X + t * dx, from.Y + t * dy, from.Z + t * dz)), t);
    }

    private static double? Crosses(WorldPosition from, WorldPosition to, EntityTransform t, Entry e) =>
        SegmentBox(from, to, t.Position, t.Rotation, (e.CX, e.CY, e.CZ), (e.HX, e.HY, e.HZ));

    /// <summary>Where along the segment (0..1) it first meets the box centred at <paramref name="center"/> in the frame
    /// of a thing at <paramref name="origin"/> turned by <paramref name="rotation"/>, with half extents
    /// <paramref name="half"/>; null when it does not. A segment that starts inside meets it at 0.</summary>
    internal static double? SegmentBox(WorldPosition from, WorldPosition to, WorldPosition origin, Quaternion rotation,
        (double X, double Y, double Z) center, (double X, double Y, double Z) half)
    {
        var q = Unit(rotation);
        // into the box's frame: the inverse rotation of (p - origin), less the box's centre
        var p0 = Rotate(q, (from.X - origin.X, from.Y - origin.Y, from.Z - origin.Z), inverse: true);
        var p1 = Rotate(q, (to.X - origin.X, to.Y - origin.Y, to.Z - origin.Z), inverse: true);
        double[] s = [p0.X - center.X, p0.Y - center.Y, p0.Z - center.Z];
        double[] d = [p1.X - p0.X, p1.Y - p0.Y, p1.Z - p0.Z];
        double[] h = [half.X, half.Y, half.Z];
        double enter = 0, leave = 1;
        for (var i = 0; i < 3; i++)
        {
            if (Math.Abs(d[i]) < 1e-12)
            {
                if (s[i] < -h[i] || s[i] > h[i]) return null;
                continue;
            }
            double ta = (-h[i] - s[i]) / d[i], tb = (h[i] - s[i]) / d[i];
            if (ta > tb) (ta, tb) = (tb, ta);
            enter = Math.Max(enter, ta);
            leave = Math.Min(leave, tb);
            if (enter > leave) return null;
        }
        return enter;
    }

    private static Quaternion Unit(Quaternion q)
    {
        var length = q.Length();
        return float.IsFinite(length) && length > 1e-6f ? new Quaternion(q.X / length, q.Y / length, q.Z / length, q.W / length) : Quaternion.Identity;
    }

    // v' = v + w t + q x t, t = 2 q x v (q the vector part); the inverse turns by the conjugate
    private static (double X, double Y, double Z) Rotate(Quaternion r, (double X, double Y, double Z) v, bool inverse)
    {
        double qx = inverse ? -r.X : r.X, qy = inverse ? -r.Y : r.Y, qz = inverse ? -r.Z : r.Z, w = r.W;
        double tx = 2 * (qy * v.Z - qz * v.Y), ty = 2 * (qz * v.X - qx * v.Z), tz = 2 * (qx * v.Y - qy * v.X);
        return (v.X + w * tx + (qy * tz - qz * ty), v.Y + w * ty + (qz * tx - qx * tz), v.Z + w * tz + (qx * ty - qy * tx));
    }
}

/// <summary>The voxel cell edge in metres, from kiln.build's grid (its <c>grid</c> member, the second of its table):
/// read once, per build. Mirrors only the head of kiln.build's table and its grid record (kiln_build.h), as Kiln.Terrain
/// does for its budget members, so Kiln.Queries needs no reference to Kiln.Build.</summary>
internal static unsafe class VoxelCells
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public uint Size, Version;
        public nint Status;
        public delegate* unmanaged[Cdecl]<Grid*, int> GetGrid;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Grid
    {
        public uint Size, Level;
        public double CellSize;
        public double OriginX, OriginY, OriginZ;
        public fixed int CellsMin[3];
        public fixed int CellsMax[3];
        public fixed uint TileCells[2];
        public fixed uint Tiles[2];
        public uint Block, Reserved;
    }

    private static double _known;

    /// <summary>Metres per cell edge, or null while kiln.build has no grid (not loaded, or no world yet). Tick thread.</summary>
    internal static double? Size()
    {
        if (_known > 0) return _known;
        var t = Services.Get<Table>("kiln.build", 1);
        if (t == null || t->GetGrid == null) return null;
        var g = new Grid { Size = (uint)sizeof(Grid) };
        if (t->GetGrid(&g) != 0 || !double.IsFinite(g.CellSize) || !(g.CellSize > 0)) return null;
        return _known = g.CellSize;
    }
}
