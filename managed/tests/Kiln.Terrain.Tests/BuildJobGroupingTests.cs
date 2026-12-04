// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class BuildJobGroupingTests
{
    [Fact]
    public void A_jobs_explicit_options_group_props_with_cells_and_cancel_rolls_back_both()
    {
        FakeBuildTable.Use();
        using var kiln = new KilnHarness();
        kiln.Step(2); FakeBuildTable.Reset();
        kiln.Run(() => Build.ConfigureJobs(new BuildJobSettings { CellsPerTick = 2, MinimumTicksPerSecond = 0 }));
        var box = new CellBox(64, 104, 64, 6, 1, 1);
        var job = kiln.Run(() => Build.StartJob(box, (_, _) => Voxel.Of(3), new BuildOptions { Actor = new EntityId(92006) }));
        var options = job.Options;
        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: options));
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => options.Transaction!.Commit()));
        kiln.Step();
        kiln.Run(job.Cancel);
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => Build.Write(box, new Voxel[6], options)));
        kiln.StepUntil(() => job.Completed.IsCompleted, 20);
        Assert.True(job.Completed.Result.RollbackComplete);
        Assert.Null(kiln.Run(() => Build.Prop(prop)));
        Assert.All(kiln.Run(() => Build.Read(box)), v => Assert.Equal(Voxel.Air, v));
        Assert.Empty(Build.History("player:92006"));
    }
}
