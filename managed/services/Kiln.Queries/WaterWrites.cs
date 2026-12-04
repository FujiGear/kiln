// SPDX-License-Identifier: MIT
// Kiln.Queries.WaterWrites (since 0.2.0-dev.32.18): the game's own water writes (Add, Remove, ClearBox), Kiln's own and
// internal: Kiln.Build's water edits call them after their base and zone rules, as these calls apply none and skip the
// game's protected-area check. Wrapper for kiln.queries' water_add, water_remove and water_clear_box
// (native/core/abi/services/kiln_queries.h "water writes"; docs/kiln/services/queries.md "Water writes").
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>How a water write ended (<see cref="WaterWrites"/>).</summary>
internal enum WaterWriteStatus
{
    /// <summary>The game's call ran; the units are what it added or removed (0 is possible: a solid target, nothing
    /// there, or for a remove a chunk that is not active).</summary>
    Ok,
    /// <summary><c>queries.water_write</c> is off: not on this build, no kiln.queries with the members, or a write
    /// faulted earlier in this process.</summary>
    Off,
    /// <summary>Not on the tick thread, inside a world program's update or the game's update, or the game updates its
    /// water on another thread than the tick thread.</summary>
    WrongThread,
    /// <summary>Outside the water simulation's area: nothing changed.</summary>
    Outside,
    /// <summary>Add only: the point's water chunk is not active; the game asked for it. Ask again a few steps later. The
    /// game gives the same answer while its water is not running at all, so give up after a timeout.</summary>
    NotLoaded,
    /// <summary>Add only: the game had no memory for the fill.</summary>
    OutOfMemory,
    /// <summary>A number out of range: not finite or past the game's range, a radius not above 0 or above
    /// <see cref="WaterWrites.MaxRadius"/>, units not 1 to <see cref="WaterWrites.MaxUnits"/>, a box's min above its max
    /// or an X or Z side above <see cref="WaterWrites.MaxBoxSide"/>.</summary>
    BadArgs,
    /// <summary>The game's call faulted or answered what Kiln does not know: the water may have changed in part, and the
    /// writes are off for the process.</summary>
    Fault,
    /// <summary>No server world yet, or the game has not updated its water in it yet.</summary>
    NotReady,
    /// <summary>The server step's <see cref="WaterWrites.CallsPerStep"/> write calls (every caller together) are used up:
    /// ask again next step.</summary>
    Budget,
}

/// <summary>The game's own water writes on the server, for Kiln.Build. Each returns how it ended and the units the game
/// added or removed (1/256 of a 0.5 m cell); none throws. Tick thread, between two of the game's water updates.</summary>
internal static unsafe class WaterWrites
{
    /// <summary>Units in one full 0.5 m cell (0.125 m3).</summary>
    public const int UnitsPerCell = 256;
    /// <summary>The largest radius of an <see cref="Add(WorldPosition, int, double, bool)"/> or
    /// <see cref="Remove(WorldPosition, int, double)"/>, in metres (the game's fill queue grows with its cube).</summary>
    public const double MaxRadius = 8;
    /// <summary>The most units one call moves: 1024 cells.</summary>
    public const int MaxUnits = 262144;
    /// <summary>The longest X or Z side of a <see cref="ClearBox(WorldPosition, WorldPosition)"/> box, as asked, in metres.</summary>
    public const double MaxBoxSide = 128;
    /// <summary>Write calls kiln.queries takes a server step, every caller together.</summary>
    public const int CallsPerStep = 256;

    /// <summary>True when the writes work here: <c>queries.water_write</c> is on and kiln.queries has the members.</summary>
    public static bool Available => Capabilities.Is(QueriesCaps.WaterWrite) && QueriesNative.WaterWritten != null;

    /// <summary>The game's Add (the watering can's pour): <paramref name="units"/> at <paramref name="at"/>, spread over the
    /// connected columns within <paramref name="radius"/> metres horizontally (a solid target is tried one cell up).
    /// <paramref name="sphere"/>: the game's sphere pour (the radius at most a sphere's that holds the units).</summary>
    public static (WaterWriteStatus Status, int Units) Add(WorldPosition at, int units, double radius, bool sphere = false) =>
        !ValidWrite(at, units, radius) ? (WaterWriteStatus.BadArgs, 0) :
        !Game.IsTickThread ? (WaterWriteStatus.WrongThread, 0) : Add(Table(), at, units, radius, sphere);

    /// <summary>The game's Remove (the can's fill at open water): up to <paramref name="units"/> at <paramref name="at"/>
    /// within <paramref name="radius"/> metres (one cell lower too when nothing was there). 0 units also when the chunk is
    /// not active (the game then asks for it): the game's answer does not tell the two apart.</summary>
    public static (WaterWriteStatus Status, int Units) Remove(WorldPosition at, int units, double radius) =>
        !ValidWrite(at, units, radius) ? (WaterWriteStatus.BadArgs, 0) :
        !Game.IsTickThread ? (WaterWriteStatus.WrongThread, 0) : Remove(Table(), at, units, radius);

    /// <summary>The game's ClearBox (the flame altar's "Remove water"): the water inside the box, clamped to the
    /// simulation's area, also of chunks that are not active. The units are 0.</summary>
    public static (WaterWriteStatus Status, int Units) ClearBox(WorldPosition min, WorldPosition max) => ClearBox(min, max, out _, out _);

    /// <summary><see cref="ClearBox(WorldPosition, WorldPosition)"/>, with the box the game cleared (clamped to the
    /// simulation's area) when <see cref="WaterWriteStatus.Ok"/>, else the box as asked.</summary>
    public static (WaterWriteStatus Status, int Units) ClearBox(WorldPosition min, WorldPosition max, out WorldPosition clampedMin, out WorldPosition clampedMax)
    {
        (clampedMin, clampedMax) = (min, max);
        if (!ValidBox(min, max)) return (WaterWriteStatus.BadArgs, 0);
        if (!Game.IsTickThread) return (WaterWriteStatus.WrongThread, 0);
        return ClearBox(Table(), min, max, out clampedMin, out clampedMax);
    }

    // ---- the calls on a table (the tests' seam) ------------------------------------------------------------------------

    internal static (WaterWriteStatus Status, int Units) Add(QueriesNative.TableWaterWrites* t, WorldPosition at, int units, double radius, bool sphere)
    {
        if (!ValidWrite(at, units, radius)) return (WaterWriteStatus.BadArgs, 0);
        if (t == null) return (WaterWriteStatus.Off, 0);
        var request = Request(at, units, radius, sphere ? QueriesNative.WaterSphere : 0);
        var result = new QueriesNative.WaterWriteResult { Size = (uint)sizeof(QueriesNative.WaterWriteResult) };
        return Done(t->WaterAdd(Services.CallerOwner, &request, &result), result);
    }

    internal static (WaterWriteStatus Status, int Units) Remove(QueriesNative.TableWaterWrites* t, WorldPosition at, int units, double radius)
    {
        if (!ValidWrite(at, units, radius)) return (WaterWriteStatus.BadArgs, 0);
        if (t == null) return (WaterWriteStatus.Off, 0);
        var request = Request(at, units, radius, 0);
        var result = new QueriesNative.WaterWriteResult { Size = (uint)sizeof(QueriesNative.WaterWriteResult) };
        return Done(t->WaterRemove(Services.CallerOwner, &request, &result), result);
    }

    internal static (WaterWriteStatus Status, int Units) ClearBox(QueriesNative.TableWaterWrites* t, WorldPosition min, WorldPosition max,
        out WorldPosition clampedMin, out WorldPosition clampedMax)
    {
        (clampedMin, clampedMax) = (min, max);
        if (!ValidBox(min, max)) return (WaterWriteStatus.BadArgs, 0);
        if (t == null) return (WaterWriteStatus.Off, 0);
        var request = new QueriesNative.WaterBoxRequest { Size = (uint)sizeof(QueriesNative.WaterBoxRequest), Min = new(min), Max = new(max) };
        var result = new QueriesNative.WaterWriteResult { Size = (uint)sizeof(QueriesNative.WaterWriteResult) };
        var done = Done(t->WaterClearBox(Services.CallerOwner, &request, &result), result);
        if (done.Status == WaterWriteStatus.Ok) (clampedMin, clampedMax) = (result.Min.Position, result.Max.Position);
        return done;
    }

    /// <summary>kiln.queries' answer as a status: its result code, then the result's status.</summary>
    internal static WaterWriteStatus Map(int rc, uint status) => rc switch
    {
        QueriesNative.Ok => status switch
        {
            0 => WaterWriteStatus.Ok,
            1 => WaterWriteStatus.Outside,
            2 => WaterWriteStatus.NotLoaded,
            3 => WaterWriteStatus.OutOfMemory,
            4 => WaterWriteStatus.NotReady,
            5 => WaterWriteStatus.Budget,
            _ => WaterWriteStatus.Fault,  // 6, or one this Kiln does not know
        },
        QueriesNative.InvalidArgument => WaterWriteStatus.BadArgs,
        QueriesNative.Unavailable => WaterWriteStatus.Off,
        QueriesNative.WrongThread => WaterWriteStatus.WrongThread,
        _ => WaterWriteStatus.Fault,
    };

    private static (WaterWriteStatus Status, int Units) Done(int rc, in QueriesNative.WaterWriteResult result)
    {
        var status = Map(rc, result.Status);
        return (status, status == WaterWriteStatus.Ok ? (int)Math.Min(result.Units, (uint)int.MaxValue) : 0);
    }

    private static QueriesNative.WaterWriteRequest Request(WorldPosition at, int units, double radius, uint flags) => new()
    {
        Size = (uint)sizeof(QueriesNative.WaterWriteRequest), Flags = flags, At = new(at), Radius = radius, Units = (uint)units,
    };

    // kiln.queries' own rules (water_core.h), so a bad number never crosses
    private static bool Coord(double v) => double.IsFinite(v) && Math.Abs(v) < 2147483647.0;
    private static bool ValidWrite(WorldPosition at, int units, double radius) =>
        Coord(at.X) && Coord(at.Y) && Coord(at.Z) && double.IsFinite(radius) && radius > 0 && radius <= MaxRadius && units >= 1 && units <= MaxUnits;
    private static bool ValidBox(WorldPosition min, WorldPosition max) =>
        Coord(min.X) && Coord(min.Y) && Coord(min.Z) && Coord(max.X) && Coord(max.Y) && Coord(max.Z) &&
        min.X <= max.X && min.Y <= max.Y && min.Z <= max.Z && max.X - min.X <= MaxBoxSide && max.Z - min.Z <= MaxBoxSide;

    private static QueriesNative.TableWaterWrites* Table() => Capabilities.Is(QueriesCaps.WaterWrite) ? QueriesNative.WaterWritten : null;
}

internal static unsafe partial class QueriesNative
{
    public const uint WaterSphere = 1;  // KILN_QUERY_WATER_F_SPHERE

    [StructLayout(LayoutKind.Sequential)]
    public struct WaterWriteRequest  // 48 bytes
    {
        public uint Size, Flags;
        public Vec3 At;
        public double Radius;
        public uint Units, Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct WaterBoxRequest  // 56 bytes
    {
        public uint Size, Reserved;
        public Vec3 Min, Max;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct WaterWriteResult  // 80 bytes
    {
        public uint Size, Ok, Status, Units;
        public NativeStr Reason;
        public Vec3 Min, Max;
    }

    // since 0.2.0-dev.32.18: the water writes, appended after water; used only when the header covers them
    [StructLayout(LayoutKind.Sequential)]
    public struct TableWaterWrites
    {
        public TableWater Base;
        public delegate* unmanaged[Cdecl]<ulong, WaterWriteRequest*, WaterWriteResult*, int> WaterAdd;
        public delegate* unmanaged[Cdecl]<ulong, WaterWriteRequest*, WaterWriteResult*, int> WaterRemove;
        public delegate* unmanaged[Cdecl]<ulong, WaterBoxRequest*, WaterWriteResult*, int> WaterClearBox;
    }

    /// <summary>The table with its water writes when the service has them, else null.</summary>
    public static TableWaterWrites* WaterWritten
    {
        get
        {
            var t = T;
            return t != null && t->Header.Size >= (uint)sizeof(TableWaterWrites) ? (TableWaterWrites*)t : null;
        }
    }
}
