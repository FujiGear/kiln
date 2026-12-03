// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class BuildHistoryTests
{
    private static readonly CellBox Box = new(64, 104, 64, 2, 1, 1);
    private static BuildOptions Options(uint actor) => new() { Actor = new EntityId(actor) };

    [Fact]
    public void An_owners_edits_do_not_evict_another_owners_history()
    {
        FakeBuildTable.Use();
        using var kiln = new KilnHarness();
        kiln.Step(2);
        FakeBuildTable.Reset();
        kiln.Run(() =>
        {
            Build.Write(Box, [Voxel.Of(2), Voxel.Of(2)], Options(91001));
            for (var i = 0; i < 65; i++)
                Build.Write(Box, [Voxel.Of((byte)(3 + i)), Voxel.Of((byte)(3 + i))], Options(91002));
            Assert.Single(Build.History("player:91001"));
            Assert.Equal(64, Build.History("player:91002").Count);
        });
    }

    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness(); kiln.Step(2); FakeBuildTable.Reset();
        return kiln;
    }

    [Fact]
    public async Task A_transaction_groups_overlapping_cells_and_props_and_replays_actual_changes_only()
    {
        using var kiln = Start();
        const string owner = "player:91003";
        EntityId prop = default;
        var tx = kiln.Run(() =>
        {
            var t = Build.BeginTransaction(new BuildOptions { Actor = new EntityId(91003), Label = "group" });
            Build.Write(Box, [Voxel.Of(2), Voxel.Of(2)], t.Options);
            Build.Write(Box, [Voxel.Of(3), Voxel.Of(3)], t.Options);
            prop = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Assert.Empty(Build.History(owner));
            t.Commit(); t.Dispose();
            return t;
        });
        Assert.Single(Build.History(owner));
        Assert.True(tx.JournalId > 0);
        kiln.Run(() => Build.Write(Box with { SizeX = 1 }, [Voxel.Of(2)], new BuildOptions { Journal = false }));
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, undo!.CellsKept); // final value was 3, so a later 2 must NOT revert to air
        Assert.Null(kiln.Run(() => Build.Prop(prop)));
        Assert.Equal(new[] { Voxel.Of(2), Voxel.Air }, kiln.Run(() => Build.Read(Box)));
        Assert.Single(Build.RedoHistory(owner));
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.Equal(1, redo!.CellsRestored);
        Assert.Equal(1, redo.PropsRestored);
        Assert.Equal(new[] { Voxel.Of(2), Voxel.Of(3) }, kiln.Run(() => Build.Read(Box)));
        Assert.Null(kiln.Run(() => Build.Prop(prop))); // recreation has a NEW identity
        await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(new[] { Voxel.Of(2), Voxel.Air }, kiln.Run(() => Build.Read(Box)));
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => Build.Write(Box, [Voxel.Air, Voxel.Air], tx.Options)));
    }

    [Fact]
    public async Task Redo_preserves_later_cells_and_props_and_only_its_owner_clears_the_stack()
    {
        using var kiln = Start();
        var options = Options(91004);
        const string owner = "player:91004";
        kiln.Run(() => Build.Write(Box, [Voxel.Of(3), Voxel.Of(3)], options));
        await kiln.Run(() => Build.Undo(owner));
        kiln.Run(() => Build.Write(Box with { SizeX = 1 }, [Voxel.Of(9)], Options(91005)));
        var r = await kiln.Run(() => Build.Redo(owner));
        Assert.Equal(1, r!.CellsKept);
        Assert.Equal(new[] { Voxel.Of(9), Voxel.Of(3) }, kiln.Run(() => Build.Read(Box)));
        await kiln.Run(() => Build.Undo(owner));
        kiln.Run(() => Build.Write(Box with { SizeX = 1 }, [Voxel.Of(7)], new BuildOptions { Actor = options.Actor, Journal = false }));
        Assert.Empty(Build.RedoHistory(owner));

        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: options));
        FakeBuildTable.MoveProp(prop);
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.False(undo!.Complete);
        Assert.NotNull(kiln.Run(() => Build.Prop(prop)));
    }

    [Fact]
    public void History_depth_bounds_entries_and_cells_per_owner_but_keeps_an_oversized_newest()
    {
        using var kiln = Start();
        const string owner = "player:91006";
        kiln.Run(() =>
        {
            Build.ConfigureHistory(new BuildHistoryDepth { Entries = 2, Cells = 4 }, owner);
            Assert.Equal(2, Build.HistoryDepth(owner).Entries);
            for (byte i = 1; i <= 3; i++) Build.Write(Box, [Voxel.Of(i), Voxel.Of(i)], Options(91006));
            Assert.Equal(2, Build.History(owner).Count);
            var newest = Build.History(owner)[0].Id;
            Build.ConfigureHistory(new BuildHistoryDepth { Entries = 10, Cells = 1 }, owner);
            Assert.Equal(newest, Assert.Single(Build.History(owner)).Id);
            Build.Write(Box, [Voxel.Of(8), Voxel.Of(8)], Options(91006));
            // As before 0.2.0-dev.32.16: the newest entry is never evicted by the cell bound (a big paste stays undoable).
            var first = Assert.Single(Build.History(owner)).Id;
            Build.Write(Box, [Voxel.Of(9), Voxel.Of(9)], Options(91006));
            Assert.True(Assert.Single(Build.History(owner)).Id > first); // the older one goes, the newest stays
            Build.ConfigureHistory(new BuildHistoryDepth { Entries = 0, Cells = 1 }, owner);
            Assert.Empty(Build.History(owner));
            Assert.Throws<ArgumentOutOfRangeException>(() => Build.ConfigureHistory(new BuildHistoryDepth { Entries = -1 }, owner));
            using var tx = Build.BeginTransaction(Options(91007));
            Assert.Throws<InvalidOperationException>(() => Build.Write(Box, [Voxel.Air, Voxel.Air], new BuildOptions { Transaction = tx }));
            Assert.Throws<ArgumentException>(() => Build.BeginTransaction(new BuildOptions { Journal = false }));
        });
    }

    [Fact]
    public async Task Undo_does_not_call_the_writer_when_every_cell_is_already_restored()
    {
        using var kiln = Start();
        kiln.Run(() => Build.Write(Box, [Voxel.Of(3), Voxel.Of(3)], Options(91008)));
        kiln.Run(() => Build.Write(Box, [Voxel.Air, Voxel.Air], new BuildOptions { Journal = false }));
        FakeBuildTable.FailWrites = true;
        var undo = await kiln.Run(() => Build.Undo("player:91008"));
        Assert.Equal(0, undo!.CellsRestored);
        Assert.True(undo.Complete);
    }

    [Fact]
    public async Task Redo_events_report_cell_only_changes_to_observers()
    {
        using var kiln = Start();
        kiln.Run(() => Build.Write(Box, [Voxel.Of(3), Voxel.Of(3)], Options(91009)));
        await kiln.Run(() => Build.Undo("player:91009"));
        var events = new List<BuildEditEvent>();
        var redo = kiln.Run(() =>
        {
            using var listener = Events.On<BuildEditEvent>(events.Add);
            return Build.Redo("player:91009");
        });
        await redo;
        var changed = Assert.Single(events);
        Assert.Equal(BuildEditKind.Redo, changed.Kind);
        Assert.True(changed.Changed);
    }

    [Fact]
    public void Undo_refusals_stay_on_the_returned_task_as_before()
    {
        using var kiln = Start();
        // off the tick thread: Undo/UndoEntry were async before 0.2.0-dev.32.16, so the refusal faulted the task
        var undo = Build.Undo("player:91010");
        var entry = Build.UndoEntry(12345);
        var redo = Build.Redo("player:91010");
        Assert.True(undo.IsFaulted);
        Assert.True(entry.IsFaulted);
        Assert.True(redo.IsFaulted);
    }

    [Fact]
    public async Task Undo_removes_a_placed_prop_whose_state_was_not_readable_at_placement()
    {
        using var kiln = Start();
        FakeBuildTable.HidePropInfo = true;
        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: Options(91011)));
        FakeBuildTable.HidePropInfo = false;
        var undo = await kiln.Run(() => Build.Undo("player:91011"));
        Assert.Equal(1, undo!.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(prop)));
    }
}
