// SPDX-License-Identifier: MIT
// Per-entity state patches in Build's history (JournalStates.cs, since 0.2.0-dev.32.17): another service's state (a loot
// chest's policy in production; an in-memory stand-in here) undone and redone with the cells and props of the same entry,
// and the open-transaction cleanup after a failed setup (place, then remove outside the transaction).
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

/// <summary>A stand-in service state: one string per entity. A prop's state is gone with the prop.</summary>
internal sealed class MemStatePatch(EntityId entity, string? before, string? after, bool prop) : JournalStatePatch(entity)
{
    public static readonly Dictionary<EntityId, string> State = new();
    public static readonly List<(EntityId Entity, bool Fresh, bool Existed)> Calls = new();

    public static void Set(EntityId entity, string? value)
    {
        if (value is null) State.Remove(entity);
        else State[entity] = value;
    }

    public override JournalStateOutcome Reverse(EntityId entity, bool fresh)
    {
        var exists = !prop || Build.Prop(entity) is not null;
        if (!exists) return JournalStateOutcome.Missing("the test entity is gone");
        var now = State.GetValueOrDefault(entity);
        if (fresh ? now is not null : now != after) return JournalStateOutcome.Kept("the test state changed since and was left alone");
        Calls.Add((entity, fresh, exists));
        Set(entity, before);
        return JournalStateOutcome.Done(new MemStatePatch(entity, now, before, prop));
    }
}

[Collection(nameof(BuildGuardTests))]
public sealed class BuildStateHistoryTests
{
    private static readonly CellBox Box = new(64, 104, 64, 2, 1, 1);
    private static BuildOptions Options(uint actor) => new() { Actor = new EntityId(actor) };

    private static KilnHarness Start()
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness(); kiln.Step(2); FakeBuildTable.Reset();
        MemStatePatch.State.Clear(); MemStatePatch.Calls.Clear();
        return kiln;
    }

    // An edit of the stand-in state, recorded as a service records it.
    private static void Edit(BuildOptions o, EntityId entity, string? value, bool prop = false)
    {
        var entry = JournalStates.Begin(o);
        var before = MemStatePatch.State.GetValueOrDefault(entity);
        MemStatePatch.Set(entity, value);
        JournalStates.Record(o, entry, new MemStatePatch(entity, before, value, prop), "test state");
    }

    [Fact]
    public async Task State_patches_in_a_transaction_go_back_newest_first_with_the_cells_and_redo_puts_them_again()
    {
        using var kiln = Start();
        const string owner = "player:92001";
        var e = new EntityId(7001);
        var tx = kiln.Run(() =>
        {
            var t = Build.BeginTransaction(Options(92001));
            Build.Write(Box, [Voxel.Of(2), Voxel.Of(2)], t.Options);
            Edit(t.Options, e, "a");
            Edit(t.Options, e, "b");
            t.Commit();
            return t;
        });
        Assert.True(tx.JournalId > 0);
        Assert.Equal(BuildEditKind.Transaction, Assert.Single(Build.History(owner)).Kind);
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.False(MemStatePatch.State.ContainsKey(e));
        Assert.Equal(new[] { Voxel.Air, Voxel.Air }, kiln.Run(() => Build.Read(Box)));
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.True(redo!.Complete, redo.Reason);
        Assert.Equal("b", MemStatePatch.State[e]);
        Assert.Equal(new[] { Voxel.Of(2), Voxel.Of(2) }, kiln.Run(() => Build.Read(Box)));
    }

    [Fact]
    public async Task A_state_changed_since_is_left_alone_and_the_undo_says_so()
    {
        using var kiln = Start();
        const string owner = "player:92002";
        var e = new EntityId(7002);
        kiln.Run(() => Edit(Options(92002), e, "a"));
        MemStatePatch.Set(e, "z");  // somebody else changed it since
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.False(undo!.Complete);
        Assert.Contains("the test state changed since and was left alone", undo.Reason);
        Assert.Equal("z", MemStatePatch.State[e]);
        Assert.Empty(Build.RedoHistory(owner));  // nothing was restored, so there is nothing to redo
    }

    [Fact]
    public async Task A_state_edit_without_a_transaction_is_its_own_entry()
    {
        using var kiln = Start();
        const string owner = "player:92003";
        var e = new EntityId(7003);
        MemStatePatch.Set(e, "old");
        kiln.Run(() => Edit(Options(92003), e, "new"));
        var info = Assert.Single(Build.History(owner));
        Assert.Equal(BuildEditKind.State, info.Kind);
        Assert.Equal("test state", info.Label);
        Assert.Equal(15, (int)BuildEditKind.State);
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal("old", MemStatePatch.State[e]);
        // Journal=false records nothing (and, like an unjournaled Build edit, clears the owner's redo)
        Assert.Single(Build.RedoHistory(owner));
        kiln.Run(() => Edit(new BuildOptions { Actor = new EntityId(92003), Journal = false }, e, "other"));
        Assert.Empty(Build.History(owner));
        Assert.Empty(Build.RedoHistory(owner));
    }

    [Fact]
    public async Task State_on_a_placed_prop_goes_before_the_prop_and_comes_back_on_its_new_identity()
    {
        using var kiln = Start();
        const string owner = "player:92004";
        var x = kiln.Run(() =>
        {
            using var t = Build.BeginTransaction(Options(92004));
            var id = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Edit(t.Options, id, "policy", prop: true);
            return id;
        });
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal(1, undo.PropsRemoved);
        Assert.Equal((x, false, true), Assert.Single(MemStatePatch.Calls));  // the state went first, while the prop was there
        Assert.Null(kiln.Run(() => Build.Prop(x)));
        Assert.Empty(MemStatePatch.State);

        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.True(redo!.Complete, redo.Reason);
        Assert.Equal(1, redo.PropsRestored);
        var y = Assert.Single(MemStatePatch.State).Key;
        Assert.NotEqual(x, y);                                  // the prop came back under a new identity...
        Assert.Equal("policy", MemStatePatch.State[y]);         // ...and its state with it
        Assert.Equal((y, true, true), MemStatePatch.Calls[1]);
        Assert.NotNull(kiln.Run(() => Build.Prop(y)));

        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.True(again!.Complete, again.Reason);
        Assert.Empty(MemStatePatch.State);
        Assert.Null(kiln.Run(() => Build.Prop(y)));
    }

    [Fact]
    public void A_prop_removed_outside_its_open_transaction_is_forgotten_and_an_empty_transaction_commits_nothing()
    {
        using var kiln = Start();
        const string owner = "player:92005";
        kiln.Run(() =>
        {
            // a failed setup: place, configure, then remove it with Journal=false
            var t = Build.BeginTransaction(Options(92005));
            var chest = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Edit(t.Options, chest, "policy", prop: true);
            Assert.True(Build.RemoveProp(chest, new BuildOptions { Actor = new EntityId(92005), Journal = false }));
            Assert.Equal(0, t.Commit());
            Assert.Empty(Build.History(owner));

            // with other edits in it, only the removed prop is forgotten
            var t2 = Build.BeginTransaction(Options(92005));
            Build.Write(Box, [Voxel.Of(4), Voxel.Of(4)], t2.Options);
            var other = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(34, 52, 32), options: t2.Options);
            Assert.True(Build.RemoveProp(other, new BuildOptions { Actor = new EntityId(92005), Journal = false }));
            Assert.True(t2.Commit() > 0);
            var info = Assert.Single(Build.History(owner));
            Assert.Equal(0, info.PropsPlaced);
            Assert.Equal(2, info.Cells);

            // committed history is never changed: an entry that placed a prop keeps it after an unjournaled removal
            var placed = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(36, 52, 32), options: Options(92005));
            Assert.True(Build.RemoveProp(placed, new BuildOptions { Actor = new EntityId(92005), Journal = false }));
            Assert.Equal(2, Build.History(owner).Count);
            Assert.Equal(1, Build.History(owner)[0].PropsPlaced);
        });
    }
}
