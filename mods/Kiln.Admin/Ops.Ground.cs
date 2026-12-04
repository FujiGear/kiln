// SPDX-License-Identifier: MIT
// world_ground (since 0.2.0-dev.32.17, Kilnwarden's KILN-ASK item 3): the ground at one map spot, also where no player is
// and the voxel tiles are not streamed in. The same code as a map action's MapActionRequest.FindGroundAsync (Kiln.Map's
// MapGroundFinder): voxel rays down the column, and when part of it is not known, one Build.Load of the column, then the
// rays again until their cell cache has it. Registered with the build ops (it needs kiln.build and kiln.queries).
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>A <c>world_ground</c> request: <c>{x, z, load?, timeoutMs?, from?}</c>.</summary>
internal sealed record GroundRequest(double X, double Z, bool Load, TimeSpan Timeout, double From)
{
    /// <summary>The wait when the request names none: the window a map action's client gives FindGroundAsync. Not a
    /// limit: any longer <c>timeoutMs</c> is the caller's choice.</summary>
    public const int DefaultTimeoutMs = 10_000;

    /// <summary>Where the search starts when the request names no <c>from</c>: FindGroundAsync's own default height.</summary>
    public const double DefaultFrom = 1500;

    public static GroundRequest Parse(JsonObject req)
    {
        var x = Ops.Number(req, "x");
        var z = Ops.Number(req, "z");
        var load = CreatureDataFile.Bool(req, "load", true);
        var ms = req["timeoutMs"] is null ? DefaultTimeoutMs : Ops.Number(req, "timeoutMs");
        // only what means nothing is refused: no wait at all, or more than a TimeSpan holds (its own format's limit)
        if (!(ms > 0) || ms > TimeSpan.MaxValue.TotalMilliseconds) throw new AdminError("timeoutMs: a number of milliseconds above 0");
        var from = req["from"] is null ? DefaultFrom : Ops.Number(req, "from");
        return new GroundRequest(x, z, load, TimeSpan.FromMilliseconds(ms), from);
    }

    /// <summary>The answer: <c>{x, z, y, loaded, material?, voxel?, reason?}</c>. <c>y</c> is the surface's height or null;
    /// <c>loaded</c> says the column was read to the end (the voxel data was there or was loaded), so a null <c>y</c> with
    /// <c>loaded</c> means no ground in the range; <c>reason</c> says why nothing is known when not <c>loaded</c>.</summary>
    public static JsonObject Answer(double x, double z, double? y, uint? material, ushort? voxel, bool resolved, string? reason)
    {
        var o = new JsonObject { ["x"] = x, ["z"] = z, ["y"] = y, ["loaded"] = resolved };
        if (y is not null && material is { } m) o["material"] = m;
        if (y is not null && voxel is { } v) o["voxel"] = v;
        if (y is null && reason is not null) o["reason"] = reason;
        return o;
    }
}

internal static partial class Ops
{
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void RegisterGround(Bridge bridge, Logger log)
    {
        GC.KeepAlive(typeof(MapGroundFinder));  // a missing Kiln.Map fails here, in RegisterGroundSafe, not at the first request
        // {x, z, load? (true), timeoutMs? (10000), from? (1500)} -> {x, z, y, loaded, material?, voxel?, reason?}
        bridge.RegisterAsync("world_ground", async req =>
        {
            var r = GroundRequest.Parse(req);
            var at = new WorldPosition(r.X, 0, r.Z);
            var outcome = await MapGroundFinder.FindAsync(at, r.From, r.Timeout, new MapGroundWorld(), r.Load, "world_ground");
            return GroundRequest.Answer(r.X, r.Z, outcome.Ground?.Y, outcome.Hit?.Material, outcome.Hit?.Voxel, outcome.Resolved,
                outcome.NullReason);
        });
    }

    private static void RegisterGroundSafe(Bridge bridge, Logger log)
    {
        try
        {
            RegisterGround(bridge, log);
        }
        catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            log.Info($"world_ground off: Kiln.Map is not available ({e.GetType().Name})");
        }
    }
}
