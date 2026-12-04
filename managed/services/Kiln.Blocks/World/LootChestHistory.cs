// SPDX-License-Identifier: MIT
// Loot chest policy edits in Build's history (LootChests.SetPolicy/ClearPolicy, since 0.2.0-dev.32.17). An edit that changed
// a chest is recorded as one state patch (Kiln.Build's JournalStates.cs): the chest's kept record before and after. Undo puts
// the record from before back, redo the one after, each only while the chest's owner and policy are still what the other
// left; the inverse records what was actually put back, so redo follows the same rule. A refused call records nothing.
namespace Kiln;

internal static class LootChestHistory
{
    internal const string SetLabel = "loot chest policy", ClearLabel = "loot chest policy cleared";

    /// <summary>The loot chests to restore into at undo/redo time: none while the capability is off.</summary>
    internal static LootChestCore? Live() => LootChests.Available ? LootChestRuntime.Core : null;

    internal static LootChestResult Set(LootChestCore core, Func<LootChestCore?> later, EntityId chest, LootChestPolicy policy,
        string owner, BuildOptions options)
    {
        var entry = JournalStates.Begin(options);  // a wrong transaction throws before the chest changes
        var before = core.Snapshot(chest);
        var r = core.Set(chest, policy, owner);
        if (r.Ok) JournalStates.Record(options, entry, new LootChestPatch(later, chest, before, core.Snapshot(chest)), SetLabel);
        return r;
    }

    internal static LootChestResult Clear(LootChestCore core, Func<LootChestCore?> later, EntityId chest, BuildOptions options)
    {
        var entry = JournalStates.Begin(options);
        var before = core.Snapshot(chest);
        var r = core.Clear(chest);
        if (r.Ok) JournalStates.Record(options, entry, new LootChestPatch(later, chest, before, null), ClearLabel);
        return r;
    }
}

/// <summary>One chest's kept record before and after an edit (null: no policy).</summary>
internal sealed class LootChestPatch(Func<LootChestCore?> core, EntityId chest, string? before, string? after) : JournalStatePatch(chest)
{
    public override JournalStateOutcome Reverse(EntityId entity, bool fresh)
    {
        if (core() is not { } c) return JournalStateOutcome.Kept("loot chests are not available now, so a chest's policy was left alone");
        return c.Restore(entity, after, before, fresh, out var was) switch
        {
            // the inverse: what this put back, over what the chest had (nothing to record when they are the same)
            LootChestRestore.Ok => JournalStateOutcome.Done(was == before ? null : new LootChestPatch(core, entity, was, before)),
            LootChestRestore.Gone => JournalStateOutcome.Missing("a loot chest is gone, so its policy was not put back"),
            LootChestRestore.Changed => JournalStateOutcome.Kept("a loot chest's policy changed since and was left alone"),
            LootChestRestore.Busy => JournalStateOutcome.Kept("a loot chest was busy (a player's payment or a fill being given) and its policy was left alone"),
            LootChestRestore.NotPersistent => JournalStateOutcome.Kept("a loot chest is not saved by the game, so its policy was not put back"),
            _ => JournalStateOutcome.Kept("a loot chest's kept policy could not be read back"),
        };
    }
}
