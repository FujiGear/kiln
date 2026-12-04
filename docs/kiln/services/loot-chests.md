# Loot chests (Kiln.Blocks, since 0.2.0-dev.32.16)

A mod makes one chest *instance* a loot chest with a policy of its own: what it is filled with, how many stacks, the gear's
level and rarest rarity, when it fills again, and an optional lock (an item and an amount) that the server takes from the
player who opens it. Kiln keeps the policy with the chest in the world's own data, fills it, and holds the lock on the
server. What a policy says is the mod's choice (mechanism, not policy): Kiln has no tiers, no default loot and no default
lock.

```csharp
if (!LootChests.Available || !Build.Available) return;    // Available also starts the service: ask it in OnLoad
var chest = Build.PlaceProp("Prop_Decoration_T1_Storage_24", at);   // a new chest, or one that is already there
var r = LootChests.Set(chest, new LootChestPolicy
{
    Entries = [new LootChestEntry { Item = Items.Lookup("Material_T1_Metal_Scraps")!.Id, CountMin = 2, CountMax = 6 },
               new LootChestEntry { Item = Items.Lookup("Lockpick_Scrapy_T0-T4")!.Id, Chance = 0.25 }],
    Slots = 4, RefillSeconds = 3600,
    Lock = LootChests.LocksAvailable
        ? new LootChestLock { Item = Items.Lookup("Lockpick_Scrapy_T0-T4")!.Id, Amount = 1, Mode = LootChestLockMode.Repeating }
        : null,
});
if (!r.Ok) Log.Warn(r.Reason!);
```

```csharp
[Subscribe] void OnUnlock(LootChestUnlockedEvent e) => Log.Info($"{e.Player} paid and opened {e.Chest}");
```

Server side (a dedicated server, or a game that hosts), tick thread. A game joined to a server has no loot chests of its
own (capability `wrong-side`): the server's Kiln runs them.

## Members

| Member | What |
|---|---|
| `LootChests.Available`, `LocksAvailable` | capabilities `world.loot_chests` and `world.loot_chests.locks` (below). The first call starts the service (kiln.saves too): a mod that sets policies asks it in `OnLoad`, so its saved policies are taken up from the start |
| `LootChests.Set(chest, policy)` | makes the chest a loot chest, replacing the policy it had (fill count, timer and lock state start again; what it holds stays). Ok, or `NotAChest`, `NotPersistent`, `Busy` with the reason |
| `LootChests.Get(chest)` | the chest's `LootChestInfo` (policy and state), null without a policy |
| `LootChests.All`, `Waiting` | every loot chest of the world loaded now (whichever mod set it); saved policies not matched to their chest yet (the world loads its props for some seconds after it starts) |
| `LootChests.Clear(chest)` | an ordinary chest again (what it holds stays, the lock goes); `NoPolicy`, `Busy` |
| `LootChests.RefillNow(chest)` | fills it at the next check (within a second) whatever its timer says, adding to what it holds; a repeating lock locks again after it, as after a timed refill. `NoPolicy` for a policy without loot, `Busy` while a fill is being given |
| `LootChests.SetLocked(chest, locked)` | opens or shuts the lock without a payment (an admin's reset); `NoLock` for a policy without one |
| `LootChests.SetPolicy(chest, policy, options)`, `ClearPolicy(chest, options)` | `Set` and `Clear` recorded in Build's history, so `Build.Undo` and `Build.Redo` put the policy back (since 0.2.0-dev.32.17; below) |
| `LootChestUnlockedEvent` | a player paid the lock: `Chest`, `Player`, `Item`, `Amount` |
| `LootChestRefusedEvent` | the lock refused a press: `Chest`, `Player`, `Item`, `Need`, `Have` (how many the player held) |
| `LootChestFilledEvent` | a fill went in: `Chest`, `Stacks` (by the game's item names), `Lost` (did not fit), `Fills` |

A bad value in a policy is an `ArgumentException` naming the field (`LootChestPolicy.Lock.Amount: 0 is outside 1..65535`);
a capability that is off is a `KilnUnavailableException` (a lock while `world.loot_chests.locks` is off too); everything
the game decides is a `LootChestResult` with `Ok` and `Reason`.

## The policy

| `LootChestPolicy` | What |
|---|---|
| `Entries` | the loot written in the policy: up to 256 `LootChestEntry` (`Item` by the game's id, `CountMin`, `CountMax`, `Chance` 0..1, `Weight`), rolled exactly as a loot table block's entries are (`Rolls` 1..64, `Pick` `Each` or `One`) |
| `Table` | or a mod's loot table block, `"mod:name"` (a `LootTableHandle`'s `ToString()`): rolled when the chest fills, with its own rolls and pick, so a table the mod changes (or `kiln:lootTables` edits) is the one used. While no loaded mod has it, the fill waits (kiln.log says why once) |
| `Slots` | at most this many stacks per fill, picked at random from what rolled (0: all, up to 120). What does not fit in the chest is lost (`LootChestFilledEvent.Lost`) |
| `GearLevel` | the level gear is given at, 1..255 (the game clamps it to the item's range); 0: the game's own roll |
| `MaxRarity` | each piece of gear gets a rarity drawn evenly from Common up to this one; null: as `Items.Give` makes it. Stacks that are not gear are not affected (choose them in the loot) |
| `RefillSeconds` | seconds from the check that sees the chest empty to its next fill, up to 30 days; 0: filled once, never again |
| `Lock` | `LootChestLock`: `Item`, `Amount` 1..65535 (taken in one all-or-nothing take), `Mode` `OneShot` (open for good once paid) or `Repeating` (locked again by every refill: each fill is paid once), `Hint` (what a refused player is told, up to 200 characters; null: Kiln's line "Locked: needs 1 x Lockpick (you have 0)"; empty: nothing, the mod tells them itself) |

A policy with neither `Entries` nor `Table` is a lock only: Kiln never fills the chest. A "tier" is the mod's choice of
entries or table and `GearLevel`; the game keeps no tier of its own.

**Fills.** About once a second Kiln looks at each loot chest whose mod is loaded. A chest that was never filled is filled as
soon as it is empty (at once, when it is empty when the policy is set). After that, the first check that sees it empty starts
the timer (`LootChestInfo.EmptySince`, `RefillDue`); something put back in before the timer ends stops it, and it starts
again at the next empty. The time counts while the server is off. A fill is given stack by stack through kiln.items, and
how far it got is kept with the chest at every save: a restart gives the rest of the same roll, never a new one. A stack
whose item left the game (a removed mod's item) is skipped; any other failure gives the same stack again at the next check.

## The lock: no item, no open

While the lock is shut, the chest carries a kiln.gameplay object protection (`gameplay.objects`) that refuses, on the server
and before any mod's handler, every press on it, a loot-all, and any item move into or out of it (and dismantling it, where
`gameplay.build_hooks` is on). Nobody is let through, admins included (`SetLocked` is the admin's way). When a press is
refused by that protection, and still refused after every other handler (Kiln listens last, `EventPriority.Lowest`), Kiln
reads how many of the lock's item the player holds:

- too few: the press stays refused, the player gets the hint, and `LootChestRefusedEvent` is posted;
- enough: one all-or-nothing `Items.Take` of the amount is submitted. Its result is applied once: `Done` unlocks the chest
  (the protection goes, `LootChestUnlockedEvent`, "Unlocked: 1 x Lockpick used"), and the player's next press opens it;
  anything else (they dropped the item meanwhile) leaves it locked and refused.

One payment at a time per chest: a press while one is being committed pays nothing (two players pressing at once pay once),
and `Set`, `Clear` and `SetLocked` answer `Busy` until it is. A payment the game committed is recorded with the chest in the
same save staging (kiln.items' committed-result peek, kiln.saves' final staging), so a crash keeps both the payment and the
unlock or neither. A chest whose lock cannot be held here (object protection off, the entity refused) is never filled while
it should be locked; kiln.log says so once.

## Undo and redo (since 0.2.0-dev.32.17)

`LootChests.SetPolicy(chest, policy, options)` and `LootChests.ClearPolicy(chest, options)` do what `Set` and `Clear` do and
record the change in [Build's history](build.md#journal-and-undo). Pass a `BuildTransaction`'s `Options` and the policy is
part of that edit: one undo takes off a chest a mod placed *and* its policy. Without a transaction the change is a history
entry of its own (kind `BuildEditKind.State`, label "loot chest policy" or "loot chest policy cleared", or the options'
`Label`); with `Journal = false` it is the plain `Set`/`Clear` (and, like an unjournaled Build edit, it clears that owner's
redo). Only the options' `Transaction`, `Journal`, `Actor` (the history's owner, as for Build) and `Label` are read; the
build flags are not (a policy is no world edit). A call that is refused (`NotAChest`, `NoPolicy`, a bad value...) records
nothing, and a transaction of another caller or actor throws before the chest changes.

```csharp
if (!LootChests.Available || !Build.TransactionsAvailable) return;
using var edit = Build.BeginTransaction(new BuildOptions { Actor = player, Label = "loot chest" });
var chest = Build.PlaceProp("Prop_Decoration_T1_Storage_24", at, options: edit.Options);
var r = LootChests.SetPolicy(chest, new LootChestPolicy { Table = "mymod:vault", RefillSeconds = 3600 }, edit.Options);
if (!r.Ok) Build.RemoveProp(chest, new BuildOptions { Actor = player, Journal = false });  // nothing is left in history
```

- **Undo** puts the chest's record from before the edit back: its policy and owner, and the lock state, fill count and timers
  it had (a fill that was being given then is not resumed). It does so only while the chest still has the policy the edit
  left; another edit since wins, and the `UndoResult` says "a loot chest's policy changed since and was left alone" with
  `Complete = false`. What the chest did since (fills, its lock paid and opened, timers) is not a change of policy.
- **Redo** puts the edit's policy back under the same rule.
- A chest that has a player's payment or a fill being given at that moment is left alone ("was busy").
- Order within one entry: a chest's policy goes back before the props of the entry. Undo of "place a chest and give it a
  policy" takes the policy off, then the chest. Redo puts the chest back (as a new entity, as Build does for every prop) and
  then its policy on it. Several edits of one chest in one entry all go back, newest first.
- A chest that undo or redo put back stands for the old one in later steps too. Say entry 1 placed a chest and entry 2 gave
  it a policy: undo 2, undo 1, redo 1 (the chest is back, as a new entity), redo 2, and the policy goes onto that chest.
- Each recorded call posts a `BuildEditEvent` of kind `BuildEditKind.State` (journal id 0 inside a transaction); a call
  with `Journal = false` posts none, as the plain `Set`/`Clear` do not.
- A failed setup leaves nothing: a prop placed in an open transaction and then removed outside it (`Journal = false`, as above,
  another entry, or a schematic paste that clears props) is dropped from that transaction with its policy change, and a transaction left with nothing commits
  nothing (`Commit()` returns 0). History that is already committed is never changed by this.
- **Removing a chest records its policy (since 0.2.0-dev.32.18).** A journaled removal that takes a chest with a policy
  (`Build.RemoveProp`, a schematic paste with `ClearProps`, the undo of the chest's placement) records the chest's record
  as it was, read before the chest goes. Undo of the removal puts the chest back (a new entity) and the record on it: its
  policy and owner, its lock state, fill count and timers (a fill that was being given then is not resumed). If the chest
  that came back has a policy by then, it is left alone and the `UndoResult` says so. Redo takes the policy off again,
  then removes the chest. A chest placed and removed in one entry records neither. Before 0.2.0-dev.32.18 undo of such a
  removal put back an ordinary chest. Plain `Set`/`Clear` are not recorded, as before.

## What is kept, and where

One record per chest in Kiln's own entity data (kiln.saves, scope `kiln:lootchests`, strict identity): the policy, the mod
that set it, the fill count and timer, the lock's state and a fill in progress. It is saved with every world save, matched to
the chest after a restart by its template and place (a chest has a new entity id after a restart; a second chest of the same
kind at the same spot makes the record wait rather than guess), and gone with the chest when it is destroyed. A chest the game
does not save by its place (`NotPersistent`) takes no policy.

A policy applies while the mod that set it is loaded; without it the chest is an ordinary chest (no lock, no refill) and the
policy waits for the mod's return. Kiln takes up the saved records as soon as kiln.saves runs (Kiln.Blocks watches from its
first tick); kiln.saves itself starts at the first `LootChests` call when no other mod started it, so a mod that sets
policies asks `LootChests.Available` in `OnLoad`.

## What players see

Players need no mod: the chest is the game's own chest, with its own look. Setting a policy on a chest that is already there
(one a player built, one the world has) changes neither its look nor what it holds. While it is locked, pressing it does what
pressing any refused object does in the game (the game's declined interaction: nothing opens), and the hint reaches the
player's screen through [Notices](notices.md): a Kiln game shows Kiln's toast; a game without Kiln (or an older Kiln) gets
it as game chat. The game's own "locked" prompt (the one its locked doors and chests show with the key they need) is not
used: the item it names is the chest template's data (`InteractionLock`), the same for every chest of that kind, so it cannot
say a per-chest lock's item, and the client-side lock state it reads is not on every supported game build. Not yet tried
in a real game: everything here is checked by Kiln.Blocks.Tests with no game.

## Capabilities

| Row | On when |
|---|---|
| `world.loot_chests` | a server world runs here (`pending`/`session` before; `wrong-side` on a joined game) and `kiln.items`, `items.result_peek`, `kiln.saves`, `kiln.spawn` are on (`service-missing` naming the one that is off); `service-older` when kiln.saves cannot stage Kiln's data after a save's last step |
| `world.loot_chests.locks` | `world.loot_chests`, and `gameplay.objects` (the protection that holds the chest shut) and `gameplay.intercept` (the refused press comes back to Kiln) |

Both are managed rows of Kiln.Blocks (class 3: they write through kiln.items' transactions and kiln.gameplay's object
protection, no game value of their own); [caps.md](caps.md).
