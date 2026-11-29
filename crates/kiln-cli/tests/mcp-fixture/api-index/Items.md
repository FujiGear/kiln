# Items (Kiln.Items)

## Items — Items in inventories.
- `static Give(EntityId player, ItemId item, int count) -> GiveResult` — Gives items to a player's inventory.
- `static Move(EntityId from, SlotId slot, EntityId to) -> MoveResult` `0.2.3` — Moves a stack between inventories.

## GiveResult — What a give did.
- `Ok { get; init; } -> bool` — True when the items were given.
