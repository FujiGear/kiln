// SPDX-License-Identifier: MIT
namespace Kiln;

// The map helper's world access, separate from surface selection so tests can script occupied origins and streaming.
internal interface IMapGroundWorld
{
    VoxelRayResult GroundBelow(WorldPosition from, double maxDown);
    VoxelGrid? Grid { get; }
    bool CanWait { get; }
    long NowMs { get; }
    Task<bool> Load(WorldPosition from, WorldPosition to, TimeSpan timeout);
    Task NextTick();
    void Debug(string line); // one debug-level log line (FindGroundAsync's reason for a null result)
}

// A resumable top-down search. Only known clear air (or cells we deliberately left because the origin was inside)
// may precede the chosen crossing. A refused segment is never skipped; budget refusals can resume on a later tick.
internal sealed class MapGroundSearch(WorldPosition position, double fromHeight, IMapGroundWorld world)
{
    internal const double MinHeight = -200;
    private double _top = (float)fromHeight; // the same origin precision as the raw ray
    private VoxelGrid? _grid;
    internal bool Finished { get; private set; }
    internal WorldPosition? Ground { get; private set; }
    internal VoxelRayHit? GroundHit { get; private set; }  // the ray's hit at Ground (its material, raw voxel)
    internal string? Reason { get; private set; }

    // Diagnostics for FindGroundAsync's null line (kiln#177): kept across Restart, never coordinates.
    internal string? FirstRefusal { get; private set; }
    internal string? LastRefusal { get; private set; }
    internal string? Error { get; private set; }
    internal bool InvalidRange { get; private set; }

    private void Refuse(string reason)
    {
        Reason = reason;
        FirstRefusal ??= reason;
        LastRefusal = reason;
    }

    internal void Restart()
    {
        _top = (float)fromHeight;
        _grid = null;
        Finished = false;
        Ground = null;
        GroundHit = null;
        Reason = null;
    }

    internal void Scan(long? deadlineMs = null)
    {
        if (Finished) return;
        Reason = null;
        if (!double.IsFinite(position.X) || !double.IsFinite(position.Z) || !double.IsFinite(_top))
        {
            Finished = true;
            InvalidRange = true;
            return;
        }
        try
        {
            while (_top > MinHeight)
            {
                if (deadlineMs.HasValue && world.NowMs >= deadlineMs.Value)
                {
                    Reason = "TimedOut";
                    return;
                }
                var bottom = Math.Max(MinHeight, _top - Queries.MaxRayLength);
                var ray = world.GroundBelow(new WorldPosition(position.X, _top, position.Z), _top - bottom);
                if (!ray.Ok)
                {
                    Refuse(ray.Reason ?? "Refused");
                    return;
                }
                if (ray.Hit is not { } hit)
                {
                    if (bottom == MinHeight) break;
                    _top = bottom + 1; // retain the original one-metre overlap between clear segments
                    continue;
                }
                if (hit.Distance == 0 || hit.Position.Y == _top)
                {
                    // The ray stops in its first occupied cell, not on that cell's upper surface. Visit each lower
                    // cell, including a single air cell between slabs; a whole-segment jump could miss its floor.
                    // Geometry comes from kiln.build, never a compiled-in voxel size or grid origin.
                    _grid ??= world.Grid;
                    if (_grid is not { } grid || !double.IsFinite(grid.CellSize) || grid.CellSize <= 0 || !double.IsFinite(grid.Origin.Y))
                    {
                        Refuse("WorldNotReady");
                        return;
                    }
                    var cell = Math.Floor((_top - grid.Origin.Y) / grid.CellSize);
                    var next = (double)(float)(grid.Origin.Y + (cell - 0.5) * grid.CellSize);
                    if (!double.IsFinite(next) || next >= _top)
                    {
                        Refuse("InvalidHit");
                        return;
                    }
                    _top = Math.Max(MinHeight, next);
                    continue;
                }
                if (!double.IsFinite(hit.Distance) || hit.Distance < 0 || !double.IsFinite(hit.Position.Y) ||
                    hit.Position.Y >= _top || hit.Position.Y < bottom)
                {
                    Refuse("InvalidHit");
                    return;
                }
                Ground = hit.Position;
                GroundHit = hit;
                Finished = true;
                return;
            }
            Finished = true; // the whole bounded column was clear, or solid until the lower bound
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or ArgumentException or BuildException)
        {
            Finished = true;
            Error = e.GetType().Name;
        }
    }
}

/// <summary>One bounded search's end: the surface (with the ray's hit), or null and why. <paramref name="Resolved"/>: the
/// column was read to the end (a surface, or none in the range): the voxel data was there.</summary>
internal sealed record MapGroundOutcome(WorldPosition? Ground, VoxelRayHit? Hit, string? NullReason, bool Resolved);

// FindGroundAsync's search (one load, then retries until the caller's deadline), shared with Kiln.Admin's world_ground op
// (one code path).
internal static class MapGroundFinder
{
    /// <summary>The first air-to-solid crossing below <paramref name="fromHeight"/> at <paramref name="position"/> (x, z),
    /// loading the column once when it is unresolved (unless <paramref name="load"/> is false: then an unresolved column
    /// ends as <c>not-loaded</c>), and retrying on later mod steps until it is found or <paramref name="budget"/> (the
    /// caller's choice) runs out: no retry count of Kiln's own (before 0.2.0-dev.32.18 it gave up after 50 retries,
    /// "retry-cap"). <see cref="Timeout.InfiniteTimeSpan"/> is no deadline, as in .NET's own waits (since
    /// 0.2.0-dev.32.18; before, it had already run out, as any other negative budget still has). Every null writes one
    /// debug line (kiln#177) that starts with <paramref name="label"/>.</summary>
    internal static async Task<MapGroundOutcome> FindAsync(WorldPosition position, double fromHeight, TimeSpan budget,
        IMapGroundWorld world, bool load = true, string label = "FindGroundAsync")
    {
        var start = world.NowMs;
        var endless = budget == Timeout.InfiniteTimeSpan;
        MapGroundSearch? search = null;
        var loadState = "not-run";
        var retries = 0;
        // kiln#177: one debug line per null result, with why (no coordinates, no player data).
        MapGroundOutcome Null(string reason)
        {
            world.Debug($"{label} null: reason={reason} first={search?.FirstRefusal ?? "-"} last={search?.LastRefusal ?? "-"} " +
                $"load={loadState} retries={retries} elapsed={world.NowMs - start}ms " +
                (endless ? "budget=infinite" : $"budget={(long)Math.Max(0, budget.TotalMilliseconds)}ms"));
            return new MapGroundOutcome(null, null, reason, reason is "no-crossing" or "invalid-range");
        }
        // At the caller's deadline: a lasting refusal that is not streaming (OutOfGrid, WorldNotReady, InvalidHit, ...) is
        // still said as "refused"; missing or budget-limited data (or none yet) is "deadline".
        MapGroundOutcome Expired() => Null(search?.LastRefusal is null or "NotLoaded" or "BudgetExceeded" or "FrameBudget"
            ? "deadline" : "refused");
        MapGroundOutcome Done(MapGroundSearch s) => s.Ground is { } g
            ? new MapGroundOutcome(g, s.GroundHit, null, true)
            : Null(s.Error is { } e ? "exception:" + e : s.InvalidRange ? "invalid-range" : "no-crossing");
        if (!endless && budget <= TimeSpan.Zero) return Null("deadline");
        var until = endless ? long.MaxValue : world.NowMs + (long)budget.TotalMilliseconds;  // long.MaxValue: never reached
        search = new MapGroundSearch(position, fromHeight, world);
        search.Scan(until);
        if (world.NowMs >= until) return Expired();
        if (search.Finished) return Done(search);
        if (!world.CanWait) return Null("no-mod-context");
        var loaded = false;
        try
        {
            // The rays' own cell cache follows some steps after the tiles are there (services/queries.md); on ground nobody
            // visited that can take seconds. Each retry waits for a mod step (or the load), so the clock moves on.
            while (world.NowMs < until)
            {
                retries++;
                if (!loaded && search.Reason is not ("BudgetExceeded" or "FrameBudget"))
                {
                    if (!load)
                    {
                        retries--;  // no load was made: only the waits for a budget-limited search count
                        return Null("not-loaded");
                    }
                    loaded = true;
                    loadState = "threw";
                    // the time left, or no end for no deadline; never below 0 (-1 ms is Build.Load's "no end")
                    var ok = await world.Load(new WorldPosition(position.X - 1, MapGroundSearch.MinHeight, position.Z - 1),
                        new WorldPosition(position.X + 1, fromHeight, position.Z + 1),
                        endless ? Timeout.InfiniteTimeSpan : TimeSpan.FromMilliseconds(Math.Max(0, until - world.NowMs)));
                    loadState = ok ? "ok" : "failed";
                    if (!ok) return Null("load-failed");
                    search.Restart(); // streaming may reveal an earlier surface; recheck from the top
                }
                else await world.NextTick();
                if (world.NowMs >= until) return Expired();
                search.Scan(until);
                if (world.NowMs >= until) return Expired();
                if (search.Finished) return Done(search);
            }
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or ArgumentException or BuildException)
        {
            return Null("exception:" + e.GetType().Name);
        }
        return Expired();
    }
}

internal sealed class MapGroundWorld : IMapGroundWorld
{
    private readonly ModContext? _mod = ModContext.CurrentMod;
    public VoxelRayResult GroundBelow(WorldPosition from, double maxDown) => Queries.GroundBelow(from, maxDown);
    public VoxelGrid? Grid => Build.Grid;
    public bool CanWait => _mod is not null;
    public long NowMs => Environment.TickCount64;
    public Task<bool> Load(WorldPosition from, WorldPosition to, TimeSpan timeout) => Build.Load(Build.BoxBetween(from, to), timeout);
    public async Task NextTick() => await _mod!.Scheduler.NextTick();
    public void Debug(string line)
    {
        try
        {
            if (_mod is { } mod) mod.Log.Write(LogLevel.Debug, "kiln.map: " + line);
            else MapCalls.Log(LogLevel.Debug, line);
        }
        catch { /* a diagnostic line never changes the result */ }
    }
}
