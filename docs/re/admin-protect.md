# Admin protection: player-vs-player hits, the interaction and container paths, Flame Altar actions, base ownership

Builds: dedicated server Steam 26430253 / svn 1287369, `enshrouded_server.exe` sha256 `f0d824be…aeb2` (`S`), and the game
client Steam 26430625, `enshrouded.exe` sha256 `5d9ef2f1…0c77` (`C`). Image base `0x140000000`; addresses are RVAs.
Read from the exe files only (never run): capstone disassembly, `.pdata` bounds, program descriptors (update pointer at
descriptor +0x10), the reflection dump `sigdb/types/server/f0d824be….json`, the program catalog
`sigdb/programs/server/f0d824be….json`. Tags: **[dis]** disassembly, **[refl]** reflection, **[desc]** program
descriptor, **[doc]** an earlier page of docs/re (named). Nothing here ran in a game or a lab.

Written for the Kilnwarden admin rework (lane admin-spec): which parts Kiln must provide so that a mod can switch on
player-vs-player damage, make doors, stations, altars and chests private, and tie a base to an owner.

## 1. Player-vs-player hits: the game never makes them

### 1.1 The faction relation leaves **[dis]**
Three leaf functions decide friend and enemy from two `keen::ecs::Faction` bytes (`FactionType`: Environment 0, HitAll 1,
Fogger 2, Vukah 3, Scavenger 4, Wildlife 5, WildBeast 6, Player 7, AutomatedPlayer 8, HitOthers 9, Skeleton 10,
PlayerAlly 11, FarmAnimal 12, Cyclops 13, Drak 14, Ancients 15 **[refl]**). "Player side" below is {7, 8, 11}: the test
`lea eax,[f-7]; test al,0xfa` accepts 7, 8, 11 and 12, and a separate `cmp f,0xc` removes FarmAnimal.

| Leaf | S | C | Contract | Answer |
|---|---|---|---|---|
| isEnemyFaction | `0x94a160` | `0xea2f10` | `bool(u8 a, u8 b)` | a = 0 → false; a and b both player side → **false**; a = 1 (HitAll) → true; a = b → false; then fixed pairs that are not enemies, both orders: WildBeast with Vukah, Skeleton, Cyclops and Drak; Skeleton with Fogger; Cyclops with Wildlife; everything else true |
| isFriendFaction (values) | `0x94a6f0` | `0xea34a0` | `bool(u8 a, u8 b)` | a = b → true; both player side → **true**; else false |
| isFriendFaction (pointers) | `0x94a690` | `0xea3440` | `bool(Faction*, Faction*, opt*)` | as above; a null pointer reads as 0; when b is Player or AutomatedPlayer and a is not on the player side, `opt[1] != 0` makes it true |

So two players (7, 7) are always friends and never enemies. No flag, setting or component changes that.

### 1.2 Who asks: the impact VM natives (the hit path) **[dis]**
Weapon swings, projectiles and spells are impact entities whose impact program selects targets (docs/re/abilities.md,
docs/re/impact.md). The natives that apply the relation are registered in server-world setup only (S `0x233ee0` calling
RegisterNative S `0x996b70`; C `0x49be10` calling C `0x123fc90`; never in client-world setup, [doc] impact.md §9):

| Native (hash) | S fn | C fn | Argc | Leaf it calls |
|---|---|---|---|---|
| `isEnemy` (`0x79b5a97b`) | `0x188d10` | `0x3e7ab0` | 2 | isEnemyFaction, call at S `0x188db0` (factions of both entities through S `0x186cf0`) |
| `isFriend` (`0xac31b17d`) | `0x188de0` | `0x3e7b80` | 2 | isFriendFaction (values), S `0x188e80` |
| `filterFriends` (`0xd6bb2b78`) | `0x183070` | `0x3e1eb0` | 4 | per list element: isFriendFaction (S `0x1831b9`), or isEnemyFaction when its flag argument is set (S `0x1831c0`); elements that fail are removed (S `0x9901f0`) |
| `filterFaction` (`0xf56c44f1`) | `0x182eb0` | `0x3e1cf0` | 5 | a faction mask (data) |
| `hasFaction` (`0x695e7565`) | `0x1889b0` | `0x3e7750` | 3 | a faction mask (data) |
| `forEachEntityWithFactionInRange` (`0x19143416`) | `0x184710` | | 6 | a faction mask (data), a range query |
| `entityInRangeWithFaction` (`0x61946152`) | `0x181cd0` | | 4 | as above |

`S 0x186cf0` is factionOf(native ctx, entity): the entity's `Faction` byte through the program's accessor (`[ctx+0x30]`
iterator, `+0x160` / `+0x168` accessors). `applyDamage` (`0xb04d0e7a`, S `0x17cf80`) calls none of the leaves: the
target choice is made before it, by the program. The other callers of the leaves are AI and aim programs, not hits:
`guard_interactions` (S `0xc2b18`), `server_player_ranged_weapon_sticky_aim` (S `0xdb7fc`), `call_factions_for_help`
(S `0xf097b`), `enemy_sensor` (S `0xf42de`), `friend_sensor` (S `0xf7238`), `unit_group` (S `0x118867`, `0x11966a`),
`wildlife_farm_animal_transformer` (S `0x22db88`); and pointer variants S `0x94a0a0` / S `0x94c070` from `flee_sensor`,
`unit_group`, `update_spawned_enemy_entities`, `post_enemy_combat_targets`, `proxy_init`, and S `0x94a650` from
`steering_separation`.

**Consequence.** A player's attack program drops other players at its isEnemy / filterFriends / filterFaction step, so no
HitCandidate for a player target is ever queued: kiln.combat's held hits and `PendingHitEvent` (EntityHurtEvent) never
see one, and cancelling or scaling there cannot create PvP. Kiln must make the hit happen: wrap those natives in the
server world (kiln.abilities' native wrap, a Before attachment on every call, [doc] impact.md §9) and answer "enemy"
for pairs a mod declared hostile, resolving each side's root (the impact's `ImpactHierarchy` root, the `getRoot` native
`0xbf5ad13b` S `0x1877e0`) to a player. Everything else passes through to the game's own answer.

**Not settled statically (the implementing lane's first lab):**
- which of these natives each player weapon, bow, staff and spell program calls (a census over the game's impact
  programs; kiln.abilities can list program natives);
- whether an attack collider's collision stream contains other players' bodies at all (a collision filter before the
  program would be a second blocker). Lab: two spawned player characters, one swinging at the other
  ([doc] combat.md: a spawned character's swing already hits creatures in the lab);
- area spells that query by faction mask (`forEachEntityWithFactionInRange`, `entityInRangeWithFaction`) leave players out
  by data: a second wrap, after the census.
- On a client nothing changes: impacts run only in the server world, so damage, hit reactions and numbers reach vanilla
  clients through the game's own replication. The client's own AI and aim code (six callers of C `0xea3440`) is not
  changed, so client-side aim help may keep ignoring other players.

## 2. Interaction (doors, stations, altars, chests): where a refusal sits

### 2.1 Server **[dis] [desc]**
1. `player_control_action_sequence` (S `0xc8c40`, flags `0x200`) runs the press from the client's `PlayerInput`. Its
   lock check S `0xb08a0` (call at S `0xc92ec`) also tests `InteractionLock.requiredPermission` (+0x14, a
   `PlayerPermissionsMask`) against the user group's bits through PlayerPermissions S `0x163040`
   (`BasicPlayerInfos[player-1]+0x9D`) ([doc] locks.md §3). A locked press plays the lock's failed attempt.
2. An unlocked press emits `AcceptOfferedInteractionEvent` {guest +8, host +0xc, offer +0x10}. It sits in the job
   buffers until the next step: **kiln.gameplay's Pre already reads it there** (`InteractEvent`), and a cancel retypes
   it to `DeclinedInteraction` (hash `0x13f49577`) ([doc] gameplay.md §1, §4).
3. `interaction_attempt` (S `0xa4e80`, flags `0x4`; events-in AcceptOffered, events-out DeclinedInteraction and
   InteractionAcceptedEvent; other-tpl InteractionLock; reads ServerToggleState, InventorySetup) accepts it, pays a lock
   and toggles. `teleport_interaction` and the other consumers read InteractionAcceptedEvent **[desc]**.
4. `player_control_not_predicted` (S `0xcfa60`) ends the guest's interaction sequence on a DeclinedInteraction.

**The cancellable, server-authoritative check therefore exists** (step 2). What it lacks for private objects is the
host's kind (door, station, altar, container, bed, switch, portal, NPC) and the base it stands in; both are readable
on the server (the host's template; BuildZoneSystem's zones, section 4).

### 2.2 Client **[dis]**
`player_control_action_sequence` C `0x2dcca0` predicts the same press (lock check C `0x2c5350`, call at C `0x2dd34c`);
`player_ui` C `0x2b8430` draws the prompt (its lock count at C `0x2bc43a`), the HUD C `0xbf5d80` the requirement line
([doc] locks.md §2-4). A vanilla client may start the open animation, and the server's DeclinedInteraction ends it. A
Kiln client could show a private object as locked before the press with a mid hook at the lock check's result, fed by
a server snapshot, as kiln-items does for linked lock items (`locks/LockCountRet`, `set_lock_stock`). Presentation only:
the server's refusal is the authority.

## 3. Container and altar actions that need no interaction

### 3.1 Item moves: `inventory_actions` (S `0x1a5af0` / C `0x4047f0`) **[dis] [refl]**
`InventoryTransferAction` (32 B **[refl]**: version +0, sourceEntityId +4, targetEntityId +8, sourceSlotId +0xc,
targetSlotId +0x14, type +0x1c, flags +0x1d, amount +0x1e) is `ClientPlayerInputData` +0, i.e. `PlayerInput+0x08`; its
consumed version is `ServerConsumedPlayerInput+0x20`. The version test is at S `0x1a6264`, the handler S `0x19e860`
(call at S `0x1a6277`). The handler's checks before it moves anything:
- the two inventory owners' positions: squared distance (`cvtsi2ss` of the 32.32 transforms × 2^-32) against
  S `0x93de70`'s constant **2500.0** (50 m; constant at S `0xbe4394`), `comiss` at S `0x19e9fe`, refused above;
- the target's actor must not be dead (S `0x3b7a0` with bit 7 = `Actor+0xBF8` bit 7, call at S `0x19ea30`);
- slot resolution through S `0x941a60`.
**No check that the player has an accepted interaction with that container.** A modified client can move items out
of, or into, any inventory within 50 m without opening it, so a refused `InteractEvent` alone does not protect a chest.
The refusal point is the one kiln.gameplay already uses for discards (`ItemTossEvent`): in Pre, the new version in
`PlayerInput+0x08` is visible before the program runs, and writing it into `ServerConsumedPlayerInput+0x20` makes the
game skip the action ([doc] gameplay.md §10).

Other container actions in the same input, each with its consumed version **[refl]**:

| Action | PlayerInput | Fields | Consumed |
|---|---|---|---|
| `SortInventoryAction` (8 B) | `+0x70` | version +0, targetInventoryId +4 | `+0x24` |
| `AreaDepositPermissionAction` (12 B) | `+0x100` | targetInventoryId +0, enableAreaDeposit +4, version +8 | `+0x48` |
| `UpgradeStorageAction` (60 B) | `+0x10c` | existingStorageEntityId +0, upgradedEntityTemplateGuid +4, upgradeRecipeId +0x14, version +0x38 | `+0x4c` |

### 3.2 Flame Altar actions: `base_player_action` (S `0xc0950` / C `0x2d49b0`) **[dis] [refl] [desc]**
`FlameAltarAction` (12 B: baseEntityId +0, version +4, type +8; `FlameAltarActionType` Abandon 0, Reclaim 1,
RemoveWater 2, SetAsPreferredSpawnAltar 3) is `PlayerInput+0x214`. The program (flags `0x200`; reads PlayerInput,
BasicPlayerInfos, PlayerBasesSystemServer; writes BaseIdComponent, DynamicServerProgress, ServerConsumedPlayerInput):
- `mov ebx,[r14+0x218]; cmp ebx,[rax+0x84]` at S `0xc0b17` (the version against
  `ServerConsumedPlayerInput.consumedFlameAltarAction` +0x84), stores it at S `0xc0b4e`;
- the player's permission bits from S `0x163040` (call at S `0xc0a2c`); `test byte [rbp+0x3e8],0x10` at S `0xc0b54`:
  **CanExtendBase is its only test**; then the type (+0x21c, S `0xc0b61`) and the base entity (+0x214).
Any player of a group with CanExtendBase can abandon any base it reaches. The refusal point is the same as 3.1: write
the version into `ServerConsumedPlayerInput+0x84` in Pre. The `FlameAltarEvent` {playerEntityId +8, baseEntityId +0xc,
type +0x10} the game sends is a report after the fact. Upgrading an altar is a craft at the altar workshops, which
`handle_crafting_events` (S `0x8ad90`) also limits to CanExtendBase ([doc] gameplay.md §2); kiln.gameplay's
`CraftEvent` already refuses it per player.

## 4. Who owns a base: nobody, in the engine **[refl] [doc]**
- `BaseIdComponent` (48 B): `baseId` (a 16-byte `BaseId` = Guid) +0, `buildZoneSize` +0x10 (not authoritative on the
  server), `endOfTimeout` +0x20, `wasAbandoned` +0x28. `base_id_generator` (flags `0x8`) writes it from GuidGenerator.
  `ClientBaseIdComponent` (56 B) adds the client's counts (beds, animals) and `isPreferredSpawnAltar`. No owner field.
- BuildZoneSystem list 0 (the bases): records of 0x48 B with the BaseId at +0x30, the altar entity +0x40, shape +0x44,
  an "owner kind" byte +0x45 (a kind of zone, not a player) and abandoned +0x46 ([doc] build.md §7, tools_area captures).
- The save's terrain regions carry the BaseId ([doc] build.md §12): **the BaseId is the base's stable identity across
  restarts**; the altar's EntityId is per session.
- The placer is only in events: `BuildingPlaceEvent.ownerId` (+0x44), `BuildingPickUpEvent.ownerId` /
  `BuildingTearDownEvent.ownerId` (+0x40), `LogicEntityPlacedEvent.placedByPlayerId` (+8). Nothing saves it.
  kiln.gameplay's `BuildEvent` already reports the player of a placement.
- `OwnerRelationship` (4 B, `ownerEntityId`) is the session owner of an inventory or a tame animal, not of a base.
- What a player may do in any base is the user group's bits (`PlayerPermissions`: CanKickBan 0, CanAccessInventories 1,
  CanEditBase 2, CanEditWorld 3, CanExtendBase 4, CanReceiveEXP 5; `BasicPlayerInfos+0x9D`; PlayerPermissions
  S `0x163040` / C `0x3b8410`), the same for every base on the server.

So a base's owner or team is a mod's record, keyed by the BaseId and SteamID64s: written when a player places the
altar (BuildEvent) or by an admin, and checked by the mod through Kiln's refusal points (sections 2 and 3, and the
protection zones that already guard building inside a box).

## 5. Not seen
None of this ran. Open for a lab or a game: sections 1.2's census and collision question; what a vanilla client shows
when the server skips a transfer it predicted (`inventory_actions` has flags `0x200`, so a client predicts its own moves
and the server's inventory state corrects it); what it shows for a skipped Flame Altar action.

## 6. The natives' arguments and the helpers Kiln calls (lane b2-protect, static) **[dis]**
Read for Kiln.PlayerHostility's attachments (native/services/combat/hostility_core.h). Native ABI as in
docs/re/abilities.md: `Result* fn(Result* out, Slice<u32>* args, NativeCtx* ctx)`; an argument is 0 when not connected,
else a handle whose low word indexes the program's ImpactVariable layout (value at `data + layout[i].offset`, the u16 at
+0x0e). Every native answers `error 0` and its value (`out+8`).

| Native | Arguments (args[0], args[1], ...) | What it does |
|---|---|---|
| `isEnemy` S `0x188d10` / C `0x3e7ab0` | entity a (not connected: the program's own entity, the iterator's current one S `0x65b870` / C `0x9bf9e0`), entity b (required) | `isEnemyFaction(factionOf(a), factionOf(b))` |
| `isFriend` S `0x188de0` / C `0x3e7b80` | as `isEnemy` | `isFriendFaction` (values) |
| `filterFriends` S `0x183070` / C `0x3e1eb0` | out list (optional, 8-byte list handle), byte "enemies" (required), in list (required), enabled byte (optional) | copies in to out; not enabled: value 1; else per element `i` of the list: `e = element(ctx, list, i, self)` (S `0x186b60`), keep when `enemies ? isEnemyFaction(f(self), f(e)) : isFriendFaction(f(self), f(e))`, else `remove(store, impact, list, i)` (S `0x9901f0`); count `count(store, impact, list)` (S `0x9937a0`) after each step; store = `[iterator + 0x110]`, impact = `[ctx + 0x40]` |
| `filterFaction` S `0x182eb0` / C `0x3e1cf0` | out list (optional), mask u16 (required), in list (required), enabled (optional), mask override (optional) | the same loop, keep when `mask` (the override when connected) has bit `factionOf(e)` |
| `hasFaction` S `0x1889b0` / C `0x3e7750` | mask u16 (required), entity (required), mask override (optional) | the entity's own `Faction` byte (no root fallback; none: value 0) tested against the mask |

`factionOf(ctx, e)` (S `0x186cf0` / C `0x3e5b30`) reads `Faction` through the program's accessor `[iterator + 0x160]` and,
when the entity has none, the `ImpactHierarchy` accessor `[iterator + 0x168]`: its root (+4)'s `Faction`. A read through an
accessor is `Read(out16, Storage(**iterator), accessor, entity)` (S `0x64e9e0`, `0x65ba10`; C `0x9b2b50`, `0x9bfb80`), the
component's address in `out[0]` or null. Kiln resolves an attack's root player with the same read in the same call
(no ECS bridge needed). The leaves are pure functions of two bytes (S `0x94a160` and `0x94a6f0` read nothing else):
`isEnemyFaction(7, f)` is true for every f but the player side {7, 8, 11}, Environment (0) included (only a first
argument of 0 answers false); Kiln's masks leave Environment out (enemy mask 0xF67E). All of it is in
`sigdb/symbols/server.d/combat-pvp.json`, found at the natives' registration by hash (RegisterNative in the server
world's setup: `mov rcx,[rdi+0x3e8]; lea r8,[fn]; mov edx,hash; mov byte [rsp+0x20],argc`), on both exes.

**Correction to 3.1.** `AreaDepositPermissionAction` is at `PlayerInput+0x100` with its version at +8, so the version
compared against `+0x48` is `PlayerInput+0x108` (inventory_actions S `0x1a70dc`: `mov ecx,[r12+0x108]; cmp [rax+0x48],ecx`;
target `+0x100`, enable `+0x104`). `UpgradeStorageAction`'s version is `+0x144` (its +0x38) against `+0x4c`, its storage
`+0x10c`; the sort's target is `+0x74` (the sort handler S `0x19f360` reads it). The transfer handler's own fields:
source owner `+0x0c`, target owner `+0x10`, source slot `+0x14`, target slot `+0x1c`, type `+0x24`, flags `+0x25`,
custom amount `+0x26`; a transfer names its source by an owner or a slot and its target by an owner or a slot (both
set: refused), and the handler resolves a slot's owner by walking OwnerRelationship (S `0x941a60`). All captured in
`sigdb/symbols/server.d/gameplay-protect.json`; the values equal the reflection's on both exes.

## 7. Lab results (lane b2-protect, 2026-11-29, dedicated lab server 26430253, two lab bots) **[lab]**
Lab `dev31-b2-protect` (a fresh world; a detached build of dev32 int2 ea53ad1d with this lane merged, for the lab bots),
mods `labbot-test` and `mods/tests/protect-test`; two bots in the admin group, 1.4 m apart, the attacker with a
`Weapon_T1_1H_Sword_01` selected and its attack button tapped for 120 steps (`PlayerInput` digital bit 1); item moves,
sorts, area deposit and Flame Altar actions written into the bot's `PlayerInput` in Post, as a client's input lands.
Logs: `/mnt/Dongus/kiln-wave/dev31/out/b2-protect/runs/run1`, `run2`.

- **1.2's two open questions, for the sword: answered.** With no pair declared, no hit reaches a player (0
  `EntityHurtEvent`, health 100). With a hostile pair, the swing hits through the game's own path: `EntityHurtEvent`
  attacker 16 (the player, the swing's root), target 15, 58 / 87 / 131 per hit (light, heavy, critical), the target
  killed in run 1 by one 110 hit. So the attack's collision stream does hold other players' bodies; the game's own
  filter step was the only blocker.
- **The census (lab switch `hostility-census`):** the sword's program `0x0a73ea32` (GUID `0c3a7176-9336-47a3-ae98-
  d9433ac5ffbb`, 50 variables, 218 code words) calls **filterFriends** at site `0x05eb3041` and none of the other four
  natives: 47 to 83 calls per phase, about two thirds of them with a player in the list. isEnemy, isFriend,
  filterFaction and hasFaction saw no call from a player's program in these runs (bows, staffs and spells are open).
- **God mode drops it:** with the target in god mode (`Combat.SetInvulnerable`) 14 hits arrived as `EntityHurtEvent`
  and its health stayed 100. **Withdrawn:** after `SetHostile(.., false)` no further hit (the attachments detached).
  **Friendly fire:** both players in group 1 with `SetHostile(1, 1)`: the hits apply (100 -> 42 -> 0).
- **The faction leaves' cross-check** at start: enemy mask `0xf67e`, players friends: as 1.1 says.
- **Item moves (3.1):** a `One` move from a chest slot to the player went through (chest 50 -> 49); with the chest
  protected (no owners, admins not allowed) an `All` move out and an `All` move in were refused by the consume write
  (`ServerConsumedPlayerInput +0x20` = the new version, the stacks unchanged); with only slot 5 protected a move from
  slot 0 went through and a move into the chest (the game picks the slot) was refused; unlocked, both directions went
  through. A zone denying Transfer limited to doors let the chest's move through; limited to containers it refused it.
- **Sort, area deposit (3.1), Flame Altar action (3.2):** each reached kiln.gameplay as its event and was refused for a
  protected object (the consume write); not protected, the game consumed it itself. An injected interaction with the
  protected chest arrived as `InteractEvent` with `Kind` Container and the object's id, and was declined.
- **Kinds:** the spawned `Prop_Decoration_T1_Storage_24` is `Container`; a player is `None`.
- **Not seen:** a refused move's look on a vanilla client (the prediction's snap-back); a real Flame Altar's action
  refused (the lab used a chest as the base entity); a protected prop's pick-up refused (Break: no building input in
  the lab); hits between two real clients; the census of bows, staffs and spells.

## 8. The transfer handler's order, the Destroy of another inventory's stack, the area deposit (review, static) **[dis] [refl]**
Read while reviewing lane b2-protect (server 26430253, `f0d824be…`; the client's copy composes the same patterns).
The transfer handler S `0x19e860` (InventoryTransferAction at `PlayerInput+0x08`; `rsi` = PlayerInput) stores the
version into `ServerConsumedPlayerInput+0x20` first (S `0x19e8d9`), then branches on the **flags byte before the type**
(`TransferItemToInventoryFlag` **[refl]**: Gifting 0, RefillStacks 1, MoveAllStacks 2, ToActionbar 3, ToBackpack 4, so
bits 0x01, 0x02, 0x04, 0x08, 0x10):
- `test byte [rsi+0x25],1` (S `0x19e8dc`): only a **gift** runs the checks 3.1 lists: the source owner and the target
  player within 50 m (S `0x19e9fe`) and the target not dead (S `0x19ea30`). Correction to 3.1: an ordinary move does
  not pass them.
- `test dil,2` (S `0x19ea41`): **quick stack**, `QuickStack(to = +0x10, from = +0x0c)` at S `0x19ec04`, whatever the type.
- `test dil,8` / `test dil,0x10` (S `0x19ec0e`, `0x19ec18`): the source slot `+0x14` moved into the target `+0x10`'s
  action bar or backpack through S `0x1b33f0` (S `0x19f2c6`), whatever the type.
- only then the type (S `0x19ec22`): One / Half / All / CustomAmount go on to the slot transfer or, with MoveAllStacks,
  move all (S `0x19ef76`); Destroy (4) destroys the source slot `+0x14` through S `0x1b27a0` (S `0x19ecfb`), with no owner
  test before the call; any other type ends in a failure note (S `0x19f09f`) and moves nothing.
So a client that sets a flag with the type byte at 4 or above still moves items, and a Destroy can name a chest's slot.
kiln.gameplay.protect follows this order (`transfer_path`, `pi.transfer.flags` captured from `movzx edi,byte [rsi+0x25];
test dil,2`), and refuses a Destroy of another inventory's stack like a move out of it.

The **area deposit** (a Quick Stack Station: program `area_deposit_trigger`, AreaDeposit S `0x1b2a70` from S `0x88ea1`)
puts a player's items into the nearby chests through the same quick stack, once per chest (S `0x1b305f`), with no input
action of its own (docs/re/items.md 13). kiln.items hooks that quick stack (`items.transfer`); kiln.gameplay.protect
registers a handler there while an object or a zone denies Transfer and cancels a call into or out of a protected
container for a player not allowed. Not run in a lab.
