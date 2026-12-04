// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

// Since 0.2.0-dev.32.18 a job slices its box in whole engine blocks (the fake grid reports 8 cells per edge, as the native
// one does): each block is read, compared and committed once, a slice grows in z up to the budget, and rollback goes
// back per slice. The order in which the kernel sees cells is unspecified; each cell is seen once.
[Collection(nameof(BuildGuardTests))]
public sealed class BuildJobSlabTests
{
    private const int B = FakeBuildTable.Block;

    private static KilnHarness Start(int cellsPerTick)
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness();
        kiln.Step(2);
        FakeBuildTable.Reset();
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = cellsPerTick, MinimumTicksPerSecond = 0 }));
        return kiln;
    }

    private static int Floor(int v) => (int)Math.Floor(v / (double)B);

    // The distinct engine blocks a box covers.
    private static int BlocksOf(CellBox box) =>
        (Floor(box.X + box.SizeX - 1) - Floor(box.X) + 1) * (Floor(box.Y + box.SizeY - 1) - Floor(box.Y) + 1) *
        (Floor(box.Z + box.SizeZ - 1) - Floor(box.Z) + 1);

    // Each face of a slice lies on a block boundary or on the job box's own face.
    private static void AssertBlockAligned(CellBox slice, CellBox job)
    {
        static bool On(int v, int jobFace) => v == jobFace || v % B == 0;
        Assert.True(On(slice.X, job.X) && On(slice.Y, job.Y) && On(slice.Z, job.Z), $"slice {slice} starts inside a block");
        var end = slice.End; var jobEnd = job.End;
        Assert.True(On(end.X, jobEnd.X) && On(end.Y, jobEnd.Y) && On(end.Z, jobEnd.Z), $"slice {slice} ends inside a block");
    }

    private sealed record Run(BuildJob Job, List<CellBox> Slices, Dictionary<CellPos, int> Seen, int Ticks);

    private static Run RunJob(KilnHarness kiln, CellBox box, Func<CellPos, Voxel, Voxel> edit, uint actor, int maxTicks = 200)
    {
        var slices = new List<CellBox>();
        var seen = new Dictionary<CellPos, int>();
        using var handler = kiln.Run(() => Events.On<BuildEditingEvent>(e => { if (e.Kind == BuildEditKind.Write) slices.Add(e.Box); }));
        var job = kiln.Run(() => Build.StartJob(box, (p, v) => { seen[p] = seen.GetValueOrDefault(p) + 1; return edit(p, v); },
            new BuildOptions { Actor = new EntityId(actor) }));
        var ticks = kiln.StepUntil(() => job.Completed.IsCompleted, maxTicks);
        return new(job, slices, seen, ticks);
    }

    [Fact]
    public void An_aligned_job_commits_each_engine_block_once_in_slices_that_grow_in_z_up_to_the_budget()
    {
        using var kiln = Start(cellsPerTick: 16 * 16 * 32);
        var box = new CellBox(64, 104, 64, 16, 16, 64);  // 2 x 2 x 8 blocks above the fake's ground
        var run = RunJob(kiln, box, (_, _) => Voxel.Of(3), 93001);
        Assert.True(run.Job.Completed.Result.Succeeded, run.Job.Completed.Result.Reason);
        Assert.Equal(box.Count, run.Job.Progress.CellsProcessed);
        // two slices of four block layers each, not 64 one-plane slices
        Assert.Equal([new CellBox(64, 104, 64, 16, 16, 32), new CellBox(64, 104, 96, 16, 16, 32)], run.Slices);
        Assert.Equal(2, run.Ticks);
        Assert.Equal(BlocksOf(box), FakeBuildTable.BlockCommits);
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Of(3), v));
    }

    [Fact]
    public void An_odd_box_off_the_block_grid_is_sliced_in_whole_blocks_and_each_cell_is_seen_once()
    {
        using var kiln = Start(cellsPerTick: 4096);
        var box = new CellBox(61, 101, 59, 21, 13, 19);  // ends 82, 114, 78: no face on the block grid
        var run = RunJob(kiln, box, (_, _) => Voxel.Of(5), 93002);
        Assert.True(run.Job.Completed.Result.Succeeded, run.Job.Completed.Result.Reason);
        Assert.Equal(box.Count, run.Seen.Count);
        Assert.All(run.Seen, kv => { Assert.True(box.Contains(kv.Key)); Assert.Equal(1, kv.Value); });
        foreach (var s in run.Slices)
        {
            AssertBlockAligned(s, box);
            Assert.True(s.Count <= 4096, $"slice {s} is over the budget");
        }
        Assert.Equal(box.Count, run.Slices.Sum(s => s.Count));
        // every block of the box is committed exactly once (4 x 3 x 3 blocks)
        Assert.Equal(36, BlocksOf(box));
        Assert.Equal(36, FakeBuildTable.BlockCommits);
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Of(5), v));
    }

    [Fact]
    public void A_budget_smaller_than_a_block_splits_the_block_but_never_crosses_it()
    {
        using var kiln = Start(cellsPerTick: 100);
        var box = new CellBox(60, 104, 64, 12, 8, 8);  // a 4-wide clipped block, then a whole one
        var run = RunJob(kiln, box, (_, _) => Voxel.Of(6), 93003);
        Assert.True(run.Job.Completed.Result.Succeeded, run.Job.Completed.Result.Reason);
        Assert.Equal(box.Count, run.Seen.Count);
        Assert.All(run.Seen.Values, n => Assert.Equal(1, n));
        foreach (var s in run.Slices)
        {
            Assert.True(s.Count <= 100, $"slice {s} is over the budget");
            Assert.True(Floor(s.X) == Floor(s.End.X - 1) && Floor(s.Y) == Floor(s.End.Y - 1) && Floor(s.Z) == Floor(s.End.Z - 1),
                $"slice {s} crosses a block");
        }
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Of(6), v));
    }

    [Fact]
    public void Cancel_rolls_back_whole_slices_and_commits_each_written_block_once_more()
    {
        using var kiln = Start(cellsPerTick: 4096);
        var box = new CellBox(64, 104, 64, 16, 16, 32);  // 2 x 2 x 4 blocks; one slice is two block layers
        var job = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(93004) }));
        kiln.Step();
        Assert.Equal(4096, job.Progress.CellsProcessed);
        Assert.Equal(8, FakeBuildTable.BlockCommits);
        FakeBuildTable.ResetCounts();
        kiln.Run(job.Cancel);
        kiln.StepUntil(() => job.Completed.IsCompleted, 20);
        Assert.True(job.Completed.Result.Canceled);
        Assert.True(job.Completed.Result.RollbackComplete, job.Completed.Result.Reason);
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Air, v));
        // the rollback reverses the written slice in whole blocks too: 8 blocks, once each (by planes it was 64)
        Assert.Equal(8, FakeBuildTable.BlockCommits);
        Assert.All(FakeBuildTable.WriteBoxes, w => AssertBlockAligned(w, box));
        Assert.Empty(Build.History("player:93004"));
    }

    [Fact]
    public void A_kernel_failure_part_way_rolls_back_every_written_slice()
    {
        using var kiln = Start(cellsPerTick: 2048);
        var box = new CellBox(64, 104, 64, 16, 16, 24);  // three slices of one block layer
        var run = RunJob(kiln, box, (p, _) => p.Z >= 80 ? throw new Exception("kernel failed") : Voxel.Of(4), 93005);
        Assert.False(run.Job.Completed.Result.Succeeded);
        Assert.Contains("kernel failed", run.Job.Completed.Result.Reason);
        Assert.True(run.Job.Completed.Result.RollbackComplete, run.Job.Completed.Result.Reason);
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Air, v));
    }

    [Fact]
    public void The_budget_keeps_its_bounds_and_gains_no_new_cap()
    {
        using var kiln = Start(cellsPerTick: 8192);
        kiln.Run(() =>
        {
            Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = 1 << 22, MinimumTicksPerSecond = 0 });
            Assert.Equal(1 << 22, Build.JobSettings.CellsPerTick);
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = (1 << 22) + 1 }));
        });
        // a whole 4 Mi-cell budget goes into one slice of whole block layers (here the whole box at once)
        var box = new CellBox(64, 104, 64, 64, 32, 64);
        var run = RunJob(kiln, box, (_, _) => Voxel.Of(3), 93006);
        Assert.True(run.Job.Completed.Result.Succeeded, run.Job.Completed.Result.Reason);
        Assert.Equal([box], run.Slices);
        Assert.Equal(1, run.Ticks);
        Assert.Equal(BlocksOf(box), FakeBuildTable.BlockCommits);
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings()));
    }
}
