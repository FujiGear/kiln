// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>One server-wide job budget, shared by every mod and job. Since 0.2.0-dev.32.16.</summary>
public sealed record BuildJobSettings
{
    /// <summary>Maximum cells processed (including rollback) each tick. Default 8192.</summary>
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
public sealed class BuildJob
{
    private readonly CellBox _box;
    private Func<CellPos, Voxel, Voxel>? _edit;
    private readonly BuildTransaction _transaction;
    private readonly ModContext? _mod;
    private readonly TaskCompletionSource<BuildJobResult> _completed = new();
    private JournalReversal? _rollback;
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
    internal int Tick(int budget, bool paused)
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
            if (_rollbackRequested && _rollback is null) _rollback = new(_transaction.Entry);
            if (_cancel && _rollback is null) BeginRollback("canceled");
            if (paused) { _loadingSince = null; Set(BuildJobState.Paused, "server tick rate is below the configured minimum"); return 0; }
            if (_rollback is not null)
            {
                Set(BuildJobState.RollingBack, _reason);
                var count = _rollback.Step(budget);
                if (_rollback.Done) Finish(false, _rollback.Result.Complete);
                else if (count == 0 && TileWaitExpired())
                { _reason += _rollback.WaitingForWater ? "; rollback water did not become ready in time" : "; rollback voxel tiles did not stream in in time"; Finish(false, false); }
                else if (count > 0) _loadingSince = null;
                return count;
            }
            if (_offset == _box.Count) { Finish(true, true); return 0; }
            var (box, _, count0) = Build.JobSlice(_box, _offset, budget);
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
            for (var i = 0; i < after.Length; i++)
            {
                after[i] = _edit!(new CellPos(box.X + i % box.SizeX, box.Y + i / box.SizeX, box.Z), before[i]);
                any |= mask[i] = after[i] != before[i];
            }
            // A kernel or an editing handler can request cancel. Do not start another slice after the request.
            if (_cancel) { BeginRollback("canceled"); return count0; }
            // Address only the cells the kernel changed: a native write takes every addressed cell out of the transient
            // journal (or makes it this session's), which an unchanged cell must not be. A slice with no change writes nothing.
            var result = any ? Build.WriteIfUnchanged(box, after, before, _transaction.Options, mask)
                : new BuildResult(0, 0, true, false, box, 0, BuildRefusal.None);
            _offset += count0; _changed += result.CellsChanged;
            Set(BuildJobState.Running, "");
            if (result.Refused || !result.Verified || result.Refusal == BuildRefusal.DryRun)
                BeginRollback(result.Reason ?? "the write was not verified (or was a dry run)");
            else if (_cancel) BeginRollback("canceled");
            else if (_offset == _box.Count && !_transaction.PendingWater) Finish(true, true);
            _loadingSince = null;
            return count0;
        }
        catch (Exception e)
        {
            if (_rollback is null) BeginRollback(e.Message);
            else { _reason += "; rollback: " + e.Message; Finish(false, false); }
            return budget; // charge attempted work even if a kernel/write threw
        }
        finally { ModContext.CurrentMod = previous; }
    }
    private bool TileWaitExpired()
    {
        // Timeout.InfiniteTimeSpan is no deadline, as for Build.Load and the edits that wait through it (since
        // 0.2.0-dev.32.18; before, StartJob refused it as a negative timeout)
        if (_transaction.Options.LoadTimeout == Timeout.InfiniteTimeSpan) return false;
        var now = DateTime.UtcNow;
        _loadingSince ??= now;
        return now - _loadingSince.Value >= _transaction.Options.LoadTimeout;
    }
    private void Set(BuildJobState state, string reason) => Progress = new(_box.Count, _offset, _changed, state, reason)
        { NotUndoable = _notUndoable.Length > 0, NotUndoableReason = _notUndoable };
    private void BeginRollback(string reason)
    {
        _reason = reason;
        _transaction.Seal();
        _edit = null; // never retain/call a mod's kernel after cancellation or unload
        _rollbackRequested = true;
        // Joined water calls append their successful slices when their async scope ends. Constructing the reversal
        // earlier would capture a zero water-patch count and silently omit those writes from rollback.
        if (!_transaction.PendingWater) _rollback = new(_transaction.Entry);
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
    /// <summary>Queues a cell transform, x fastest. Reads/loads each bounded slice first, then calls edit on the tick
    /// thread and compares the read cells after editing handlers. Successful jobs make one history entry; failures and
    /// cancellation roll back in budgeted slices. The callback must not itself mutate the world. No nested transaction,
    /// Journal=false, DryRun or Unloaded options, and no negative LoadTimeout other than <see cref="Timeout.InfiniteTimeSpan"/>
    /// (no deadline for its tiles, since 0.2.0-dev.32.18). Since 0.2.0-dev.32.16.</summary>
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
        if (_jobGeneration != ServiceTick.Generation)
        {
            _jobTick?.Dispose(); _jobStop?.Dispose(); Jobs.Clear(); _jobCursor = 0;
            _jobGeneration = ServiceTick.Generation;
            _jobTick = ServiceTick.Add("kiln.build jobs", PumpJobs);
            // This listener belongs to the service, not the first mod that happened to queue a job.
            var previous = ModContext.CurrentMod;
            ModContext.CurrentMod = null;
            try { _jobStop = Events.On<ServerStoppingEvent>(static _ => EndJobs(), EventPriority.Lowest); }
            finally { ModContext.CurrentMod = previous; }
        }
        var job = new BuildJob(box, edit, o);
        Jobs.Add(job);
        return job;
    }
    private static void EndJobs()
    {
        var pending = Jobs.ToArray();
        Jobs.Clear();
        foreach (var job in pending) job.EndSession();
    }
    private static void PumpJobs(in TickInfo tick)
    {
        var budget = _jobSettings.CellsPerTick;
        var paused = _jobSettings.MinimumTicksPerSecond > 0 && tick.WallDeltaMs > 1000 / _jobSettings.MinimumTicksPerSecond;
        var visits = Jobs.Count;
        while (budget > 0 && visits-- > 0 && Jobs.Count > 0)
        {
            _jobCursor %= Jobs.Count;
            var job = Jobs[_jobCursor];
            budget -= job.Tick(budget, paused);
            if (job.Completed.IsCompleted) Jobs.RemoveAt(_jobCursor);
            else _jobCursor++;
        }
    }
    // Contiguous array slices, at most one z plane and 4096 cells per axis (native write bounds). Shared with reversal.
    internal static (CellBox Box, int Offset, int Count) JobSlice(CellBox box, long offset, int budget)
    {
        var x = (int)(offset % box.SizeX);
        var y = (int)(offset / box.SizeX % box.SizeY);
        var z = (int)(offset / box.SizeX / box.SizeY);
        var nx = Math.Min(Math.Min(box.SizeX - x, budget), 4096);
        var ny = x == 0 && nx == box.SizeX ? Math.Min(Math.Min(box.SizeY - y, budget / nx), 4096) : 1;
        return (new CellBox(box.X + x, box.Y + y, box.Z + z, nx, ny, 1), (int)offset, nx * ny);
    }
}
