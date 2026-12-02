// SPDX-License-Identifier: MIT
// Moves within one owner's inventories: Items.MoveWithin and Items.MovesWithinAvailable (since 0.2.0-dev.32.11, asked for
// by Flamebound Ledger), kiln.items' KILN_ITEMS_MOVE_WITHIN (native/core/abi/services/kiln_items.h, the rules in
// native/services/items/slotmove_logic.h). Evidence: docs/re/items.md section 26.
namespace Kiln;

public static unsafe partial class Items
{
    // native/core/abi/services/kiln_items.h
    // kiln-game-value: not a game value: Kiln's own ABI flag KILN_ITEMS_MOVE_WITHIN (kiln_items.h)
    internal const uint MoveWithinFlag = 0x40;       // KILN_ITEMS_MOVE_WITHIN on a STACK + CHECKED request
    // kiln-game-value: not a game value: Kiln's own ABI bit KILN_ITEMS_HAS_MOVE_WITHIN (kiln_items.h)
    internal const uint HasMoveWithinBit = 0x08;     // KILN_ITEMS_HAS_MOVE_WITHIN in Status2.Reserved
    private const MoveOptions WithinOptions = MoveOptions.DryRun | MoveOptions.ActionBar | MoveOptions.Silent;

    // `Can(row) && ...`: the shape KILN121's guard table recognises (tools/ApiScan/CapabilityGuards.cs), as CheckedMovesAvailable
    /// <summary>True when <see cref="MoveWithin"/> works right now: moves work (capability <c>items.move</c>, and the
    /// kiln_items program runs in the server world, as <see cref="MovesAvailable"/>) and this runtime's kiln.items moves
    /// stacks within one owner (since 0.2.0-dev.32.11; an older one answers false). Gear also needs <c>items.instances</c>:
    /// without it no read carries a stamp, and <see cref="MoveWithin"/> of gear is <see cref="ItemsStatus.Unavailable"/>.
    /// Read live.</summary>
    public static bool MovesWithinAvailable => Can(Caps.Move) && MovesWithinReported();

    // kiln.items' own answer (status2): its moves run, and it sets KILN_ITEMS_HAS_MOVE_WITHIN (an older runtime leaves the
    // bit 0, and its move refuses the flag)
    private static bool MovesWithinReported()
    {
        var t = V3;
        if (t == null) return false;
        ItemsNative.Status2 status = default;
        status.Size = (uint)sizeof(ItemsNative.Status2);
        return t->GetStatus2(&status) == ItemsNative.Ok && status.Moves != 0 && (status.Reserved & HasMoveWithinBit) != 0;
    }

    // Why MoveWithin cannot run now, in words (its status is Unavailable either way).
    private static string MovesWithinMissing()
    {
        const string api = "Items.MoveWithin: ";
        if (V3 == null) return api + (T == null ? "kiln.items is unavailable" : "this Kiln runtime's kiln.items has no moves (update Kiln)");
        var s = Status3();
        if (!Can(Caps.Move) || s is not { Moves: true })
            return api + "moves are not available: " + (s?.Detail is { Length: > 0 } d ? d
                : Can(Caps.Move) ? "the kiln_items program is not running" : "capability items.move is off");
        return api + "this Kiln runtime's kiln.items has no moves within one owner (update Kiln)";
    }

    /// <summary>
    /// Moves <paramref name="count"/> items from one slot of an owner's inventories to another slot of the same owner, as a
    /// player's drag inside an inventory does, only while both slots still hold what a read saw: into an empty slot, onto a
    /// stack of the same item (merged up to the max stack), or onto another item or gear (the two stacks swap). Gear keeps
    /// its item entity, as with <see cref="Move"/>.
    /// </summary>
    /// <param name="owner">The inventory owner (a player, an NPC, a chest, a station, a player-storage holder).</param>
    /// <param name="expected">The slot the items leave, as <see cref="Read"/> listed it for <paramref name="owner"/>: its item
    /// and count must still be there, and for gear the same item entity with the same stamp (<see cref="InventorySlot.Ref"/>).</param>
    /// <param name="destination">Another slot of <paramref name="owner"/>, as a read listed it: it must still hold what it held
    /// (an empty one: still empty; a stack: its item and count; gear: its item entity and stamp).</param>
    /// <param name="count">How many: 1 to the slot's count (gear: 1).</param>
    /// <param name="options"><see cref="MoveOptions.DryRun"/> (run and roll back: the result says what would happen),
    /// <see cref="MoveOptions.ActionBar"/> (a player's action bar may give and take, as in the game's inventory) and
    /// <see cref="MoveOptions.Silent"/> (taken; a move within one owner runs no transfer rules and posts no
    /// <see cref="InventoryTransferEvent"/> either way). Any other option (<see cref="MoveOptions.AsPickup"/> too) is
    /// <see cref="ItemsStatus.Invalid"/>.</param>
    /// <returns>A task that completes on the tick thread, one sim step after the move ran, with what moved. Its
    /// <see cref="MoveResult.Kind"/> is <see cref="MoveKind.Stack"/>, <see cref="MoveResult.From"/> and
    /// <see cref="MoveResult.To"/> are <paramref name="owner"/>.</returns>
    /// <remarks>
    /// <para>The game's own slot transfer decides what happens, the call a player's drag makes: an empty destination takes
    /// <paramref name="count"/> (<see cref="ItemsStatus.Done"/>). A stack of the same plain item takes what fits up to its max
    /// stack and the rest stays in the source: <see cref="ItemsStatus.Partial"/> when only part fit (<see cref="MoveResult.Done"/>
    /// says how many moved), <see cref="ItemsStatus.NoRoom"/> when it is full. Another item, or gear on either side: the
    /// whole source stack swaps with the destination's (<see cref="ItemsStatus.Done"/>; <see cref="MoveResult.Changes"/> lists
    /// the source stack going to the destination first and the destination's stack going to the source slot second,
    /// <see cref="MoveResult.Stacks"/> is 2), and part of a stack onto it is <see cref="ItemsStatus.NoRoom"/>.</para>
    /// <para>kiln.items checks both slots inside the move's own inventory transaction, in the sim step it runs, so nothing
    /// can change between the check and the move: <see cref="ItemsStatus.SlotChanged"/> when a slot no longer holds what was
    /// read, or is no longer one of the owner's (read again). A request that already ran finds its source changed: it
    /// commits once. A plain stack has no identity: one of the same item and count put in its place passes. After the
    /// transfer and before the commit kiln.items reads the owner's inventories again: anything but the planned result in the
    /// two slots, or any other slot changed, rolls the whole move back (<see cref="ItemsStatus.Refused"/>), so no failure
    /// can lose or copy an item, and gear only ever moves whole.</para>
    /// <para>A player's or an NPC's slots: the backpack (its own pages and the worn backpack's) gives and takes anything; a
    /// currency page takes only a currency item; the action bar only with <see cref="MoveOptions.ActionBar"/>. Refused
    /// (<see cref="ItemsStatus.Refused"/>, the reason in <see cref="MoveResult.Message"/>), whatever the options: equipment,
    /// customization and unknown pages, and every slot the game's selection names, which are the worn gear, a bow, arrows,
    /// spells or bait selected where they lie (an empty slot a spent stack left too), and the item in hand: use
    /// <see cref="Equip"/> and <see cref="Unequip"/> for those. A chest, a station or a player-storage holder: every page
    /// (a player storage's filter and slot limits apply: <see cref="ItemsStatus.Filtered"/>).</para>
    /// <para>Not a pickup: no game pickup notice and no item knowledge, and nothing is received by the owner (no
    /// <see cref="ItemsReceivedEvent"/>); the item tracker re-reads the gear it moved, as after <see cref="Move"/>. <see cref="ItemsStatus.Unavailable"/> (why in
    /// <see cref="MoveResult.Message"/>) when <see cref="MovesWithinAvailable"/> is false (an older Kiln: update it), or for
    /// gear while <c>items.instances</c> is off; <see cref="ItemsStatus.Invalid"/> for a count outside 1 to the slot's, an
    /// empty <paramref name="expected"/>, the same slot twice, an option other than the three above, or gear whose slot
    /// carries no stamp. Runs in the next sim step of the server world.</para>
    /// </remarks>
    /// <exception cref="ArgumentNullException"><paramref name="expected"/> or <paramref name="destination"/> is null.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    /// <example><code>
    /// var bag = Items.Read(player)!.Slots;
    /// var dragged = bag.First(s => s.Item == flint);                 // what the player dragged
    /// var dropped = bag.First(s => s.IsEmpty);                       // where they dropped it
    /// MoveResult r = await Items.MoveWithin(player, dragged, dropped, dragged.Count);
    /// if (r.Status == ItemsStatus.SlotChanged) { /* the view was old: send the player a fresh one */ }
    /// </code></example>
    /// <seealso cref="MoveChecked"/>
    [RequiresCapability(Caps.Move)]
    [TickThreadOnly]
    public static Task<MoveResult> MoveWithin(EntityId owner, InventorySlot expected, InventorySlot destination, int count,
        MoveOptions options = MoveOptions.None)
    {
        ArgumentNullException.ThrowIfNull(expected);
        ArgumentNullException.ThrowIfNull(destination);
        Services.RequireTickThread("Items.MoveWithin");
        if (!MovesWithinAvailable)
            return Task.FromResult(MoveResult.Fail(ItemsStatus.Unavailable, MoveKind.Stack, owner, owner, MovesWithinMissing()));
        if (owner.IsNone || expected.IsEmpty || expected.Slot.IsNone || destination.Slot.IsNone || expected.Slot == destination.Slot)
            return MoveInvalid(MoveKind.Stack, owner, owner, "Items.MoveWithin: two different slots of the owner, the source not empty");
        if (count < 1 || count > 100000 || count > expected.Count)
            return MoveInvalid(MoveKind.Stack, owner, owner, "Items.MoveWithin: count must be 1 to the slot's count");
        if ((options & ~WithinOptions) != 0)
            return MoveInvalid(MoveKind.Stack, owner, owner, "Items.MoveWithin: only DryRun, ActionBar and Silent apply");
        if ((!expected.ItemEntity.IsNone || !destination.ItemEntity.IsNone) && !Can(Caps.Instances))
            return Task.FromResult(MoveResult.Fail(ItemsStatus.Unavailable, MoveKind.Stack, owner, owner,
                "Items.MoveWithin: gear is checked by its stamp, and capability items.instances is off"));
        var r = NewMove(MoveKind.Stack, owner, owner, options);
        r.Flags |= ItemsNative.MoveChecked | MoveWithinFlag;  // an older kiln.items refuses it (MovesWithinAvailable is false there)
        r.Slot = expected.Slot.Value;
        r.ToSlot = destination.Slot.Value;
        r.Count = (uint)count;
        if (!Witness(expected, out r.Source) || !Witness(destination, out r.Destination))
        {
            // gear is witnessed by its stamp: none while items.instances is off (every read's Ref is None then)
            var gear = !expected.ItemEntity.IsNone || !destination.ItemEntity.IsNone;
            return gear && !Can(Caps.Instances)
                ? Task.FromResult(MoveResult.Fail(ItemsStatus.Unavailable, MoveKind.Stack, owner, owner,
                    "Items.MoveWithin: gear is checked by its stamp, and capability items.instances is off"))
                : MoveInvalid(MoveKind.Stack, owner, owner, "Items.MoveWithin: a slot's gear has no usable instance stamp");
        }
        return SubmitMove(r, "Items.MoveWithin");
    }
}
