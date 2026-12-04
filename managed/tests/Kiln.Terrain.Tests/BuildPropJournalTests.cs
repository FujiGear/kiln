// SPDX-License-Identifier: MIT
// Undo and redo of journaled prop removals and placements (since 0.2.0-dev.32.18): a removed prop comes back at the scale
// it had (also one Kiln never set, such as a scattered prop's random size) and with the state another service keeps on it
// (a loot chest's policy in production; MemStatePatch here), and the events list the props a reversal actually put back
// and removed. The fake kiln.build table stands in for the engine (FakeBuildTable.TemplateScales: the
// templates' own scales, as game data has them); what the game does with a put-back prop is lab evidence
// (out/prop-journal).
using System.Numerics;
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

    // a prop at a scale of its own that Kiln never set: a scattered prop's random size, written by the game
    private static EntityId Scattered(KilnHarness kiln, Guid template, float scale)
    {
        var prop = kiln.Run(() => Build.PlaceProp(template, At, options: new BuildOptions { Journal = false }));
        FakeBuildTable.ScaleProp(prop, scale);
        return prop;
    }

    [Fact]
    public async Task Undo_puts_a_removed_prop_back_at_the_scale_it_had_and_redo_and_undo_again_keep_it()
    {
        using var kiln = Start();
        const string owner = "player:95010";
        var prop = Scattered(kiln, Guid.NewGuid(), 0.83f);                  // its template has no scale of its own (1)
        Assert.True(kiln.Run(() => Build.RemoveProp(prop, Options(95010))));
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, undo!.PropsRestored);
        Assert.True(undo.Complete, undo.Reason);
        Assert.Equal(0.83f, FakeBuildTable.LastPlaceScale);
        Assert.Equal(new Vector3(0.83f), FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.Equal(1, redo!.PropsRemoved);
        Assert.True(redo.Complete, redo.Reason);
        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.True(again!.Complete, again.Reason);
        Assert.Equal(new Vector3(0.83f), FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
    }

    [Fact]
    public async Task A_template_with_a_scale_of_its_own_gets_the_props_scale_back_not_the_templates()
    {
        using var kiln = Start();
        var template = Guid.NewGuid();
        FakeBuildTable.TemplateScales[template] = 1.4f;
        var prop = Scattered(kiln, template, 1.07f);
        Assert.True(kiln.Run(() => Build.RemoveProp(prop, Options(95011))));
        var undo = await kiln.Run(() => Build.Undo("player:95011"));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal(new Vector3(1.07f), FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
    }

    [Fact]
    public async Task A_props_own_scale_without_build_prop_scale_is_put_back_at_the_templates_and_named()
    {
        using var kiln = Start();
        kiln.Capabilities.Override("build.prop_scale", false, "switched off by the test");
        var prop = Scattered(kiln, Guid.NewGuid(), 0.71f);
        Assert.True(kiln.Run(() => Build.RemoveProp(prop, Options(95012))));
        var undo = await kiln.Run(() => Build.Undo("player:95012"));
        Assert.Equal(1, undo!.PropsRestored);
        Assert.False(undo.Complete);
        Assert.Contains("0.71", undo.Reason);
        Assert.Contains("build.prop_scale", undo.Reason);
        Assert.Equal(0f, FakeBuildTable.LastPlaceScale);
        Assert.Equal(Vector3.One, FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
    }

    // A service whose state is lost with its prop (as a loot chest's policy), registered as Kiln.Blocks registers its own.
    private static IDisposable StateGoesWithProps() =>
        JournalStates.OnRemoval(e => MemStatePatch.State.TryGetValue(e, out var v) ? new MemStatePatch(e, v, null, prop: true) : null);

    private static void Removed(EntityId e) => MemStatePatch.Set(e, null);  // the service drops a gone prop's state

    [Fact]
    public async Task A_removed_props_state_comes_back_with_it_and_redo_takes_it_off_again()
    {
        using var kiln = Start();
        MemStatePatch.State.Clear();
        using var registered = StateGoesWithProps();
        const string owner = "player:95020";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false }));
        MemStatePatch.Set(x, "loot a");
        Assert.True(kiln.Run(() => Build.RemoveProp(x, Options(95020))));
        Removed(x);

        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        var y = FakeBuildTable.LastPlaced;
        Assert.Equal("loot a", MemStatePatch.State.GetValueOrDefault(y));

        var redo = await kiln.Run(() => Build.Redo(owner));    // takes the state off, then removes the prop
        Assert.True(redo!.Complete, redo.Reason);
        Assert.Equal(1, redo.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(y)));
        Assert.False(MemStatePatch.State.ContainsKey(y));

        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.True(again!.Complete, again.Reason);
        Assert.Equal("loot a", MemStatePatch.State.GetValueOrDefault(FakeBuildTable.LastPlaced));
    }

    [Fact]
    public async Task A_prop_without_state_and_a_prop_placed_and_removed_in_one_entry_record_none()
    {
        using var kiln = Start();
        MemStatePatch.State.Clear();
        using var registered = StateGoesWithProps();
        var plain = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false }));
        Assert.True(kiln.Run(() => Build.RemoveProp(plain, Options(95021))));
        var undo = await kiln.Run(() => Build.Undo("player:95021"));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Empty(MemStatePatch.State);

        kiln.Run(() =>
        {
            using var t = Build.BeginTransaction(Options(95022));
            var p = Build.PlaceProp(Guid.NewGuid(), At, options: t.Options);
            MemStatePatch.Set(p, "loot b");
            Assert.True(Build.RemoveProp(p, t.Options));
            Assert.False(t.Entry.HasContent);
            Assert.Equal(0L, t.Commit());
        });
        Assert.Empty(Build.History("player:95022"));
    }

    [Fact]
    public void An_unjournaled_removal_reads_no_state()
    {
        using var kiln = Start();
        MemStatePatch.State.Clear();
        var reads = 0;
        using var registered = JournalStates.OnRemoval(_ => { reads++; return null; });
        var p = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false }));
        Assert.True(kiln.Run(() => Build.RemoveProp(p, new BuildOptions { Journal = false })));
        Assert.Equal(0, reads);
        var q = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false }));
        Assert.True(kiln.Run(() => Build.RemoveProp(q, Options(95023))));
        Assert.Equal(1, reads);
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
