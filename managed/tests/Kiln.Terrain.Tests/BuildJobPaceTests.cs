// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

// Since 0.2.0-dev.32.18 a job can have its own pace (BuildOptions.CellsPerTick / MillisecondsPerTick): it runs that pace
// every tick beside the server's shared budget, takes nothing from it and slows no other job. These tests fail on the
// code before it: the two options did not exist, and every job drew from the one shared budget.
[Collection(nameof(BuildGuardTests))]
public sealed class BuildJobPaceTests
{
    private static KilnHarness Start(int cellsPerTick)
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness();
        kiln.Step(2);
        FakeBuildTable.Reset();
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = cellsPerTick, MinimumTicksPerSecond = 0 }));
        return kiln;
    }

    // Steps until every job ended (at most maxTicks); per actor, the cells its writes covered in each tick.
    private static Dictionary<uint, List<long>> Run(KilnHarness kiln, int maxTicks, params BuildJob[] jobs)
    {
        var tick = new Dictionary<uint, long>();
        var perTick = new Dictionary<uint, List<long>>();
        using var handler = kiln.Run(() => Events.On<BuildEditingEvent>(e =>
        {
            if (e.Kind == BuildEditKind.Write) tick[e.Actor.Value] = tick.GetValueOrDefault(e.Actor.Value) + e.Box.Count;
        }));
        for (var i = 0; i < maxTicks && !jobs.All(j => j.Completed.IsCompleted); i++)
        {
            tick.Clear();
            kiln.Step();
            foreach (var actor in perTick.Keys.Union(tick.Keys).ToArray())
            {
                if (!perTick.TryGetValue(actor, out var list)) perTick[actor] = list = Enumerable.Repeat(0L, i).ToList();
                list.Add(tick.GetValueOrDefault(actor));
            }
        }
        Assert.All(jobs, j => Assert.True(j.Completed.IsCompleted, $"job {j.DisplayName} did not end in {maxTicks} ticks"));
        return perTick;
    }

    [Fact]
    public void A_job_with_its_own_pace_runs_it_beside_the_shared_budget_and_slows_no_other_job()
    {
        using var kiln = Start(cellsPerTick: 512);  // one 8x8x8 block a tick for the jobs that share
        var sharedBox = new CellBox(64, 104, 64, 16, 16, 8);    // 4 blocks
        var pacedBox = new CellBox(200, 104, 200, 32, 16, 8);   // 8 blocks
        var shared = kiln.Run(() => Build.StartJob(sharedBox, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93201) }));
        var paced = kiln.Run(() => Build.StartJob(pacedBox, (_, _) => Voxel.Of(4),
            new BuildOptions { Actor = new EntityId(93202), CellsPerTick = 2048 }));
        var perTick = Run(kiln, 20, shared, paced);
        Assert.True(shared.Completed.Result.Succeeded, shared.Completed.Result.Reason);
        Assert.True(paced.Completed.Result.Succeeded, paced.Completed.Result.Reason);
        Assert.Equal([512L, 512, 512, 512], perTick[93201]);   // the shared budget is all the shared job's, as alone
        Assert.Equal([2048L, 2048, 0, 0], perTick[93202]);     // its own pace, not the server's 512
        Assert.All(kiln.Run(() => Build.Read(pacedBox)), v => Assert.Equal(Voxel.Of(4), v));
        Assert.Single(Build.History("player:93202"));           // still one edit
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_pace_has_no_upper_bound_and_bad_values_are_refused_before_anything_is_written()
    {
        using var kiln = Start(cellsPerTick: 512);
        var box = new CellBox(64, 104, 64, 16, 16, 16);  // 8 blocks
        kiln.Run(() =>
        {
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { CellsPerTick = 0 }));
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { CellsPerTick = -5 }));
            foreach (var ms in new[] { 0, -1, double.NaN, double.PositiveInfinity })
                Assert.Throws<ArgumentOutOfRangeException>(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { MillisecondsPerTick = ms }));
        });
        Assert.Equal(0, FakeBuildTable.Commits);
        // int.MaxValue is a valid pace (the server-wide setting stops at 4,194,304; a job's own pace does not)
        var job = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93203), CellsPerTick = int.MaxValue }));
        var perTick = Run(kiln, 5, job);
        Assert.True(job.Completed.Result.Succeeded, job.Completed.Result.Reason);
        Assert.Equal([4096L], perTick[93203]);  // the whole box in the first tick
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_time_pace_stops_between_slices_of_at_most_the_server_budget()
    {
        using var kiln = Start(cellsPerTick: 512);
        var slices = new List<CellBox>();
        using var handler = kiln.Run(() => Events.On<BuildEditingEvent>(e => { if (e.Kind == BuildEditKind.Write) slices.Add(e.Box); }));
        // A pace far below one slice's time: one slice a tick, so four ticks for four blocks.
        var tight = kiln.Run(() => Build.StartJob(new CellBox(64, 104, 64, 16, 16, 8), (_, _) => Voxel.Of(3),
            new BuildOptions { Actor = new EntityId(93204), MillisecondsPerTick = 1e-6 }));
        Assert.Equal([512L, 512, 512, 512], Run(kiln, 10, tight)[93204]);
        // A pace far above the work, with no CellsPerTick: the whole job in one tick, still in slices of at most 512.
        slices.Clear();
        var loose = kiln.Run(() => Build.StartJob(new CellBox(200, 104, 200, 16, 16, 8), (_, _) => Voxel.Of(4),
            new BuildOptions { Actor = new EntityId(93205), MillisecondsPerTick = 600_000 }));
        Assert.Equal([2048L], Run(kiln, 10, loose)[93205]);
        Assert.Equal(4, slices.Count);
        Assert.All(slices, s => Assert.Equal(512, s.Count));
        Assert.True(tight.Completed.Result.Succeeded && loose.Completed.Result.Succeeded);
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_time_pace_is_not_capped_by_a_server_budget_smaller_than_a_block()
    {
        using var kiln = Start(cellsPerTick: 100);  // under one 512-cell block: the shared jobs split blocks
        var slices = new List<CellBox>();
        using var handler = kiln.Run(() => Events.On<BuildEditingEvent>(e => { if (e.Kind == BuildEditKind.Write) slices.Add(e.Box); }));
        var job = kiln.Run(() => Build.StartJob(new CellBox(64, 104, 64, 16, 16, 8), (_, _) => Voxel.Of(3),
            new BuildOptions { Actor = new EntityId(93207), MillisecondsPerTick = 600_000 }));
        Assert.Equal([2048L], Run(kiln, 10, job)[93207]);  // the whole job in its first tick
        Assert.All(slices, s => Assert.Equal(512, s.Count));  // in whole blocks, none split
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_job_with_its_own_pace_still_pauses_when_the_server_tick_rate_is_low()
    {
        FakeBuildTable.Use();
        using var kiln = new KilnHarness(new KilnHarnessOptions { WallDeltaMs = 200 });  // 5 Hz
        kiln.Step(2); FakeBuildTable.Reset();
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = 512, MinimumTicksPerSecond = 10 }));
        var box = new CellBox(64, 104, 64, 16, 16, 8);
        var cells = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { CellsPerTick = 4096 }));
        var time = kiln.Run(() => Build.StartJob(box.Offset(new CellPos(0, 0, 64)), (_, _) => Voxel.Of(3), new BuildOptions { MillisecondsPerTick = 600_000 }));
        kiln.Step(2);
        Assert.Equal(BuildJobState.Paused, cells.Progress.State);
        Assert.Equal(BuildJobState.Paused, time.Progress.State);
        Assert.Equal(0, FakeBuildTable.Commits);
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = 512, MinimumTicksPerSecond = 0 }));
        kiln.StepUntil(() => cells.Completed.IsCompleted && time.Completed.IsCompleted, 10);
        Assert.True(cells.Completed.Result.Succeeded && time.Completed.Result.Succeeded);
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_canceled_job_rolls_back_at_its_own_pace()
    {
        using var kiln = Start(cellsPerTick: 512);
        var box = new CellBox(64, 104, 64, 16, 16, 32);  // 16 blocks, 8192 cells
        var job = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93206), CellsPerTick = 4096 }));
        kiln.Step();
        Assert.Equal(4096, job.Progress.CellsProcessed);
        kiln.Run(job.Cancel);
        var ticks = kiln.StepUntil(() => job.Completed.IsCompleted, 20);
        Assert.True(job.Completed.Result.Canceled);
        Assert.True(job.Completed.Result.RollbackComplete, job.Completed.Result.Reason);
        Assert.True(ticks <= 2, $"a rollback of 4096 cells at 4096 a tick took {ticks} ticks (the server's 512 would take 8)");
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Air, v));
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    // Since the rel3218 merge (kap-timeouts) a job's LoadTimeout may be Timeout.InfiniteTimeSpan: no deadline for its
    // tiles. Own-paced jobs (by cells and by time) wait for missing tiles without an end, then finish, and a hold still
    // keeps a finished job open until it is disposed. Fails on kb-jobs' code before that merge: StartJob refused the
    // infinite timeout as a negative one (ArgumentException at the first StartJob).
    [Fact]
    public void Own_paced_and_held_jobs_wait_for_tiles_without_an_end_under_an_infinite_timeout()
    {
        using var kiln = Start(cellsPerTick: 512);
        var box = new CellBox(64, 104, 64, 8, 8, 8);  // one block
        var cells = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3),
            new BuildOptions { Actor = new EntityId(93208), CellsPerTick = 4096, LoadTimeout = Timeout.InfiniteTimeSpan }));
        var time = kiln.Run(() => Build.StartJob(box.Offset(new CellPos(0, 0, 64)), (_, _) => Voxel.Of(3),
            new BuildOptions { Actor = new EntityId(93209), MillisecondsPerTick = 600_000, LoadTimeout = Timeout.InfiniteTimeSpan }));
        var hold = kiln.Run(cells.Hold);
        FakeBuildTable.Loaded = false;
        kiln.Step(5);
        Assert.All(new[] { cells, time }, j =>
        {
            Assert.Equal(BuildJobState.Waiting, j.Progress.State);
            Assert.False(j.Completed.IsCompleted);
        });
        FakeBuildTable.Loaded = true;
        kiln.StepUntil(() => time.Completed.IsCompleted, 10);
        Assert.True(time.Completed.Result.Succeeded, time.Completed.Result.Reason);
        kiln.Step(2);
        Assert.False(cells.Completed.IsCompleted);  // its cells are done; the hold keeps it open
        Assert.Equal(box.Count, cells.Progress.CellsProcessed);
        Assert.Contains("1 hold", cells.Progress.Reason);
        hold.Dispose();
        kiln.StepUntil(() => cells.Completed.IsCompleted, 5);
        Assert.True(cells.Completed.Result.Succeeded, cells.Completed.Result.Reason);
        Assert.Single(Build.History("player:93208"));
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }
}

// Since 0.2.0-dev.32.18 BuildJob.Hold keeps a job's edit open after its cells are written, so the caller's later calls
// with job.Options join its one history entry. Fails on the code before it: Hold did not exist, and the job committed
// its transaction in the tick its last cells were written, so a later call with job.Options threw.
[Collection(nameof(BuildGuardTests))]
public sealed class BuildJobHoldTests
{
    private static readonly CellBox Box = new(64, 104, 64, 8, 8, 8);  // one block: written in the first tick

    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness();
        kiln.Step(2);
        FakeBuildTable.Reset();
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = 512, MinimumTicksPerSecond = 0 }));
        return kiln;
    }

    [Fact]
    public async Task Calls_on_later_ticks_join_a_held_job_and_it_commits_once_every_hold_is_released()
    {
        using var kiln = Start();
        const string owner = "player:93301";
        var tree = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(40, 52, 40), options: new BuildOptions { Journal = false }));
        var job = kiln.Run(() => Build.StartJob(Box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93301) }));
        var first = kiln.Run(job.Hold);
        kiln.Step(2);
        Assert.Equal(Box.Count, job.Progress.CellsProcessed);  // the cells are done
        Assert.False(job.Completed.IsCompleted);
        Assert.Equal(BuildJobState.Waiting, job.Progress.State);
        Assert.Contains("1 hold", job.Progress.Reason);
        // paced calls of the caller's own, on later ticks
        Assert.True(kiln.Run(() => Build.RemoveProp(tree, job.Options)));
        kiln.Step();
        var placed = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(42, 52, 40), options: job.Options));
        kiln.Step();
        Assert.Empty(Build.History(owner));
        var second = kiln.Run(job.Hold);
        first.Dispose();
        first.Dispose();  // idempotent: releases once
        kiln.Step();
        Assert.False(job.Completed.IsCompleted);
        Assert.Contains("1 hold", job.Progress.Reason);
        await Task.Run(second.Dispose);  // any thread; the job finishes on the next tick
        kiln.Step();
        Assert.True(job.Completed.IsCompleted);
        Assert.True(job.Completed.Result.Succeeded, job.Completed.Result.Reason);
        var entry = Assert.Single(Build.History(owner));
        Assert.Equal(job.Completed.Result.JournalId, entry.Id);
        Assert.Equal(1, entry.PropsRemoved);
        Assert.Equal(1, entry.PropsPlaced);
        Assert.True(entry.Cells > 0);
        Assert.NotNull(kiln.Run(() => Build.Prop(placed)));
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => job.Hold()));  // completed: a hold can't reopen it
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void Cancel_rolls_back_a_held_job_with_its_joined_calls_and_refuses_new_holds()
    {
        using var kiln = Start();
        var job = kiln.Run(() => Build.StartJob(Box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93302) }));
        var hold = kiln.Run(job.Hold);
        kiln.Step(2);
        var placed = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(40, 52, 40), options: job.Options));
        kiln.Run(job.Cancel);
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => job.Hold()));
        kiln.StepUntil(() => job.Completed.IsCompleted, 20);  // a rollback never waits for holds
        Assert.True(job.Completed.Result.Canceled);
        Assert.True(job.Completed.Result.RollbackComplete, job.Completed.Result.Reason);
        Assert.Null(kiln.Run(() => Build.Prop(placed)));
        Assert.All(kiln.Run(() => Build.Read(Box)), v => Assert.Equal(Voxel.Air, v));
        Assert.Empty(Build.History("player:93302"));
        hold.Dispose();  // after the end: nothing happens
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }

    [Fact]
    public void A_hold_never_released_ends_with_the_jobs_own_mod_unloading_or_the_server_stopping()
    {
        using var kiln = Start();
        var mod = kiln.Load<TerrainFixture>(new ModManifest("build-job-leaky-hold"));
        kiln.Step(2);
        var own = kiln.As(mod, () => Build.StartJob(Box, (_, _) => Voxel.Of(3)));
        _ = kiln.As(mod, own.Hold);  // the job's own mod: never disposed
        kiln.Step(3);
        Assert.False(own.Completed.IsCompleted);
        kiln.Unload(mod, checkCollected: false);  // cancels the job, as for any job of an unloading mod
        kiln.StepUntil(() => own.Completed.IsCompleted, 10);
        Assert.True(own.Completed.Result.Canceled);
        Assert.True(own.Completed.Result.RollbackComplete, own.Completed.Result.Reason);
        var kilns = kiln.Run(() => Build.StartJob(Box.Offset(new CellPos(0, 0, 64)), (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93304) }));
        _ = kiln.Run(kilns.Hold);  // no mod at all: never disposed
        kiln.Step(3);
        Assert.False(kilns.Completed.IsCompleted);
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
        kiln.Stop();  // the server stopping ends every job
        Assert.True(kilns.Completed.IsCompleted);
        Assert.Contains("server", kilns.Completed.Result.Reason);
    }

    [Fact]
    public void Another_mods_hold_is_released_when_that_mod_unloads()
    {
        using var kiln = Start();
        var holder = kiln.Load<TerrainFixture>(new ModManifest("build-job-holder"));
        kiln.Step(2);
        var job = kiln.Run(() => Build.StartJob(Box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93303) }));
        _ = kiln.As(holder, job.Hold);
        kiln.Step(3);
        Assert.False(job.Completed.IsCompleted);
        kiln.Unload(holder, checkCollected: false);
        kiln.StepUntil(() => job.Completed.IsCompleted, 5);
        Assert.True(job.Completed.Result.Succeeded, job.Completed.Result.Reason);
        Assert.Single(Build.History("player:93303"));
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }
}
