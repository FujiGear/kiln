# inventoryState (instance registry)

Generated from schema/registry/inventoryState.json by tools/registrygen/registrygen.py: edit the schema, never this page.

One holder's inventories (a player, a chest, a villager): a read view of its slots, and the game's own inventory actions (give, take, move, equip, unequip, rename) owned by the mod that asks. Keyed by the holder entity (h:<entity>).

- Key: `holder` (one value per holder); side: server; version 0.1.0, experimental (KILNX032)
- Values are live: a write applies at the Gate's next turn (one-time, owned by the mod), a hold is re-applied at its cadence until released. Kiln.Gate: `InventoryState.<Field>`; refs: `inventoryState[<key>].<field>`.

| Field | Type | Holds | Cadence | Saved | Notes |
|---|---|---|---|---|---|
| `slots` | list of entries | - | - | world | read-only; unproven: writes refused (no lab proof of this field on this game build yet); Every stack: {slot (flat, as the save numbers it), item (the item id), count, itemState (ie:<entity>.<stamp> of gear, else absent), equipped}. |

| Action | Arguments | What it does |
|---|---|---|
| `give` | `item`, `count`, `level`, `rarity`, `slot`, `allOrNothing`, `notify` | Puts items into the holder's inventories through the game's own inventory transaction (stacks topped up first, gear created with its own item entity). |
| `take` | `item`, `count`, `slot` | Takes items out of the holder's inventories (all or nothing). |
| `move` | `from`, `to`, `toSlot`, `count`, `item` | Moves a stack from one of the holder's slots to another holder or slot, keeping the item's state (checked: the slot must still hold what the mod saw). |
| `equip` | `slot`, `equipmentSlot` | Puts an item a player has on, through the game's own equip (the holder is the player). |
| `unequip` | `equipmentSlot` | Takes off what an equipment slot holds (needs a free slot). |
| `rename` | `text` | Names a container the way a player's Rename button does (an empty text clears it). |
