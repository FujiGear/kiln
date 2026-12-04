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
        const string owner = "player:92101";
        var e = new EntityId(7001);
        var tx = kiln.Run(() =>
        {
            var t = Build.BeginTransaction(Options(92101));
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
        const string owner = "player:92102";
        var e = new EntityId(7002);
        kiln.Run(() => Edit(Options(92102), e, "a"));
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
        const string owner = "player:92103";
        var e = new EntityId(7003);
        MemStatePatch.Set(e, "old");
        kiln.Run(() => Edit(Options(92103), e, "new"));
        var info = Assert.Single(Build.History(owner));
        Assert.Equal(BuildEditKind.State, info.Kind);
        Assert.Equal("test state", info.Label);
        Assert.Equal(15, (int)BuildEditKind.State);
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal("old", MemStatePatch.State[e]);
        // Journal=false records nothing (and, like an unjournaled Build edit, clears the owner's redo)
        Assert.Single(Build.RedoHistory(owner));
        kiln.Run(() => Edit(new BuildOptions { Actor = new EntityId(92103), Journal = false }, e, "other"));
        Assert.Empty(Build.History(owner));
        Assert.Empty(Build.RedoHistory(owner));
    }

    [Fact]
    public async Task State_on_a_placed_prop_goes_before_the_prop_and_comes_back_on_its_new_identity()
    {
        using var kiln = Start();
        const string owner = "player:92104";
        var x = kiln.Run(() =>
        {
            using var t = Build.BeginTransaction(Options(92104));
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
        const string owner = "player:92105";
        kiln.Run(() =>
        {
            // a failed setup: place, configure, then remove it with Journal=false
            var t = Build.BeginTransaction(Options(92105));
            var chest = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Edit(t.Options, chest, "policy", prop: true);
            Assert.True(Build.RemoveProp(chest, new BuildOptions { Actor = new EntityId(92105), Journal = false }));
            Assert.Equal(0, t.Commit());
            Assert.Empty(Build.History(owner));

            // with other edits in it, only the removed prop is forgotten
            var t2 = Build.BeginTransaction(Options(92105));
            Build.Write(Box, [Voxel.Of(4), Voxel.Of(4)], t2.Options);
            var other = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(34, 52, 32), options: t2.Options);
            Assert.True(Build.RemoveProp(other, new BuildOptions { Actor = new EntityId(92105), Journal = false }));
            Assert.True(t2.Commit() > 0);
            var info = Assert.Single(Build.History(owner));
            Assert.Equal(0, info.PropsPlaced);
            Assert.Equal(2, info.Cells);

            // committed history is never changed: an entry that placed a prop keeps it after an unjournaled removal
            var placed = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(36, 52, 32), options: Options(92105));
            Assert.True(Build.RemoveProp(placed, new BuildOptions { Actor = new EntityId(92105), Journal = false }));
            Assert.Equal(2, Build.History(owner).Count);
            Assert.Equal(1, Build.History(owner)[0].PropsPlaced);
        });
    }

    // Review fix 1: a reversal treats only the FIRST patch on a prop it put back as fresh; the older ones compare as usual.
    [Fact]
    public async Task Several_state_edits_on_a_placed_prop_all_come_back_on_its_new_identity()
    {
        using var kiln = Start();
        const string owner = "player:92106";
        kiln.Run(() =>
        {
            using var t = Build.BeginTransaction(Options(92106));
            var id = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Edit(t.Options, id, "p1", prop: true);
            Edit(t.Options, id, "p2", prop: true);
        });
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Empty(MemStatePatch.State);
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.True(redo!.Complete, redo.Reason);
        var (y, v) = Assert.Single(MemStatePatch.State);
        Assert.Equal("p2", v);                                  // the newest edit, not the first one
        Assert.NotNull(kiln.Run(() => Build.Prop(y)));
        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.True(again!.Complete, again.Reason);
        Assert.Empty(MemStatePatch.State);
        Assert.Null(kiln.Run(() => Build.Prop(y)));
    }

    [Fact]
    public async Task State_edits_then_a_removal_in_one_transaction_go_back_onto_the_put_back_prop()
    {
        using var kiln = Start();
        const string owner = "player:92107";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: Options(92107)));
        MemStatePatch.Set(x, "p0");
        kiln.Run(() =>
        {
            using var t = Build.BeginTransaction(Options(92107));
            Edit(t.Options, x, "p1", prop: true);
            Edit(t.Options, x, "p2", prop: true);
            Assert.True(Build.RemoveProp(x, t.Options));
        });
        MemStatePatch.Set(x, null);                             // the service's state went with the prop
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal(1, undo.PropsRestored);
        var (y, v) = Assert.Single(MemStatePatch.State);
        Assert.NotEqual(x, y);
        Assert.Equal("p0", v);                                  // both edits went back, newest first
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.True(redo!.Complete, redo.Reason);
        Assert.Empty(MemStatePatch.State);
        Assert.Null(kiln.Run(() => Build.Prop(y)));
        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.True(again!.Complete, again.Reason);
        Assert.Equal("p0", Assert.Single(MemStatePatch.State).Value);
    }

    // Review fix 2: a prop an undo/redo put back under a new identity keeps standing for the old one in later reversals.
    [Fact]
    public async Task A_later_entry_s_state_follows_its_prop_after_undo_and_redo_put_the_prop_back()
    {
        using var kiln = Start();
        const string owner = "player:92108";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: Options(92108)));  // E1
        kiln.Run(() => Edit(Options(92108), x, "policy", prop: true));                                                  // E2
        Assert.True((await kiln.Run(() => Build.Undo(owner)))!.Complete);      // E2: the policy goes
        Assert.True((await kiln.Run(() => Build.Undo(owner)))!.Complete);      // E1: the prop goes
        var r1 = await kiln.Run(() => Build.Redo(owner));                       // E1: the prop is back, as y
        Assert.Equal(1, r1!.PropsRestored);
        var y = JournalStates.AliasOf(x);                                       // kept: E2's redo still names x
        Assert.NotNull(y);
        var r2 = await kiln.Run(() => Build.Redo(owner));                       // E2: its policy goes onto y
        Assert.True(r2!.Complete, r2.Reason);
        var (on, v) = Assert.Single(MemStatePatch.State);
        Assert.Equal(y, on);
        Assert.Equal("policy", v);
        Assert.Null(JournalStates.AliasOf(x));                                  // no entry names x any more
        Assert.Equal(2, Build.History(owner).Count);
        // and down and up again: policy off, prop gone, prop back (as z), policy on z
        Assert.True((await kiln.Run(() => Build.Undo(owner)))!.Complete);
        Assert.Empty(MemStatePatch.State);
        var down = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, down!.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(y!.Value)));
        Assert.True((await kiln.Run(() => Build.Redo(owner)))!.Complete);
        var up = await kiln.Run(() => Build.Redo(owner));
        Assert.True(up!.Complete, up.Reason);
        var (z, w) = Assert.Single(MemStatePatch.State);
        Assert.Equal("policy", w);
        Assert.NotNull(kiln.Run(() => Build.Prop(z)));
        Assert.NotEqual(y, z);
        // the identities are kept only while history names them
        kiln.Run(() => Build.ConfigureHistory(new BuildHistoryDepth { Entries = 0 }, owner));
        Assert.Null(JournalStates.AliasOf(x));
        Assert.Null(JournalStates.AliasOf(y!.Value));
    }

    [Fact]
    public async Task Undo_of_a_placement_removes_the_prop_a_later_undo_put_back()
    {
        using var kiln = Start();
        const string owner = "player:92109";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: Options(92109)));
        kiln.Run(() => Assert.True(Build.RemoveProp(x, Options(92109))));
        var back = await kiln.Run(() => Build.Undo(owner));                     // the removal: x is back, as y
        Assert.Equal(1, back!.PropsRestored);
        var y = JournalStates.AliasOf(x);
        Assert.NotNull(y);
        Assert.NotNull(kiln.Run(() => Build.Prop(y!.Value)));
        var undo = await kiln.Run(() => Build.Undo(owner));                     // the placement: y goes
        Assert.True(undo!.Complete, undo.Reason);
        Assert.Equal(1, undo.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(y!.Value)));
        var r1 = await kiln.Run(() => Build.Redo(owner));                       // the placement again: back as z
        Assert.Equal(1, r1!.PropsRestored);
        var z = JournalStates.AliasOf(y!.Value);
        Assert.NotNull(z);
        Assert.NotNull(kiln.Run(() => Build.Prop(z!.Value)));
        var r2 = await kiln.Run(() => Build.Redo(owner));                       // the removal again: z goes
        Assert.True(r2!.Complete, r2.Reason);
        Assert.Equal(1, r2.PropsRemoved);
        Assert.Null(kiln.Run(() => Build.Prop(z!.Value)));
    }

    // A put-back prop that is not the one placed (another prop under that identity) is not removed by the placement's undo.
    [Fact]
    public async Task Undo_of_a_placement_leaves_a_different_prop_under_the_put_back_identity_alone()
    {
        using var kiln = Start();
        const string owner = "player:92112";
        var x = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: Options(92112)));
        kiln.Run(() => Assert.True(Build.RemoveProp(x, Options(92112))));
        Assert.Equal(1, (await kiln.Run(() => Build.Undo(owner)))!.PropsRestored);
        var y = JournalStates.AliasOf(x)!.Value;
        FakeBuildTable.MoveProp(y);                                             // not where it was placed any more
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(0, undo!.PropsRemoved);
        Assert.False(undo.Complete);
        Assert.Contains("a placed prop changed since and was left alone", undo.Reason);
        Assert.NotNull(kiln.Run(() => Build.Prop(y)));
    }

    // Review nits.
    [Fact]
    public void A_removal_naming_a_transaction_without_journaling_is_refused_and_the_transaction_keeps_its_prop()
    {
        using var kiln = Start();
        const string owner = "player:92110";
        kiln.Run(() =>
        {
            var t = Build.BeginTransaction(Options(92110));
            var x = Build.PlaceProp(Guid.NewGuid(), new WorldPosition(32, 52, 32), options: t.Options);
            Assert.Throws<ArgumentException>(() => Build.RemoveProp(x, new BuildOptions { Actor = new EntityId(92110), Transaction = t, Journal = false }));
            Assert.NotNull(Build.Prop(x));
            Assert.True(t.Commit() > 0);
            Assert.Equal(1, Assert.Single(Build.History(owner)).PropsPlaced);
        });
    }

    [Fact]
    public void A_recorded_state_edit_posts_a_build_edit_event()
    {
        using var kiln = Start();
        var e = new EntityId(7011);
        var edits = new List<BuildEditEvent>();
        kiln.Run(() =>
        {
            using var on = Events.On<BuildEditEvent>(edits.Add);
            Edit(Options(92111), e, "a");                                                      // its own entry
            using (var t = Build.BeginTransaction(Options(92111))) Edit(t.Options, e, "b");    // in a transaction
            Edit(new BuildOptions { Actor = new EntityId(92111), Journal = false }, e, "c");   // not recorded: no event
        });
        Assert.Equal(new[] { BuildEditKind.State, BuildEditKind.State }, edits.Select(x => x.Kind).ToArray());
        Assert.True(edits[0].JournalId > 0);
        Assert.Equal(0, edits[1].JournalId);
        Assert.Equal(new EntityId(92111), edits[0].Actor);
        Assert.True(edits[0].Changed);
    }
}
