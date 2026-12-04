// SPDX-License-Identifier: MIT
// Session-only, per-owner history. Reversals journal only what they actually changed, so redo never touches a conflict.
namespace Kiln;

/// <summary>One recorded edit.</summary>
/// <param name="Id">The entry's id.</param>
/// <param name="Owner">The mod id or player:&lt;entity&gt;.</param>
/// <param name="Label">The edit's label.</param>
/// <param name="Kind">The edit kind.</param>
/// <param name="At">When the edit started.</param>
/// <param name="Cells">Recorded cells.</param>
/// <param name="PropsPlaced">Placed props.</param>
/// <param name="PropsRemoved">Removed props.</param>
public sealed record JournalInfo(long Id, string Owner, string Label, BuildEditKind Kind, DateTimeOffset At, long Cells,
    int PropsPlaced, int PropsRemoved);

/// <summary>What an undo (or redo) restored. Complete is false for conflicts or unverified writes.</summary>
/// <param name="Id">The history entry id.</param>
/// <param name="Label">The original edit label.</param>
/// <param name="CellsRestored">Cells written back.</param>
/// <param name="CellsKept">Conflicting cells left alone.</param>
/// <param name="PropsRemoved">Props removed by this reversal.</param>
/// <param name="PropsRestored">Props restored by this reversal.</param>
/// <param name="Complete">All changes succeeded without conflicts.</param>
public sealed record UndoResult(long Id, string Label, long CellsRestored, long CellsKept, int PropsRemoved, int PropsRestored,
    bool Complete)
{
    /// <summary>Why <see cref="Complete"/> is false, in words (cells left alone, a prop that changed since, a prop put
    /// back without the scale Kiln gave it: since 0.2.0-dev.32.17 only one that is not uniform, or while
    /// <c>build.prop_scale</c> is off); empty when complete. Never null. Since 0.2.0-dev.32.16.</summary>
    public string Reason { get; init; } = "";
}

/// <summary>Per-owner bounds across undo and redo combined. Entries = 0 disables retention; the cell bound never evicts the
/// owner's newest entry.
/// Since 0.2.0-dev.32.16.</summary>
public sealed record BuildHistoryDepth
{
    /// <summary>Maximum entries (default 64).</summary>
    public int Entries { get; init; } = 64;
    /// <summary>Maximum recorded cells (default 24 Mi cells).</summary>
    public long Cells { get; init; } = 24L << 20;
    /// <summary>Never-null human-readable name.</summary>
    public string DisplayName => $"{Entries} edits, {Cells} cells";
}

internal sealed class JournalEntry(BuildEditKind kind, string owner)
{
    public long Id;
    public string Owner { get; } = owner;
    public BuildEditKind Kind { get; } = kind;
    public string Label = "";
    public DateTimeOffset At = DateTimeOffset.UtcNow;
    public readonly List<(CellBox Box, Voxel[] Before, Voxel[] After)> Cells = new();
    public readonly List<EntityId> Placed = new();
    public readonly Dictionary<EntityId, PlacedProp> PlacedState = new();
    public readonly List<PlacedProp> Removed = new();
    public IReadOnlyList<EntityId> RemovedIds => Removed.Select(r => r.Entity).ToList();
    public bool HasContent => Cells.Count > 0 || Placed.Count > 0 || Removed.Count > 0;
    public long CellCount => Cells.Sum(c => (long)c.Before.Length);

    // Compose overlapping patches: the first before and final after win. Older overlap becomes a no-op. This prevents
    // undo of an intermediate value written later by somebody else (A->B->C, now B must not be reverted to A).
    public void AddCells(CellBox box, Voxel[] before, Voxel[] after)
    {
        foreach (var old in Cells)
        {
            var x0 = Math.Max(box.X, old.Box.X); var x1 = Math.Min(box.End.X, old.Box.End.X);
            var y0 = Math.Max(box.Y, old.Box.Y); var y1 = Math.Min(box.End.Y, old.Box.End.Y);
            var z0 = Math.Max(box.Z, old.Box.Z); var z1 = Math.Min(box.End.Z, old.Box.End.Z);
            for (var z = z0; z < z1; z++)
            for (var y = y0; y < y1; y++)
            for (var x = x0; x < x1; x++)
            {
                var i = old.Box.Index(x - old.Box.X, y - old.Box.Y, z - old.Box.Z);
                if (old.Before[i] == old.After[i]) continue;
                before[box.Index(x - box.X, y - box.Y, z - box.Z)] = old.Before[i];
                old.After[i] = old.Before[i];
            }
        }
        Cells.Add((box, before, after));
    }

    public void AddPlaced(EntityId id)
    {
        Placed.Add(id);
        if (Build.Prop(id) is { } p) PlacedState[id] = p;
    }

    public void AddRemoved(PlacedProp p)
    {
        if (Placed.Remove(p.Entity)) PlacedState.Remove(p.Entity);
        else Removed.Add(p);
    }

    public void Append(JournalEntry other)
    {
        foreach (var c in other.Cells) AddCells(c.Box, c.Before, c.After);
        foreach (var id in other.Placed)
        {
            Placed.Add(id);
            if (other.PlacedState.TryGetValue(id, out var p)) PlacedState[id] = p;
        }
        foreach (var p in other.Removed) AddRemoved(p);
    }
}

internal static class Journal
{
    private static readonly List<JournalEntry> Entries = new(), Redos = new();
    private static readonly Dictionary<string, BuildHistoryDepth> Depths = new();
    private static readonly Dictionary<string, long> Revisions = new();
    internal static readonly HashSet<string> Busy = new();
    private static long _next = 1;
    public static string OwnerOf(BuildOptions o) => o.Actor.IsNone ? Build.Caller : $"player:{o.Actor.Value}";
    public static JournalEntry Begin(BuildEditKind kind, BuildOptions o)
    {
        o.Transaction?.Validate(o);
        return new(kind, OwnerOf(o));
    }
    public static BuildHistoryDepth Depth(string owner) => Depths.GetValueOrDefault(owner) ?? new();
    public static long Revision(string owner) => Revisions.GetValueOrDefault(owner);
    public static void Edited(string owner)
    {
        Redos.RemoveAll(e => e.Owner == owner);
        Revisions[owner] = Revision(owner) + 1;
    }
    public static long Commit(JournalEntry e, string label)
    {
        e.Id = _next++; e.Label = label;
        Edited(e.Owner);
        Entries.Add(e); Trim(e.Owner);
        return e.Id;
    }
    public static void Configure(string owner, BuildHistoryDepth depth)
    {
        if (depth.Entries < 0 || depth.Cells < 0) throw new ArgumentOutOfRangeException(nameof(depth));
        Depths[owner] = depth; Trim(owner);
    }
    // The server-wide bound (BuildJobSettings.HistoryCells) across every owner: globally oldest entries go first, but
    // never an owner's newest entry, so no owner loses its last undo to another owner's edits.
    internal static void TrimServer()
    {
        var cap = Build.JobSettings.HistoryCells;
        var all = Entries.Concat(Redos).OrderBy(e => e.Id).ToList();
        var total = all.Sum(e => e.CellCount);
        if (total <= cap) return;
        var newest = all.GroupBy(e => e.Owner).Select(g => g.Last()).ToHashSet();
        foreach (var e in all)
        {
            if (total <= cap) break;
            if (newest.Contains(e)) continue;
            Entries.Remove(e); Redos.Remove(e); total -= e.CellCount;
        }
    }
    private static void Trim(string owner)
    {
        var d = Depth(owner);
        var all = Entries.Concat(Redos).Where(e => e.Owner == owner).OrderBy(e => e.Id).ToList();
        long cells = all.Sum(e => e.CellCount);
        // As before 0.2.0-dev.32.16, the cell bound never evicts an owner's newest entry (one big paste stays undoable);
        // only an explicit Entries = 0 retains nothing.
        while (all.Count > d.Entries || (all.Count > 1 && cells > d.Cells))
        {
            var e = all[0]; all.RemoveAt(0); cells -= e.CellCount;
            Entries.Remove(e); Redos.Remove(e);
        }
        TrimServer();
    }
    public static IReadOnlyList<JournalInfo> List(string? owner, bool redo = false) => (redo ? Redos : Entries)
        .Where(e => owner is null || e.Owner == owner)
        .Select(e => new JournalInfo(e.Id, e.Owner, e.Label, e.Kind, e.At, e.CellCount, e.Placed.Count, e.Removed.Count)).Reverse().ToList();
    public static JournalEntry? Last(string? owner, bool redo = false) => (redo ? Redos : Entries).LastOrDefault(e => owner is null || e.Owner == owner);
    public static JournalEntry? Find(long id) => Entries.FirstOrDefault(e => e.Id == id);
    public static void Reversed(JournalEntry e, JournalEntry inverse, bool redo, long revision)
    {
        (redo ? Redos : Entries).Remove(e);
        if (inverse.HasContent && (redo || Revision(e.Owner) == revision))
        {
            inverse.Id = e.Id; inverse.Label = e.Label; inverse.At = e.At;
            (redo ? Entries : Redos).Add(inverse);
            Trim(e.Owner);
        }
    }
    public static void Clear() { Entries.Clear(); Redos.Clear(); Depths.Clear(); Revisions.Clear(); Busy.Clear(); }
}

// Shared by undo/redo and job rollback. Each cell slice is a compare-and-write on the tick thread; no mod callback
// occurs between reading and writing. Its inverse contains only actual changes, never cells skipped as conflicts.
internal sealed class JournalReversal(JournalEntry entry)
{
    internal readonly JournalEntry Inverse = new(entry.Kind, entry.Owner);
    private int _patch = entry.Cells.Count - 1, _offset;
    private bool _props;
    private long _restored, _kept;
    private int _removed, _putBack;
    private bool _complete = true;
    private readonly List<string> _why = new();
    internal bool Done => _patch < 0 && _props;
    internal UndoResult Result
    {
        get
        {
            var why = new List<string>();
            if (_kept > 0) why.Add($"{_kept} cells changed since and were left alone");
            why.AddRange(_why);
            if (!_complete && why.Count == 0) why.Add("a restored write did not read back as written");
            return new(entry.Id, entry.Label, _restored, _kept, _removed, _putBack, _complete && _kept == 0)
                { Reason = string.Join("; ", why) };
        }
    }
    private void Incomplete(string why) { _complete = false; if (!_why.Contains(why)) _why.Add(why); }

    internal int Step(int budget)
    {
        if (_patch >= 0)
        {
            var c = entry.Cells[_patch];
            var (box, offset, count) = Build.JobSlice(c.Box, _offset, budget);
            if (!Build.IsLoaded(box)) return 0;
            var now = Build.Read(box);
            var before = c.Before.AsSpan(offset, count).ToArray();
            var mask = new bool[count];
            for (var k = 0; k < count; k++)
            {
                if (c.Before[offset + k] == c.After[offset + k]) continue;
                if (now[k] == c.After[offset + k]) mask[k] = now[k] != before[k];
                else if (now[k] != before[k]) _kept++;
            }
            if (mask.Contains(true))
            {
                var r = Build.WriteCore(box, before, mask, new BuildOptions { Flags = BuildFlags.InBases, Journal = false }, Inverse);
                _restored += r.CellsChanged;
                _complete &= !r.Refused && r.Verified;
            }
            _offset += count;
            if (_offset == c.Before.Length) { _patch--; _offset = 0; }
            return count;
        }
        if (!_props)
        {
            foreach (var id in entry.Placed)
            {
                var p = Build.Prop(id);
                if (p is null) continue;
                // A prop changed since (a later change wins) is kept. With no state readable at placement, identity alone
                // decides, as before 0.2.0-dev.32.16.
                if (entry.PlacedState.TryGetValue(id, out var expected) && p != expected) { Incomplete("a placed prop changed since and was left alone"); continue; }
                if (Build.RemovePropCore(p, Inverse)) _removed++; else Incomplete("a placed prop could not be removed");
            }
            foreach (var p in entry.Removed)
            {
                // Never duplicate a still-existing identity. Since 0.2.0-dev.32.17 a prop Kiln scaled comes back at that
                // scale (BuildOptions.Scale); any other comes back at its template's own, untouched. A scale a placement
                // cannot set is put back at the template's own, and the result says so rather than hiding the loss.
                if (Build.Prop(p.Entity) is not null) { Incomplete("a removed prop's identity exists again and was left alone"); continue; }
                var (scale, lost) = Build.PutBackScale(p);
                var id = Build.PlacePropCore(p.Template, null, p.Position, p.Rotation, p.ItemId == 0 ? uint.MaxValue : p.ItemId,
                    new BuildOptions { Flags = BuildFlags.InBases | BuildFlags.AllowAltars, Journal = false, Scale = scale }, Inverse);
                if (id.IsNone) { Incomplete("a removed prop could not be put back"); continue; }
                _putBack++;
                if (lost is not null) Incomplete($"a removed prop ({p.DisplayName}) was put back at its template's own scale: {lost}");
            }
            _props = true;
        }
        return 0;
    }
}

public static partial class Build
{
    // The scale undo/redo puts a removed prop back at (since 0.2.0-dev.32.17), and why it is lost when it is. Null: the
    // template's own, untouched (no build.prop_scale, nothing kept beside the save). Kiln restores the scales Kiln set
    // (BuildOptions.Scale, World.SetTransformScale, a kept scale set again after a restart): any other uniform scale is
    // the template's own. A placement sets one uniform scale, and only while build.prop_scale is on.
    internal static (float? Scale, string? Lost) PutBackScale(PlacedProp p)
    {
        var s = p.Scale;
        var uniform = s.X == s.Y && s.Y == s.Z && float.IsFinite(s.X) && s.X > 0f;
        if (!uniform) return (null, $"its scale {s.X:0.###}x{s.Y:0.###}x{s.Z:0.###} is not uniform (a placement sets one)");
        if (!TransformScaleKeeper.SetByKiln(p.Entity)) return (null, null);
        if (!PropScaleAvailable)
            return (null, $"its scale {s.X:0.###} needs {Caps.PropScale}, which is off ({Capabilities.Why(Caps.PropScale)})");
        return (s.X, null);
    }

    /// <summary>The session journal, newest first (all owners, or one mod id/player:&lt;entity&gt;).</summary>
    public static IReadOnlyList<JournalInfo> History(string? owner = null) => Journal.List(owner);
    /// <summary>The owner of edits with these options.</summary>
    public static string JournalOwner(BuildOptions? options = null) => Journal.OwnerOf(options ?? BuildOptions.Default);
    /// <summary>Redo history in application order, next first. Since 0.2.0-dev.32.16.</summary>
    public static IReadOnlyList<JournalInfo> RedoHistory(string? owner = null) => Journal.List(owner, true);
    /// <summary>Gets an owner's combined undo/redo retention limits. Since 0.2.0-dev.32.16.</summary>
    public static BuildHistoryDepth HistoryDepth(string? owner = null) => Journal.Depth(owner ?? Caller);
    /// <summary>Sets one owner's combined retention bounds, evicting oldest entries immediately. Since 0.2.0-dev.32.16.</summary>
    [TickThreadOnly]
    public static void ConfigureHistory(BuildHistoryDepth depth, string? owner = null)
    {
        Services.RequireTickThread("Build.ConfigureHistory");
        ArgumentNullException.ThrowIfNull(depth);
        Journal.Configure(owner ?? Caller, depth);
    }
    /// <summary>Reverts the newest entry of the calling mod, the supplied owner, or anyone ("*"). Loads tiles first.</summary>
    [TickThreadOnly, RequiresCapability("kiln.build")]
    public static async Task<UndoResult?> Undo(string? owner = null, TimeSpan? timeout = null)
    {
        Ensure("Build.Undo"); // async as before 0.2.0-dev.32.16: a refusal faults the returned task
        return await ReverseEntry(Journal.Last(owner == "*" ? null : owner ?? Caller), false, timeout);
    }
    /// <summary>Reverts a journal entry by id.</summary>
    [TickThreadOnly, RequiresCapability("kiln.build")]
    public static async Task<UndoResult?> UndoEntry(long id, TimeSpan? timeout = null)
    {
        Ensure("Build.Undo"); // async as before 0.2.0-dev.32.16: a refusal faults the returned task
        return await ReverseEntry(Journal.Find(id), false, timeout);
    }
    /// <summary>Reapplies only changes an undo actually restored, and only where those values/prop identities still match.
    /// A new edit by that owner clears redo. Since 0.2.0-dev.32.16.</summary>
    [TickThreadOnly, RequiresCapability("build.transactions")]
    public static async Task<UndoResult?> Redo(string? owner = null, TimeSpan? timeout = null)
    {
        Ensure("Build.Redo"); // async as before 0.2.0-dev.32.16: a refusal faults the returned task
        return await ReverseEntry(Journal.Last(owner == "*" ? null : owner ?? Caller, true), true, timeout);
    }
    private static async Task<UndoResult?> ReverseEntry(JournalEntry? e, bool redo, TimeSpan? timeout)
    {
        if (e is null) return null;
        if (!Journal.Busy.Add(e.Owner)) throw new InvalidOperationException("an undo or redo is already running for this owner");
        var revision = Journal.Revision(e.Owner);
        try
        {
            foreach (var c in e.Cells)
                if (!await Load(c.Box, timeout ?? TimeSpan.FromSeconds(20)))
                    throw new BuildException($"history: the voxel tiles under {c.Box} did not load", BuildNative.Unavailable);
            Ensure("Build history");
            // Loading can yield: an edit/configuration may have evicted or invalidated this record in the meantime.
            if (!(redo ? Journal.List(e.Owner, true) : Journal.List(e.Owner)).Any(x => x.Id == e.Id)) return null;
            var reversal = new JournalReversal(e);
            while (!reversal.Done)
            {
                if (reversal.Step(int.MaxValue) == 0 && !reversal.Done)
                    throw new BuildException("history: a voxel tile unloaded during reversal", BuildNative.Unavailable);
            }
            Journal.Reversed(e, reversal.Inverse, redo, revision);
            var result = reversal.Result;
            var kind = redo ? BuildEditKind.Redo : BuildEditKind.Undo;
            if (Events.HasSubscribers<BuildEditEvent>())
                Events.Post(new BuildEditEvent(kind, e.Cells.Count > 0 ? e.Cells[0].Box : default, EntityId.None, Caller,
                    (redo ? "redo " : "undo ") + e.Label, null, redo ? reversal.Inverse.Placed : [], redo ? reversal.Inverse.RemovedIds : e.Placed,
                    0, historyChanged: redo && result.CellsRestored > 0));
            return result;
        }
        finally { Journal.Busy.Remove(e.Owner); }
    }
}
