// SPDX-License-Identifier: MIT
// The Gate's item keys (G8p; GateKeys.cs, docs/kiln/services/saves.md "The Gate's records"): a saved itemState record names
// its item by the item's instance record, "i:<record id>", the identity InstanceData already gives an item and finds again
// after a load (holder, flat slot, the fingerprint of its save record; never a guess). The Gate's mark on the item is one
// value of Kiln's own owner kiln:gate, key "key" (a synthetic context: no mod id has a ':'), declared by Kiln.Saves when the
// Gate first names an item and at a load whose data has marks. So the mark rides the bundles instances/kiln:gate and
// character-instances/<character>/kiln:gate of the same generation as every mod's item data, beside it, never inside it,
// and is kept, matched, set aside and dropped by the same rules. InstanceData's events never name it (no mod's handler sees
// Kiln's mark). Tick thread.
namespace Kiln;

internal sealed partial class InstanceStore
{
    /// <summary>The mark's value: no members (its JSON is <c>{}</c>); the record id is what the Gate keeps.</summary>
    internal sealed class GateMark;

    private static ModContext? _gateContext;
    private InstanceKeyInfo? _gateKey;

    private static ModContext GateContext => _gateContext ??= HostAccess.CreateContext(
        new ModInfo(GateOwner, "Kiln Gate", "1", AppContext.BaseDirectory), 0, AppContext.BaseDirectory);

    /// <summary>The mark's key, declared once per store session (a test kit's next session declares it again).</summary>
    internal InstanceKeyInfo GateKey
    {
        get
        {
            if (_gateKey is null || !IsDeclared(_gateKey)) _gateKey = Declare<GateMark>(GateContext, GateKeyName, new InstanceKeyOptions()).Info;
            return _gateKey;
        }
    }

    /// <summary>InstanceData's events go to mods only for their own owners' values, never for Kiln's mark.</summary>
    private static bool Told(string mod) => !string.Equals(mod, GateOwner, StringComparison.Ordinal);

    /// <summary>The instance record id of a live item, its mark made (the Gate stages a record of it); null when it has no
    /// saved identity now: a stale ref, no item instances in this process, an item in no holder a save keeps (the record
    /// stays the session's).</summary>
    internal string? GateRecordOf(ItemInstanceRef item)
    {
        if (item.IsNone || !item.Entity.HasSerial || _world is null) return null;
        LiveItem? live;
        try
        {
            live = Lookup(item, null, create: true);
        }
        catch (Exception e) when (e is KilnUnavailableException or ArgumentException)
        {
            return null;
        }
        if (live is null) return null;
        var h = live.Holder;
        if (h.Kind == HolderKind.World || (h.Kind == HolderKind.Player && !h.Character.IsNone && !h.Character.IsAccountOnly))
        {
            SlotOf(live, GateKey, create: true)!.Json ??= "{}";
            return live.RecordId;
        }
        if (live.Values.IsEmpty)  // made for the mark alone: nothing to keep
        {
            _live.Remove(live.Ref.Entity.Id.Value);
            Unfollow(live);
        }
        return null;
    }

    /// <summary>Where a record id is now (GateKeys.Match).</summary>
    internal enum GateFound
    {
        /// <summary>A live item carries it.</summary>
        Live,
        /// <summary>Its item went from a player's inventory this step: destroyed or the player leaving, not decided yet.</summary>
        Deciding,
        /// <summary>A saved record that waits for its item (its holder not found yet, or its player not in game).</summary>
        Waiting,
        /// <summary>A saved record set aside: which item it is was not certain.</summary>
        Aside,
    }

    /// <summary>One record id's place: its item now (Live), and a waiting record's holder.</summary>
    internal readonly record struct GatePlace(GateFound Found, ItemInstanceRef Item, HolderKey Holder, bool CannotLook);

    /// <summary>Every record id of this store, where it is now (by id, any case): one pass over the live items, the items
    /// being decided and the holders' records. GateKeys keeps it until the next pump, load or staging.</summary>
    internal Dictionary<string, GatePlace> GateIndex()
    {
        var map = new Dictionary<string, GatePlace>(StringComparer.OrdinalIgnoreCase);
        var cannot = _world is not { } w || !Looks(w);
        foreach (var h in _holders)
            foreach (var r in h.Records)
                map[r.Id] = new GatePlace(r.Aside ? GateFound.Aside : GateFound.Waiting, ItemInstanceRef.None, h.Key, cannot || h.FindUnavailable);
        foreach (var p in _pending) map[p.Item.RecordId] = new GatePlace(GateFound.Deciding, p.Item.Ref, HolderKey.OfCharacter(p.Character), cannot);
        foreach (var l in _live.Values) map[l.RecordId] = new GatePlace(GateFound.Live, l.Ref, default, false);
        return map;
    }

    private static bool Looks(IInstanceWorld w)
    {
        try
        {
            w.Require();
            return true;
        }
        catch (KilnUnavailableException)
        {
            return false;
        }
    }

    /// <summary>The Gate's staging runs as one of the store's passes: what an item read there finds out (a holder matched
    /// for the first time) is told to the mods after it, never inside the core's call.</summary>
    internal void BeginGateStage() => BeginPass();

    /// <summary>The Gate's staging is over: marks on live items whose record id is not in <paramref name="keep"/> go (the
    /// Gate has no record of them any more), with the item data made for the mark alone; then the pass's events.</summary>
    internal void EndGateStage(IReadOnlySet<string> keep)
    {
        try
        {
            if (_gateKey is { } key)
                foreach (var l in _live.Values.ToList())
                    if (!keep.Contains(l.RecordId) && SlotOf(l, key, create: false) is not null)
                        Remove(l, key);
        }
        finally
        {
            EndPass();
        }
    }
}
