// SPDX-License-Identifier: MIT
// Per-entity state that another Kiln service keeps (a loot chest's policy: LootChests.SetPolicy/ClearPolicy), recorded in
// Build's history beside cells and props. Since 0.2.0-dev.32.17.
//
// A state patch is one entity's before/after. A reversal puts "before" back only where the entity still has what the edit
// left, and records the inverse of what it actually changed, so redo follows the same rules as cells. Order within an
// entry: state patches go back newest first, before the entry's props are removed (a chest's policy goes before the chest).
// A patch whose entity is not there waits until the entry's removed props are put back, then applies to the identity the
// prop came back as (a recreated prop is fresh: it has no state yet). The journal's other patch kinds (cells, props,
// water) are not changed by this file.
//
// Open transactions: a prop an open transaction placed and that is then removed outside it (Journal=false, or another
// entry) is forgotten by that transaction, with its state patches, so a failed setup (place, configure, remove on failure)
// leaves no empty history entry. Committed history is never changed by this.
namespace Kiln;

/// <summary>What reversing one state patch did: <paramref name="Why"/> null = done (with the <paramref name="Inverse"/>
/// of what changed, or none when nothing needed to change); otherwise left alone, in plain words. <paramref name="Gone"/>:
/// the entity is not there (it may be put back later in the same reversal).</summary>
internal readonly record struct JournalStateOutcome(JournalStatePatch? Inverse, bool Gone, string? Why)
{
    public static JournalStateOutcome Done(JournalStatePatch? inverse) => new(inverse, false, null);
    public static JournalStateOutcome Missing(string why) => new(null, true, why);
    public static JournalStateOutcome Kept(string why) => new(null, false, why);
}

/// <summary>One entity's state before and after an edit, kept by the service that owns that state.</summary>
internal abstract class JournalStatePatch(EntityId entity)
{
    /// <summary>The entity the edit changed.</summary>
    public EntityId Entity { get; } = entity;

    /// <summary>Puts the state from before the edit back on <paramref name="entity"/> when it still has what the edit
    /// left. <paramref name="fresh"/>: this reversal just put the prop back under that new identity, so it has no state of
    /// the service yet. Tick thread; must not call into mods.</summary>
    public abstract JournalStateOutcome Reverse(EntityId entity, bool fresh);
}

internal sealed partial class JournalEntry
{
    /// <summary>State patches in the order they were made.</summary>
    public readonly List<JournalStatePatch> States = new();

    /// <summary>Forgets a prop this entry placed (and the state patches on it): the prop is gone again. False when this
    /// entry did not place it.</summary>
    internal bool ForgetPlaced(EntityId id)
    {
        if (!Placed.Remove(id)) return false;
        PlacedState.Remove(id);
        States.RemoveAll(s => s.Entity == id);
        return true;
    }
}

// The state phase of one reversal (JournalReversal's prop step): Before() runs ahead of the props, PutBack() is told each
// removed prop it recreated, After() runs the patches that waited for one.
internal sealed class JournalStateReversal(JournalEntry entry, JournalEntry inverse, Action<string> incomplete)
{
    private readonly Dictionary<EntityId, EntityId> _putBack = new();
    private readonly List<JournalStatePatch> _waiting = new();

    public void Before()
    {
        for (var i = entry.States.Count - 1; i >= 0; i--)
            if (!Apply(entry.States[i], entry.States[i].Entity, fresh: false, last: false)) _waiting.Add(entry.States[i]);
    }

    public void PutBack(EntityId was, EntityId now) => _putBack[was] = now;

    public void After()
    {
        foreach (var s in _waiting)
            Apply(s, _putBack.GetValueOrDefault(s.Entity, s.Entity), fresh: _putBack.ContainsKey(s.Entity), last: true);
        _waiting.Clear();
    }

    // False: the entity is not there yet; the patch waits for After().
    private bool Apply(JournalStatePatch patch, EntityId target, bool fresh, bool last)
    {
        var o = patch.Reverse(target, fresh);
        if (o.Gone && !last) return false;
        if (o.Why is { } why) incomplete(why);
        else if (o.Inverse is { } inv) inverse.States.Add(inv);
        return true;
    }
}

internal static class JournalStates
{
    private static readonly HashSet<BuildTransaction> Open = new();

    internal static void Opened(BuildTransaction transaction) => Open.Add(transaction);

    internal static void Closed(BuildTransaction transaction) => Open.Remove(transaction);

    /// <summary>A prop was removed by a call that is not recorded in <paramref name="into"/>'s group: every other open
    /// transaction that placed it forgets it (an entry left empty then commits nothing).</summary>
    internal static void Removed(EntityId id, BuildTransaction? into)
    {
        foreach (var t in Open)
            if (!ReferenceEquals(t, into)) t.Entry.ForgetPlaced(id);
    }

    /// <summary>Starts recording a state edit: checks the options' transaction first (a wrong one throws before anything
    /// changes). Null when the options do not journal.</summary>
    internal static JournalEntry? Begin(BuildOptions options)
    {
        var entry = Journal.Begin(BuildEditKind.State, options);
        return options.Journal ? entry : null;
    }

    /// <summary>Records <paramref name="patch"/> (an edit that changed state) in the options' transaction, or as its own
    /// history entry labelled <paramref name="label"/>. Returns the new entry's id (0 inside a transaction or unjournaled).</summary>
    internal static long Record(BuildOptions options, JournalEntry? entry, JournalStatePatch patch, string label)
    {
        if (entry is null)
        {
            Journal.Edited(Journal.OwnerOf(options));  // as an unjournaled Build edit: the owner's redo no longer applies
            return 0;
        }
        entry.States.Add(patch);
        if (options.Transaction is { } transaction)
        {
            transaction.Append(entry);
            Journal.Edited(entry.Owner);
            return 0;
        }
        return Journal.Commit(entry, options.Label ?? label);
    }

    internal static void Clear() => Open.Clear();

    /// <summary>RED STUB.</summary>
    internal static EntityId? AliasOf(EntityId id) => null;
}
