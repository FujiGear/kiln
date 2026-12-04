// SPDX-License-Identifier: MIT
// Undo and redo of journaled prop removals and placements (since 0.2.0-dev.32.18): the events list the props a reversal
// actually put back and removed. The fake kiln.build table stands in for the engine; what the game does with a put-back
// prop is lab evidence (out/prop-journal).
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class BuildPropJournalTests
{
    private static readonly WorldPosition At = new(32, 52, 32);

    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness(); kiln.Step(2); FakeBuildTable.Reset();
        kiln.Capabilities.Override("build.prop_scale", true);
        return kiln;
    }

    // actors 95001-95099: Build's history lives for the process, so no other test of this suite may use them
    private static BuildOptions Options(uint actor) => new() { Actor = new EntityId(actor) };

    private static async Task<(UndoResult? Result, BuildEditEvent Event)> Reverse(KilnHarness kiln, string owner, bool redo)
    {
        var events = new List<BuildEditEvent>();
        var task = kiln.Run(() =>
        {
            using var on = Events.On<BuildEditEvent>(events.Add);
            return redo ? Build.Redo(owner) : Build.Undo(owner);
        });
        var result = await task;
        return (result, Assert.Single(events));
    }

    [Fact]
    public async Task Undo_and_redo_events_list_the_props_they_put_back_and_removed_by_the_id_each_had()
    {
        using var kiln = Start();
        const string owner = "player:95001";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(95001)));   // entry 1 places x
        Assert.True(kiln.Run(() => Build.RemoveProp(x, Options(95001))));                         // entry 2 removes it

        var (undo2, putBack) = await Reverse(kiln, owner, redo: false);   // x comes back as y
        Assert.Equal(1, undo2!.PropsRestored);
        var y = FakeBuildTable.LastPlaced;
        Assert.NotEqual(x, y);
        Assert.Equal(new[] { y }, putBack.PropsPlaced);
        Assert.Empty(putBack.PropsRemoved);
        Assert.Equal(BuildEditKind.Undo, putBack.Kind);
        Assert.True(putBack.Changed);

        var (undo1, removed) = await Reverse(kiln, owner, redo: false);   // entry 1's undo removes y (it placed x)
        Assert.Equal(1, undo1!.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(y)));
        Assert.Equal(new[] { y }, removed.PropsRemoved);
        Assert.Empty(removed.PropsPlaced);

        var (redo1, placedAgain) = await Reverse(kiln, owner, redo: true); // y comes back as z
        Assert.Equal(1, redo1!.PropsRestored);
        var z = FakeBuildTable.LastPlaced;
        Assert.Equal(new[] { z }, placedAgain.PropsPlaced);
        Assert.Empty(placedAgain.PropsRemoved);

        var (redo2, removedAgain) = await Reverse(kiln, owner, redo: true); // entry 2's redo removes z (it removed x)
        Assert.Equal(1, redo2!.PropsRemoved);
        Assert.Equal(new[] { z }, removedAgain.PropsRemoved);
        Assert.Empty(removedAgain.PropsPlaced);
    }

    [Fact]
    public async Task An_undo_lists_no_prop_it_did_not_remove()
    {
        using var kiln = Start();
        var gone = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(95002)));
        Assert.True(kiln.Run(() => Build.RemoveProp(gone, new BuildOptions { Journal = false })));  // already gone
        var (undo, e) = await Reverse(kiln, "player:95002", redo: false);
        Assert.Equal(0, undo!.PropsRemoved);
        Assert.Empty(e.PropsRemoved);  // before 0.2.0-dev.32.18: [gone]
        Assert.Empty(e.PropsPlaced);
        Assert.False(e.Changed);
    }
}
