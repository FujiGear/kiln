// SPDX-License-Identifier: MIT
// Items received (0.2.0-dev.32.11): every item that enters a player's inventories, whoever put it there, with where it
// came from. kiln.items.received (native/core/abi/services/kiln_items_received.h) reads the game's inventory commit; this
// file is its managed face: ItemsReceivedEvent on Kiln's bus, posted while someone subscribes.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>Where received items came from (<see cref="ItemsReceivedEvent.Kind"/>). Stable codes, only ever added to; a
/// code a mod does not know reads as <see cref="Unknown"/>.</summary>
public enum ReceivedKind
{
    /// <summary>They were moved in, but nothing in the transaction says from where.</summary>
    Unknown = 0,
    /// <summary>Taken out of another inventory: a chest, a corpse, a villager, another player, a player storage holder
    /// (<see cref="ItemsReceivedEvent.Source"/> is that holder). A player's own drag, the game's loot-all and move all, and
    /// <see cref="Items.Move"/>.</summary>
    Inventory = 1,
    /// <summary>Picked up or gathered: the game made the items and named the entity they came from, a loose item or a plant
    /// (<see cref="ItemsReceivedEvent.Source"/>; a picked-up item is usually gone by the time the event is posted).</summary>
    World = 2,
    /// <summary>Made new with no source: crafting output, a reward, a refund, <see cref="Items.Give(EntityId, ItemId, int, Gear?, GiveOptions, SlotId?)"/>.</summary>
    Created = 3,
}

/// <summary>
/// Items entered a player's inventories: a pickup, a container take, crafting output, a trade or a reward, a mod's
/// <see cref="Items.Give(EntityId, ItemId, int, Gear?, GiveOptions, SlotId?)"/> or <see cref="Items.Move"/>, whatever put them there. One event per player and item for each
/// of the game's inventory transactions (one per piece of gear), posted on the tick thread in the Pre after the step the
/// transaction committed in, after the results of Kiln's own requests of that step. Not cancelable (it already happened).
/// </summary>
/// <remarks>
/// <para>What counts: per player and item, what arrived in that player's inventories (the worn backpack's included) minus
/// what left them in the same transaction; a piece of gear that arrives with its own item entity is an event whatever else
/// left (a swap of two swords with a chest). So a split, merge or sort inside one player's inventories, an equip or unequip,
/// and Kiln re-creating a piece of gear in place are no event. A chest, a villager, a tamed animal or a player storage
/// holder is no player. A character's inventory loaded when it joins is no event either (no transaction).</para>
/// <para>Where the server world runs: a dedicated server, or the game of the player who hosts (every player of its world).
/// A joined player's game posts none. Kiln reads the game's inventory commit only while someone subscribes (capability
/// <c>items.received</c>; <see cref="Items.ReceivedEventsAvailable"/>).</para>
/// <para>Kiln reads; nothing runs inside the game's transaction. A handler that gives or moves items queues them for the
/// next step, and their own event comes in the Pre after that.</para>
/// </remarks>
/// <example><code>
/// Events.On&lt;ItemsReceivedEvent&gt;(e =>
/// {
///     if (e.Kind == ReceivedKind.Inventory &amp;&amp; !e.ItemEntity.IsNone)
///         Log.Info($"{e.Player} took {e.DisplayName} (level {e.Level}) from {e.Source}{(e.Mod is { } m ? $" through {m}" : "")}");
/// });
/// </code></example>
[ServerOnly]
public sealed class ItemsReceivedEvent : KilnEvent
{
    // Kiln runs this when a handler subscribes (Events.StartProducers): from then on a service tick registers or ends the
    // native listener as subscribers come and go.
    static ItemsReceivedEvent() => ItemsReceived.Start();

    internal ItemsReceivedEvent(EntityId player, ItemId item, int count, SlotId slot, EntityId itemEntity, ItemInstanceRef itemRef,
        int? level, ItemRarity? rarity, ReceivedKind kind, EntityId source, bool pickup, string? mod, ulong step)
    {
        Player = player;
        Item = item;
        Count = count;
        Slot = slot;
        ItemEntity = itemEntity;
        Ref = itemRef;
        Level = level;
        Rarity = rarity;
        Kind = kind;
        Source = source;
        Pickup = pickup;
        Mod = mod;
        Step = step;
    }

    /// <summary>The player who received the items.</summary>
    public EntityId Player { get; }

    /// <summary>The item.</summary>
    public ItemId Item { get; }

    /// <summary>The item's name for players, as <see cref="ItemInfo.DisplayName"/> gives it (the game's text, Kiln's shipped
    /// name, a mod's name, else one made from its debug name or id). Never null or empty.</summary>
    public string DisplayName => ItemNames.Of(Item).Name;

    /// <summary>Where <see cref="DisplayName"/> comes from.</summary>
    public DisplayNameSource DisplayNameSource => ItemNames.Of(Item).Source;

    /// <summary>How many arrived (for that player in that transaction; a piece of gear: 1).</summary>
    public int Count { get; }

    /// <summary>The slot they arrived in (for items spread over several slots, the first).</summary>
    public SlotId Slot { get; }

    /// <summary>The item entity of a piece of gear (the one the commit created, for new gear); none for a plain stack. Its id
    /// is reassigned when the save loads: keep <see cref="Ref"/>, not the id, across steps.</summary>
    public EntityId ItemEntity { get; }

    /// <summary>The piece of gear as one particular item (its entity and stamp); <see cref="ItemInstanceRef.None"/> for a
    /// plain stack or while <c>items.instances</c> is off.</summary>
    public ItemInstanceRef Ref { get; }

    /// <summary>The gear's level as Kiln read it when posting; null for a plain stack or when it could not be read
    /// (<c>items.gear.read</c> off).</summary>
    public int? Level { get; }

    /// <summary>The gear's rarity as Kiln read it when posting; null for a plain stack or when it could not be read.</summary>
    public ItemRarity? Rarity { get; }

    /// <summary>Where they came from.</summary>
    public ReceivedKind Kind { get; }

    /// <summary>The holder they were taken from (<see cref="ReceivedKind.Inventory"/>), the entity the game named
    /// (<see cref="ReceivedKind.World"/>, sometimes <see cref="ReceivedKind.Unknown"/>); none otherwise.</summary>
    public EntityId Source { get; }

    /// <summary>True when the game sent its own pickup notice for them, as for any pickup: its PickupEvent (Kiln.Gameplay's
    /// <c>ItemPickupEvent</c>), the "+N" popup on the player's game, item-obtained knowledge. The game's pickups and
    /// loot-all, crafting output, <see cref="GiveOptions.Notify"/>, and <see cref="MoveOptions.AsPickup"/>.</summary>
    public bool Pickup { get; }

    /// <summary>The id of the mod whose Kiln call put them there (<see cref="Items.Give(EntityId, ItemId, int, Gear?, GiveOptions, SlotId?)"/>, <see cref="Items.Move"/>, ...),
    /// "kiln" for Kiln's own work; null when the game did it (a player, a villager, a station).</summary>
    public string? Mod { get; }

    /// <summary>The sim step the transaction committed in.</summary>
    public ulong Step { get; }

    /// <summary>The item from the catalog (null when unknown).</summary>
    public ItemInfo? Info => Items.Get(Item);

    /// <summary>The player, the count, the item and where from, for logs.</summary>
    public override string ToString() =>
        $"{Player} received {Count} x {DisplayName} ({Item}){(ItemEntity.IsNone ? "" : $" item entity {ItemEntity}")} " +
        $"{Kind}{(Source.IsNone ? "" : $" from {Source}")}{(Pickup ? ", pickup" : "")}{(Mod is { } m ? $", by {m}" : "")}";
}

public static partial class Items
{
    /// <summary>True when <see cref="ItemsReceivedEvent"/> can be posted here: kiln.items reads the game's inventory commit on
    /// this build (capability <c>items.received</c>, the sigdb feature of the same name; since 0.2.0-dev.32.11, an older
    /// Kiln answers false) and has not turned it off. Read live.</summary>
    public static bool ReceivedEventsAvailable => Can(Caps.Received) && ReceivedNative.StatusOf() is { Available: true };
}

/// <summary>The producer of <see cref="ItemsReceivedEvent"/>: a native listener exists exactly while someone subscribes.</summary>
internal static unsafe class ItemsReceived
{
    private static ulong _listener;
    private static IDisposable? _watch;
    private static bool _failed;

    internal static void Start()
    {
        _watch ??= ServiceTickAccess.Add("kiln.items received", Sync);
    }

    private static void Sync(ulong step)
    {
        var want = Events.HasSubscribers<ItemsReceivedEvent>();
        if (want == (_listener != 0) || (want && _failed)) return;
        var t = ReceivedNative.T;
        if (t == null) return;
        if (want)
        {
            ulong handle = 0;
            var rc = t->Listen(0UL, &OnRows, null, &handle);
            if (rc == ItemsNative.Ok) _listener = handle;
            else
            {
                _failed = true;  // not retried until a restart: the build has no hook, or it was turned off
                Backend.Current.Log(0, LogLevel.Warn, $"kiln.items: ItemsReceivedEvent is off: {ReceivedNative.StatusOf()?.Detail}");
            }
        }
        else
        {
            t->End(_listener);
            _listener = 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void OnRows(ReceivedNative.Row* rows, uint count, void* user)
    {
        try
        {
            if (!Events.HasSubscribers<ItemsReceivedEvent>()) return;
            var mods = new ModNames();
            for (var i = 0u; i < count; i++) Events.Post(Of(rows[i], mods));
        }
        catch
        {
            // never let an exception cross into native code
        }
    }

    /// <summary>The event for one native row; <paramref name="mods"/> names the owners of Kiln's requests.</summary>
    internal static ItemsReceivedEvent Of(in ReceivedNative.Row r, ModNames mods)
    {
        var gear = (r.Flags & ReceivedNative.FlagGear) != 0 && r.Pide != 0;
        var level = gear && (r.Flags & ReceivedNative.FlagLevel) != 0;
        var kind = r.Kind <= ReceivedNative.KindCreated ? (ReceivedKind)r.Kind : ReceivedKind.Unknown;
        var mod = (r.Flags & ReceivedNative.FlagByKiln) != 0 ? mods.Of(r.Owner) : null;
        return new ItemsReceivedEvent(new EntityId(r.Player), new ItemId(r.Item), (int)r.Count, new SlotId(r.Slot),
            gear ? new EntityId(r.Pide) : default, gear ? ItemRefs.Of(r.Pide, r.Item, r.Stamp) : ItemInstanceRef.None,
            level ? r.Level : null, level && r.Rarity <= (byte)ItemRarity.Legendary ? (ItemRarity)r.Rarity : null, kind,
            new EntityId(r.Source), (r.Flags & ReceivedNative.FlagPickup) != 0, mod, r.Step);
    }

    /// <summary>A mod's id by its native owner, looked up once per batch: the loaded mods whose live context has that owner;
    /// "kiln" for owner 0 and for an owner no loaded mod has (Kiln's own services, a native plugin).</summary>
    internal sealed class ModNames
    {
        private Dictionary<ulong, string>? _byOwner;

        internal string Of(ulong owner)
        {
            if (owner == 0) return "kiln";
            _byOwner ??= Build();
            return _byOwner.TryGetValue(owner, out var id) ? id : "kiln";
        }

        private static Dictionary<ulong, string> Build()
        {
            var map = new Dictionary<ulong, string>();
            foreach (var m in Mods.All)
                if (m.Info is { } info && ModContext.FindLive(info) is { Owner: not 0 } live)
                    map.TryAdd(live.Owner, info.Id);
            return map;
        }
    }
}
