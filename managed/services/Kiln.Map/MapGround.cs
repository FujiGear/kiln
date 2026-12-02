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
