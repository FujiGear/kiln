// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>One server-wide job budget, shared by every mod and job. Since 0.2.0-dev.32.16.</summary>
public sealed record BuildJobSettings
{
    /// <summary>Maximum cells processed (including rollback) each tick. Default 8192. Since 0.2.0-dev.32.18 each undo or
    /// redo also goes at most this many cells a tick (its own pace, beside the jobs' shared budget), in whole engine
    /// blocks.</summary>
    public int CellsPerTick { get; init; } = 8192;
    /// <summary>Pause writes/rollback when the observed tick rate is below this. Zero disables the pause. Default 15 Hz.</summary>
    public double MinimumTicksPerSecond { get; init; } = 15;
    /// <summary>Server-wide bound on recorded history cells across every owner (undo and redo), on top of each owner's
    /// <see cref="BuildHistoryDepth"/>. Over it, the globally oldest entries are evicted, never an owner's newest.
    /// Default 96 Mi cells; must not be negative. Since 0.2.0-dev.32.16.</summary>
    public long HistoryCells { get; init; } = 96L << 20;
    /// <summary>Never-null UI name.</summary>
    public string DisplayName => $"{CellsPerTick} cells per tick";
}

/// <summary>A job's current state. Since 0.2.0-dev.32.16.</summary>
public enum BuildJobState
{
    /// <summary>Waiting for a tick or streamed tiles.</summary>
    Waiting,
    /// <summary>Applying slices.</summary>
    Running,
    /// <summary>Paused by the server tick-rate guard.</summary>
    Paused,
    /// <summary>Reverting the written part.</summary>
    RollingBack,
    /// <summary>The result is ready.</summary>
    Completed,
}

/// <summary>A job progress snapshot. Since 0.2.0-dev.32.16.</summary>
/// <param name="TotalCells">Selection size.</param>
/// <param name="CellsProcessed">Cells in completed slices before rollback.</param>
/// <param name="CellsChanged">Cells changed by slices that returned a result; a throwing partial native write is not counted.</param>
/// <param name="State">Current state.</param>
/// <param name="Reason">Why waiting/paused/rolling back; empty otherwise.</param>
public sealed record BuildJobProgress(long TotalCells, long CellsProcessed, long CellsChanged, BuildJobState State, string Reason)
{
    /// <summary>Known when the job starts: it can record more cells than its owner's history keeps (or the owner keeps no
    /// history), so it stays undoable only while it is that owner's newest entry. The job still runs. Since 0.2.0-dev.32.16.</summary>
    public bool NotUndoable { get; init; }
    /// <summary>Why <see cref="NotUndoable"/> is set; empty otherwise. Never null. Since 0.2.0-dev.32.16.</summary>
    public string NotUndoableReason { get; init; } = "";
    /// <summary>Never-null UI name.</summary>
    public string DisplayName => $"{CellsProcessed}/{TotalCells} cells ({State})";
}

/// <summary>The terminal outcome, also for a failed kernel or tile timeout (Completed never faults).
/// Since 0.2.0-dev.32.16.</summary>
/// <param name="Succeeded">Every slice was verified.</param>
/// <param name="Canceled">Cancel was requested (also on mod unload).</param>
/// <param name="RollbackComplete">No conflict or failure prevented rollback; true for success too.</param>
/// <param name="JournalId">Successful edit id, or the partial edit retained after an incomplete rollback.</param>
/// <param name="Reason">Empty on success, otherwise a refusal/failure reason.</param>
public sealed record BuildJobResult(bool Succeeded, bool Canceled, bool RollbackComplete, long JournalId, string Reason)
{
    /// <summary>Same as <see cref="BuildJobProgress.NotUndoable"/>, decided when the job started. Since 0.2.0-dev.32.16.</summary>
    public bool NotUndoable { get; init; }
    /// <summary>Why <see cref="NotUndoable"/> is set; empty otherwise. Never null. Since 0.2.0-dev.32.16.</summary>
    public string NotUndoableReason { get; init; } = "";
    /// <summary>Never-null outcome name.</summary>
    public string DisplayName => Succeeded ? "Completed" : Canceled ? "Canceled" : "Failed";
}

/// <summary>A sliced cell edit. Read Progress and await Completed; Cancel rolls back the written part, with later changes
/// winning. Only the server tick drives work; no background thread touches the world. Since 0.2.0-dev.32.16.</summary>
public sealed partial class BuildJob
{
    private readonly CellBox _box;
    private Func<CellPos, Voxel, Voxel>? _edit;
    private readonly BuildTransaction _transaction;
    private readonly ModContext? _mod;
    private readonly TaskCompletionSource<BuildJobResult> _completed = new();
    private JournalReversal? _rollback;
    private CellSlabs? _slabs;
    private long _offset, _changed;
    private bool _cancel, _rollbackRequested;
    private string _reason = "";
    private DateTime? _loadingSince;
    private readonly string _notUndoable;
    internal BuildJob(CellBox box, Func<CellPos, Voxel, Voxel> edit, BuildOptions options)
    {
        _box = box; _edit = edit; _transaction = new(options, jobOwned: true); _mod = ModContext.CurrentMod;
        // Up front, from the box: a job records at most every cell of it. Over the owner's bound the entry survives only
        // while it is the owner's newest (neither bound evicts that), so say so now instead of refusing.
        var depth = Journal.Depth(_transaction.Owner);
        _notUndoable = depth.Entries == 0 ? $"{_transaction.Owner} keeps no edit history (Entries = 0)"
            : box.Count > depth.Cells ? $"the job can record {box.Count} cells, above {_transaction.Owner}'s history limit of {depth.Cells} cells; it stays undoable only while it is that owner's newest edit"
            : "";
        Set(BuildJobState.Waiting, "waiting for a server tick");
        if (_mod is not null) _mod.Retiring += Cancel;
    }
    /// <summary>Latest immutable progress snapshot. Tick thread.</summary>
    public BuildJobProgress Progress { get; private set; }
    /// <summary>Terminal outcome; failures are returned with a Reason, not thrown.</summary>
    public Task<BuildJobResult> Completed => _completed.Task;
    /// <summary>Explicit options for additional Build calls (including props and pastes) to join this job. Those caller-driven
    /// calls are synchronous, not scheduled/budgeted. Refused once cancel/rollback begins or the job completes; the job
    /// alone commits this transaction. Since 0.2.0-dev.32.16.</summary>
    public BuildOptions Options => _transaction.Options;
    /// <summary>Never-null label of the edit.</summary>
    public string DisplayName => _transaction.DisplayName;
    /// <summary>Requests compare-and-write rollback on subsequent ticks; idempotent. Tick thread.</summary>
    [TickThreadOnly]
    public void Cancel()
    {
        Services.RequireTickThread("BuildJob.Cancel");
        if (!Completed.IsCompleted) { _cancel = true; _transaction.Seal(); }
    }
    // Shutdown cannot wait for future world ticks. Settle the handle without carrying any old-world work into
    // another hosted session; the result explicitly says when rollback could not finish before the server stopped.
    internal void EndSession()
    {
        if (Completed.IsCompleted) return;
        if (_mod is not null) _mod.Retiring -= Cancel;
        var complete = !_transaction.Entry.HasContent && !_transaction.PendingWater;
        _transaction.Seal();
        _transaction.FinishJob(false);
        _cancel = true;
        _edit = null;
        _reason = "server stopped before the build job could finish; no old-world writes will run in another session";
        Set(BuildJobState.Completed, _reason);
        _completed.TrySetResult(new(false, true, complete, 0, _reason) { NotUndoable = _notUndoable.Length > 0, NotUndoableReason = _notUndoable });
    }
    // split: budget is the whole per-tick budget, so a block bigger than it may go in parts (CellSlabs). Since
    // 0.2.0-dev.32.18 a visit uses all of the budget it is given: more slices follow while it lasts, of whole blocks only
    // (a leftover smaller than the next block waits for the next tick). Rollback water still goes one step a visit.
    internal int Tick(int budget, bool paused, bool split)
    {
        if (Completed.IsCompleted) return 0;
        var previous = ModContext.CurrentMod;
        ModContext.CurrentMod = _mod;
        try
        {
            if (_transaction.PendingWater)
            {
                if (_cancel) _transaction.Seal();
                Set(BuildJobState.Waiting, "waiting for the transaction's water edit");
                return 0;
            }
            if (_rollbackRequested && _rollback is null) _rollback = Rollback();
            if (_cancel && _rollback is null) BeginRollback("canceled");
            if (paused) { _loadingSince = null; Set(BuildJobState.Paused, "server tick rate is below the configured minimum"); return 0; }
            var used = 0;
            for (var first = true; used < budget && !Completed.IsCompleted && !_transaction.PendingWater; first = false)
            {
                var rollingBack = _rollback is not null;
                var count = rollingBack ? RollbackSlice(budget - used, split && first) : WriteSlice(budget - used, split && first);
                used += count;
                // Stop at a wait, a water step or a change of phase (a rollback that began starts on the next visit).
                if (count == 0 || rollingBack != (_rollback is not null) || rollingBack && _rollback!.StepWasWater) break;
            }
            return used;
        }
        catch (Exception e)
        {
            if (_rollback is null) BeginRollback(e.Message);
            else { _reason += "; rollback: " + e.Message; Finish(false, false); }
            return budget; // charge attempted work even if a kernel/write threw
        }
        finally { ModContext.CurrentMod = previous; }
    }
    private int RollbackSlice(int budget, bool split)
    {
        Set(BuildJobState.RollingBack, _reason);
        var count = _rollback!.Step(budget, split);
        if (_rollback.Done) Finish(false, _rollback.Result.Complete);
        else if (count == 0 && _rollback.NeedsRoom) { }  // the rest of this tick's budget holds no whole block
        else if (count == 0 && TileWaitExpired())
        { _reason += _rollback.WaitingForWater ? "; rollback water did not become ready in time" : _rollback.WaitingForItems ? "; rollback could not give a container's items back in time" : "; rollback voxel tiles did not stream in in time"; Finish(false, false); }
        else if (count > 0) _loadingSince = null;
        return count;
    }
    private int WriteSlice(int budget, bool split)
    {
        if (_patches is not null) return PatchSlice(budget, split);  // a patch job walks only its set's blocks (PatchJobs.cs)
        _slabs ??= new(_box, Build.BlockEdge);
        if (_slabs.Finished) { Finish(true, true); return 0; }
        if (!_slabs.TryNext(budget, split, out var box)) return 0;  // the rest of this tick's budget holds no whole block
        var count0 = (int)box.Count;
        if (!Build.IsLoaded(box))
        {
            Set(BuildJobState.Waiting, "waiting for voxel tiles");
            if (TileWaitExpired()) BeginRollback("the voxel tiles did not stream in in time");
            return 0;
        }
        var before = Build.Read(box);
        var after = new Voxel[before.Length];
        var mask = new bool[before.Length];
        var any = false;
        // x fastest within the slice; slices go block by block, so the order across the job's box is unspecified
        for (int z = 0, i = 0; z < box.SizeZ; z++)
        for (var y = 0; y < box.SizeY; y++)
        for (var x = 0; x < box.SizeX; x++, i++)
        {
            after[i] = _edit!(new CellPos(box.X + x, box.Y + y, box.Z + z), before[i]);
            any |= mask[i] = after[i] != before[i];
        }
        // A kernel or an editing handler can request cancel. Do not start another slice after the request.
        if (_cancel) { BeginRollback("canceled"); return count0; }
        // Address only the cells the kernel changed: a native write takes every addressed cell out of the transient
        // journal (or makes it this session's), which an unchanged cell must not be. A slice with no change writes nothing.
        var result = any ? Build.WriteIfUnchanged(box, after, before, _transaction.Options, mask)
            : new BuildResult(0, 0, true, false, box, 0, BuildRefusal.None);
        _slabs.Advance(box);
        _offset = _slabs.Done; _changed += result.CellsChanged;
        Set(BuildJobState.Running, "");
        if (result.Refused || !result.Verified || result.Refusal == BuildRefusal.DryRun)
            BeginRollback(result.Reason ?? "the write was not verified (or was a dry run)");
        else if (_cancel) BeginRollback("canceled");
        else if (_slabs.Finished && !_transaction.PendingWater) Finish(true, true);
        _loadingSince = null;
        return count0;
    }
    // A container a rollback puts back may take until the job's LoadTimeout (the caller's) to set up its inventory, the same
    // wait as its tiles get (since 0.2.0-dev.32.18).
    private JournalReversal Rollback() => new(_transaction.Entry) { ItemsTimeout = _transaction.Options.LoadTimeout };
    private bool TileWaitExpired()
    {
        // Timeout.InfiniteTimeSpan is no deadline, as for Build.Load and the edits that wait through it (since
        // 0.2.0-dev.32.18; before, StartJob refused it as a negative timeout)
        if (_transaction.Options.LoadTimeout == Timeout.InfiniteTimeSpan) return false;
        var now = DateTime.UtcNow;
        _loadingSince ??= now;
        return now - _loadingSince.Value >= _transaction.Options.LoadTimeout;
    }
    private void Set(BuildJobState state, string reason) => Progress = new(Total, _offset, _changed, state, reason)
        { NotUndoable = _notUndoable.Length > 0, NotUndoableReason = _notUndoable };
    private void BeginRollback(string reason)
    {
        _reason = reason;
        _transaction.Seal();
        _edit = null; // never retain/call a mod's kernel after cancellation or unload
        _rollbackRequested = true;
        // Joined water calls append their successful slices when their async scope ends. Constructing the reversal
        // earlier would capture a zero water-patch count and silently omit those writes from rollback.
        if (!_transaction.PendingWater) _rollback = Rollback();
        _loadingSince = null;
        Set(BuildJobState.RollingBack, reason);
    }
    private void Finish(bool success, bool rollbackComplete)
    {
        if (_mod is not null) _mod.Retiring -= Cancel;
        // An incomplete rollback keeps a recoverable history record, rather than losing the part that may remain.
        var id = _transaction.FinishJob(success || !rollbackComplete);
        if (!rollbackComplete) _reason += "; rollback left later changes or could not restore every write";
        _edit = null;
        Set(BuildJobState.Completed, _reason);
        _completed.TrySetResult(new(success, _cancel, rollbackComplete, id, _reason) { NotUndoable = _notUndoable.Length > 0, NotUndoableReason = _notUndoable });
    }
}

public static partial class Build
{
    private static BuildJobSettings _jobSettings = new();
    private static readonly List<BuildJob> Jobs = new();
    private static IDisposable? _jobTick;
    private static EventSubscription? _jobStop;
    private static int _jobGeneration = -1, _jobCursor;
    /// <summary>Whether sliced managed jobs can run. Underlying read/write capabilities must also be on.
    /// Since 0.2.0-dev.32.16.</summary>
    [AnyThread]
    [CapabilityGuard("build.jobs")]
    public static bool JobsAvailable { get { Rows.Ensure(); return Available; } }
    /// <summary>The shared server job budget. Since 0.2.0-dev.32.16.</summary>
    public static BuildJobSettings JobSettings => _jobSettings;
    /// <summary>Changes the server-wide slice budget and tick-rate pause threshold. Since 0.2.0-dev.32.16.</summary>
    [TickThreadOnly]
    public static void ConfigureJobs(BuildJobSettings settings)
    {
        Services.RequireTickThread("Build.ConfigureJobs");
        ArgumentNullException.ThrowIfNull(settings);
        if (settings.CellsPerTick <= 0 || settings.CellsPerTick > 1 << 22 || !double.IsFinite(settings.MinimumTicksPerSecond) || settings.MinimumTicksPerSecond < 0
            || settings.HistoryCells < 0)
            throw new ArgumentOutOfRangeException(nameof(settings));
        _jobSettings = settings;
        Journal.TrimServer();
    }
    /// <summary>Queues a cell transform. Reads/loads each bounded slice first, then calls edit on the tick
    /// thread and compares the read cells after editing handlers. Successful jobs make one history entry; failures and
    /// cancellation roll back in budgeted slices. The callback must not itself mutate the world. No nested transaction,
    /// Journal=false, DryRun or Unloaded options, and no negative LoadTimeout other than <see cref="Timeout.InfiniteTimeSpan"/>
    /// (no deadline for its tiles, since 0.2.0-dev.32.18). Since 0.2.0-dev.32.16. Since 0.2.0-dev.32.18 slices are whole
    /// engine blocks, so the order in which edit sees cells is unspecified (each cell of the box exactly once); edit must not
    /// depend on it.</summary>
    [TickThreadOnly, RequiresCapability("build.jobs")]
    public static BuildJob StartJob(CellBox box, Func<CellPos, Voxel, Voxel> edit, BuildOptions? options = null)
    {
        Ensure("Build.StartJob");
        if (Lifecycle.Phase is ServerPhase.Stopping or ServerPhase.Idle)
            throw new InvalidOperationException("cannot start a build job while the server is stopping or no server world runs");
        ArgumentNullException.ThrowIfNull(edit);
        if (box.IsEmpty || box.SizeX > 4096 || box.SizeY > 4096 || box.SizeZ > 4096 ||
            (long)box.X + box.SizeX > int.MaxValue || (long)box.Y + box.SizeY > int.MaxValue || (long)box.Z + box.SizeZ > int.MaxValue)
            throw new ArgumentException("job box is empty or its coordinates overflow", nameof(box));
        var o = options ?? BuildOptions.Default;
        // a negative LoadTimeout means nothing, except Timeout.InfiniteTimeSpan: no deadline (since 0.2.0-dev.32.18)
        if (!o.Journal || o.Transaction is not null || (o.Flags & (BuildFlags.Unloaded | BuildFlags.DryRun)) != 0
            || (o.LoadTimeout < TimeSpan.Zero && o.LoadTimeout != Timeout.InfiniteTimeSpan))
            throw new ArgumentException("jobs require their own journal, loaded writes, a nonnegative timeout (or Timeout.InfiniteTimeSpan) " +
                                        "and no dry run", nameof(options));
        EnsurePump();
        var job = new BuildJob(box, edit, o);
        Jobs.Add(job);
        return job;
    }
    // The pump of queued jobs and paced undo/redo (since 0.2.0-dev.32.18), added again in each service-tick generation.
    internal static void EnsurePump()
    {
        if (_jobGeneration == ServiceTick.Generation) return;
        _jobTick?.Dispose(); _jobStop?.Dispose(); Jobs.Clear(); _jobCursor = 0;
        _history = new();
        _jobGeneration = ServiceTick.Generation;
        _jobTick = ServiceTick.Add("kiln.build jobs", PumpJobs);
        // This listener belongs to the service, not the first mod that happened to queue a job.
        var previous = ModContext.CurrentMod;
        ModContext.CurrentMod = null;
        try { _jobStop = Events.On<ServerStoppingEvent>(static _ => EndJobs(), EventPriority.Lowest); }
        finally { ModContext.CurrentMod = previous; }
    }
    private static void EndJobs()
    {
        var pending = Jobs.ToArray();
        Jobs.Clear();
        foreach (var job in pending) job.EndSession();
        EndHistory();
    }
    private static void PumpJobs(in TickInfo tick)
    {
        // Undo/redo first: each paced reversal has its own CellsPerTick a tick, beside the jobs' shared budget.
        RunHistorySteps();
        var budget = _jobSettings.CellsPerTick;
        var paused = _jobSettings.MinimumTicksPerSecond > 0 && tick.WallDeltaMs > 1000 / _jobSettings.MinimumTicksPerSecond;
        var visits = Jobs.Count;
        BuildJob? starved = null;
        while (budget > 0 && visits-- > 0 && Jobs.Count > 0)
        {
            _jobCursor %= Jobs.Count;
            var job = Jobs[_jobCursor];
            // Only the first job a tick sees the whole budget; a block bigger than it may go in parts (CellSlabs).
            var whole = budget >= _jobSettings.CellsPerTick;
            var used = job.Tick(budget, paused, split: whole);
            budget -= used;
            if (job.Completed.IsCompleted) Jobs.RemoveAt(_jobCursor);
            else
            {
                // A leftover too small for this job's next whole block: it goes first next tick, with the whole budget.
                // Otherwise a job that leaves such a leftover every tick (and so is first again every tick) starves it.
                if (used == 0 && !whole) starved ??= job;
                _jobCursor++;
            }
        }
        if (starved is null) return;
        var at = Jobs.IndexOf(starved);
        if (at >= 0) _jobCursor = at;
    }
}

// Walks a box in slices of whole engine blocks (since 0.2.0-dev.32.18). The native writer reads, compares, commits and
// reads back whole blocks (Build.BlockEdge cells per edge, from the native grid), so a slice of one z plane made it do
// each block once per plane. In block order: as many whole block layers (z) as the budget holds, else whole block rows
// (y) of the current layer, else a run of whole blocks (x) of the current row; a block never goes in two slices unless
// the caller allows a split (its whole budget is smaller than the block), and then its cells go in whole planes, rows or
// runs, x fastest. Each slice is a sub-box of the walked box (so within the native bounds of 4096 per axis) and at most
// the budget (at most 4 Mi cells). Shared by jobs and by history reversal (undo, redo, job rollback).
internal sealed class CellSlabs(CellBox box, int edge)
{
    private readonly long _edge = Math.Max(1, edge);
    private readonly int _endX = box.X + box.SizeX, _endY = box.Y + box.SizeY, _endZ = box.Z + box.SizeZ;
    private int _z = box.Z, _y = box.Y, _x = box.X;  // low corner of the current layer, its current row, the row's current block
    private long _inner;                              // cells of the current block a split has done (x fastest in the block)

    /// <summary>Cells in finished slices.</summary>
    public long Done { get; private set; }
    public bool Finished => _z >= _endZ;

    // The first block boundary above v, or end.
    private int Up(int v, int end)
    {
        var floor = v >= 0 ? v / _edge : -((-(long)v + _edge - 1) / _edge);
        return (int)Math.Min((floor + 1) * _edge, end);
    }

    private CellBox Block => new(_x, _y, _z, Up(_x, _endX) - _x, Up(_y, _endY) - _y, Up(_z, _endZ) - _z);

    /// <summary>The next slice, at most <paramref name="budget"/> cells; false when none fits without splitting a block and
    /// <paramref name="split"/> is false (or nothing is left).</summary>
    public bool TryNext(int budget, bool split, out CellBox slice)
    {
        slice = default;
        if (Finished || budget <= 0) return false;
        var block = Block;
        if (_inner > 0)
        {
            if (!split) return false;
            slice = Within(block, _inner, budget);
            return true;
        }
        long cells;
        if (_x == box.X && _y == box.Y)
        {
            // whole layers
            var plane = (long)box.SizeX * box.SizeY;
            var z = _z; cells = 0;
            for (var next = Up(z, _endZ); z < _endZ && cells + plane * (next - z) <= budget; z = next, next = Up(z, _endZ))
                cells += plane * (next - z);
            if (z > _z) { slice = new(box.X, box.Y, _z, box.SizeX, box.SizeY, z - _z); return true; }
        }
        if (_x == box.X)
        {
            // whole rows of the current layer
            var row = (long)box.SizeX * block.SizeZ;
            var y = _y; cells = 0;
            for (var next = Up(y, _endY); y < _endY && cells + row * (next - y) <= budget; y = next, next = Up(y, _endY))
                cells += row * (next - y);
            if (y > _y) { slice = new(box.X, _y, _z, box.SizeX, y - _y, block.SizeZ); return true; }
        }
        // whole blocks of the current row
        var column = (long)block.SizeY * block.SizeZ;
        var x = _x; cells = 0;
        for (var next = Up(x, _endX); x < _endX && cells + column * (next - x) <= budget; x = next, next = Up(x, _endX))
            cells += column * (next - x);
        if (x > _x) { slice = new(_x, _y, _z, x - _x, block.SizeY, block.SizeZ); return true; }
        if (!split) return false;
        slice = Within(block, 0, budget);
        return true;
    }

    /// <summary>Moves past <paramref name="slice"/>, the slice <see cref="TryNext"/> returned.</summary>
    public void Advance(CellBox slice)
    {
        Done += slice.Count;
        var block = Block;
        if (_inner > 0 || slice.Count < block.Count)
        {
            _inner += slice.Count;
            if (_inner < block.Count) return;
            _inner = 0;
            slice = block;
        }
        _x = slice.X + slice.SizeX;
        if (_x < _endX) return;
        _x = box.X; _y = slice.Y + slice.SizeY;
        if (_y < _endY) return;
        _y = box.Y; _z = slice.Z + slice.SizeZ;
    }

    // A split block: the contiguous cells (x fastest) from offset, as whole planes, else rows of one plane, else a run.
    private static CellBox Within(CellBox b, long offset, int budget)
    {
        var plane = (long)b.SizeX * b.SizeY;
        int x = (int)(offset % b.SizeX), y = (int)(offset / b.SizeX % b.SizeY), z = (int)(offset / plane);
        if (x == 0 && y == 0 && budget >= plane) return new(b.X, b.Y, b.Z + z, b.SizeX, b.SizeY, (int)Math.Min(b.SizeZ - z, budget / plane));
        if (x == 0 && budget >= b.SizeX) return new(b.X, b.Y + y, b.Z + z, b.SizeX, Math.Min(b.SizeY - y, budget / b.SizeX), 1);
        return new(b.X + x, b.Y + y, b.Z + z, Math.Min(b.SizeX - x, budget), 1, 1);
    }

    /// <summary>The cells of <paramref name="inner"/> (a box inside <paramref name="outer"/>) out of an array in
    /// <paramref name="outer"/>'s order; the array itself when the boxes are the same.</summary>
    public static T[] Cut<T>(CellBox outer, T[] cells, CellBox inner)
    {
        if (inner == outer) return cells;
        var result = new T[inner.Count];
        var k = 0;
        for (var z = 0; z < inner.SizeZ; z++)
        for (var y = 0; y < inner.SizeY; y++, k += inner.SizeX)
            Array.Copy(cells, outer.Index(inner.X - outer.X, inner.Y - outer.Y + y, inner.Z - outer.Z + z), result, k, inner.SizeX);
        return result;
    }
}
