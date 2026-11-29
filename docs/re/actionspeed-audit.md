# Action speed audit: why Kiln.ActionSpeed didn't fully speed up bows, melee and tools (0.2.0-dev.31.32)

The report: p0nx77, through Felup (Discord #claude, 2026-11-28). Combat And Attack Tweaks (CATT) moved its speeds onto
`Kiln.ActionSpeed` (Kiln 0.2.0-dev.31.30 and 31.31), and they didn't take full effect: bows didn't fire faster, melee
didn't hit faster and some tools didn't hit faster. There were no errors. CATT's own handling (beta.6) works. The logs
of the faulty build and the route (single player, host, guest or dedicated server) aren't known yet.

Thanks to p0nx77 for the report, and to the Combat And Attack Tweaks author, whose beta.6 is the known-good reference
here.

**Method: static only.** Client 26430625 (`enshrouded.exe` 5d9ef2f1...) and server 26430253 (`enshrouded_server.exe`
f0d824be...), read with capstone 5 and the `.pdata` table from scratch copies; the reflected layouts in `sigdb/types/`;
sigdb through `tools/sigport/sigdb_check.py`. Inputs that were read, never run:
- CATT beta.6's DLL: the CIL of `AttackSequences.For` / `AnimationFor` / `OverlayFor`, `ScaleAttackClock`,
  `ScalePoseDelta`, `ScaleBowTiming` and `AttackRoute.Matches`, read from the file's method bodies;
- the author's native notes;
- four ItemInfo resources that the lab-catt lane decoded (`dev31/out/lab-catt/kfc/items`): Weapon_T1_1H_Sword_01,
  Tool_T1_Axe_Scrap_Grassland, Tool_T1_Pickaxe_Scrap_Grassland and Weapon_T1_2H_Bow_01, with their sequences and triggers;
- the lab's measured sequence ids per weapon (`dev31/out/lab-catt/runs/s3-catt`).

No game was launched.

## How the two classify

- **CATT beta.6** routes by the running sequence's id alone (`ActionSequence +0x00`). There are 31 melee ids
  (`AnimationFor`, each with its graph state), 11 tool ids, and one bow id, `0xAC0ABF5D` (overlay route 1).
  `ScaleAttackClock` scales the elapsed time of any sequence in the table. `ScalePoseDelta` scales the graph only while
  the bound state or overlay matches the route.
- **Kiln** classifies by the action's trigger (`triggerContext.triggerType` +0x18) and its used item's equipment slot
  (`triggerContext.usedItem.itemId` +0x38, through kiln.items' catalog), plus the ranged weapon type from site 10. This
  covers every weapon with no per-weapon table. Its gaps are the actions that the game starts with another trigger,
  and items in another slot.

## Route by route (the four decoded items)

| Item | Sequence | Trigger (item data) | CATT beta.6 | Kiln 31.31 | Kiln 31.32 |
|---|---|---|---|---|---|
| Sword | `0x94D4E0D6` | Primary, Heavy (airborne) | Melee | Melee | Melee |
| Sword | `0x9654309F` | Heavy (grounded) | Melee | Melee | Melee |
| Sword | `0x27627B22` | Primary (IsEvading, skill) | Melee | Melee | Melee |
| Sword | `0x17844CD0`, `0x447909ED` | combo follow-ups (lab) | Melee | Melee (see 3) | Melee |
| Sword | `0x862D3872`, `0xBEAB0AAA` | Primary airborne, Heavy slam (skills) | - | Melee | Melee |
| Sword | `0x10EE9EF2` | SpecialAbility (skill) | - | - | - |
| Axe (slot Tool) | `0x62E3EC63`, `0x38C582A0` | Primary | Tool | Tool | Tool |
| Axe | `0xC4567D9F` | follow-up (lab) | Tool | Tool | Tool |
| Axe | `0x1751FA18` | SpecialAbility (skill) | Tool | **-** | Tool |
| Pickaxe (slot **BuildTool**) | `0x38C582A0`, `0x6BC5D8B1` | Primary | Tool | **-** | Tool |
| Pickaxe | `0xFF31A3F7` | SpecialAbility (skill) | Tool | **-** | Tool |
| Bow (slot RangeWeapon) | `0xFDF03C04` | Primary (the draw) | - | Bow | Bow |
| Bow | the shot (CATT's `0xAC0ABF5D`) | ExternalAbortAndOverride (24), from server_player_ranged_weapon | Bow | **-** | Bow |

CATT's other ids couldn't be named without the game's data: 26 more melee ids (other weapon classes) and the tool
ids `0x3790059C`, `0xA40B48BA`, `0x6C20F4CA`, `0xBB902A85` and `0xE019A821`. From 31.32, kiln.log names whatever Kiln
leaves at the game's timing while a rate is set (finding 6).

## Findings

### 1. Bows: the shot never ran at the bow rate (fixed)
`server_player_ranged_weapon` starts the shot sequence itself. It passes trigger `0x18` (ExternalAbortAndOverride),
and the bow (`RangedWeapon.triggerWeaponInstance`, +0x54) as the used and cost item:
- **S:** `0xD9414 mov word [rsp+0x20], 0x18`, then `0xD9430 call 0x36A80`. The arguments are rcx = out, rdx =
  ActorInput, r8 = {entity, time}, r9d = the sequence id from `0x40720`, then the trigger, `RangedWeapon.currentTrigger`
  (+0x51), the weapon instance (`[rbp+0x1E0]` = +0x54) and the ammunition instance (`[rbp+0x1B0]` = +0x68).
  `0x36A80` clears the 0x170-byte context, writes the trigger at +0x20 and the input type at +0x22, and copies the item
  into +0x24 (costItem) and +0x38 (usedItem).
- **C:** the same at `0x2ED474` / `0x2ED490 call 0x219AE0` (instruction for instruction).

That's the only sequence start in the program that carries an item. The bow's own item data has only Primary
(`0xFDF03C04`) and SpecialAbility, and CATT's one bow route (`0xAC0ABF5D`) isn't in that list. So the shot is this
start.

**Review of 31.32, S:** the start sits in the state switch on `RangedWeapon.stateMachine.currentState`
(`0xD7EE6`) under AimAndCharge (2, `0xD865A`), and its sequence id is the FNV-1a (`0x40720`) of the sequence that
`0x20D360` looks up for trigger Primary (Heavy when `currentTrigger` is 2, `0xD87A7`) in the ammunition's item, else
the weapon's (`0x93B5B0` on `[rsp+0xD8]+8`, then `[rsp+0xD0]+8`). The lab saw one `0xAC0ABF5D` start per shot
(`lab-catt/runs/s0d-bow2`, 1.5 to 2 s each). Program-wide, the other trigger-24 starts that carry an item are not a
player's ranged weapon: `0x36B60` (used and cost item) from toggle_actor_update, trap_actor_events and trap_actor_update
(props, not players) and from player_control_action_sequence's fuel-item path (`0xB8630`, the refusal sequence
`0x49C06267` of a water container); `0x369D0` (no item) followed by a used-item write in player_cooking (`0xD0B22`, the
food). Every other trigger-24 start goes through `0x369D0`, which clears the context (falls, deaths, the hit events'
`0xD784F`), and none writes a used item in the 40 instructions after it. Interrupts, staggers and dodges use their own triggers (HitReaction,
Evade) through the same writers. So trigger 24 with an item classified Bow is the shot. Kiln's Bow route accepted only Primary triggers. The draw was scaled and the charge and fire durations divided,
but the shot and its recovery played at 1x: the arrow left at the game's time, and the shot sequence held the next
draw. The client copy replicates the trigger (finding 3), so presentation missed it too.

**Fix (`speed_core.h` `classify`):** Bow also takes trigger 24 for a ranged item, still only while the ranged weapon
type is Bow. Falls and deaths use trigger 24 through the other writer (`0x369D0`), which clears the context, so they
have no item and stay at the game's timing. A staff's shot isn't a bow either. Test: `speed_test` `routes` and
`sequence_hook` (authority, prediction and presentation).

### 2. Tools: pickaxes fell through, and so did the tools' skill swings (fixed)
- **The pickaxe's equipment slot is BuildTool (3), not Tool (2):** `Tool_T1_Pickaxe_Scrap_Grassland`, category
  BuildTools, `equipment.slot` BuildTool. The axe is Tool. `item_kind_of_slot` knew only Tool, so kiln.items' catalog
  left every pickaxe out, and pickaxe swings kept the game's timing on every route. BuildTool is shared with the
  Construction Hammer and the blueprint shapes (docs/re/building.md), which have no item entity. Gear alone (HasPIDE,
  what `KilnItemInfo.gear` reports) is not enough: the water containers (the Watering Can and the Portable Water Pump,
  category BuildTools) have an item entity for their fuel (HasPIDE, UsesFuel; docs/re/items.md "Where the capacity is"),
  and their Primary use goes through player_control_action_sequence's fuel-item path (S `0xB8630`: `test [info+0x5D8],
  0x2000` UsesFuel, then the item's sequence with trigger Primary or Secondary at `0xB8DF6`). Their equipment slot isn't
  in the four decoded items, but their category is the pickaxe's: if they sit in BuildTool, a gear rule speeds up
  watering at the tool rate. The decoded pickaxe's flags are HasPIDE, IsTerraformer and IsSalvageable.
  **Fix:** `item_kind_of(slot, item_flags)`: a BuildTool item that is gear and digs (HasPIDE and IsTerraformer, ItemFlag
  bits 1 and 7) is Tool. kiln.log now counts the classified items per kind.
- **The tools' skill swings are SpecialAbility (15):** the axe's `0x1751FA18` and the pickaxe's `0xFF31A3F7`. CATT
  routes both as tools. **Fix:** Tool takes SpecialAbility too. A weapon's special (the sword's `0x10EE9EF2`) stays the
  game's, as in CATT.

Tests: `speed_test` `routes`.

**Which items are Tool now:** every item in the Tool slot (axes, and the other Tool-slot items) and the BuildTool items
that are gear and dig (pickaxes). These fall through to nothing: the Construction Hammer and blueprints (BuildTool, no
item entity), the water containers (gear, but no terraformer), a rake (no item entity: docs/kiln/services/items.md),
the grappling hook (HookShot), the glider, shields, spells, and anything without a slot.

### 3. Melee: the routes cover the decoded weapon's attacks, combos included (verified)
Combo follow-ups (`0x17844CD0`, `0x447909ED` for the sword, `0xC4567D9F` for the axe) aren't in the item's sequence
list, so the question was what context they carry:
- **S `0x35110`:** when the input matches an open follow-up, it copies `ActorInput + 8` (the input's trigger context,
  0x170 bytes, loop `0x35650..0x356D5`) into `FollowUp.context`. After a comparison of item-instance fields
  (`0x35730..0x3574F`), it sets the context's sequence id to `preconfiguredSequence` (+0x170). Then `wasTriggered` is
  set (`0x3576C`).
- **S `0x36E80`:** the routine that calls the advance helper (site 03). It walks the six follow-ups (`Actor+0x1D8`,
  stride 0x1A8, up to 0x9F0). For a triggered one whose time has come, it copies `FollowUp.context` (`0x37230..0x372C3`)
  into the new sequence's start (`call 0x36680`).

So a follow-up runs with the input's trigger (Primary or Heavy) and the held weapon as the used item, and Kiln
classifies it. **The client copy** (`actor_network_to_client`, C `0x26DF40`) rebuilds the context from NetworkActor
(`0x26E372`: triggerType +0xCC into +0x18; `0x26E3EC`: usedItemId +0xC8 into +0x38), so presentation classifies the
same way.

Static analysis found no melee gap in the routes. What only a game can show for melee is under "Not seen in a real
game".

### 4. Replication: a joined player usually got neither the rates nor the items (fixed)
- **The server sent each client its state once, at `NetPeerReadyEvent`.** That event fires when the Kiln handshake is
  done. A Kiln client sends HELLO one second after its transport comes up, which is during the loading screen
  (docs/kiln/network.md, "Join handshake").
- **The client dropped what arrived before it was in game.** `ActionSpeedRelay.OnRates` and `OnItems` dropped a
  message when `!IsJoinedClient()`, meaning "a host's own copy". `Client.IsRemote` is false on the loading screen
  (`ClientState.Menu` is "main menu or loading screen").
- **The server never sent it again** until a value changed. The items `Sweep` sent once per process, before anyone
  joined.

So a guest of a host or a dedicated server applied nothing. Its own prediction and presentation stayed at 1x while the
authority ran fast, and without the item list it couldn't classify even with rates. A client whose `kiln:speed` channel
came after its handshake (announced again later) was never served either. Single player and the host's own player
weren't affected.

**Fix:**
- A client keeps the server's view and items whatever its state, and applies the view once it is in game
  (`ActionSpeedState.CheckSide`, watched from the first message). Only a host drops its own copies (`Client.IsHosting`).
- The server serves each Kiln client again once it has a player, and also a client whose channel came later
  (`ActionSpeedRelay.Due`, every 50 steps). The server has the player's entity from the client's Gameplay Ready, which
  the client sends near the end of its loading (docs/kiln/network.md, "Clients without Kiln"), so whether a guest on
  31.31 (which drops what arrives before it is in game) is in game by then isn't known.
- kiln.log says what was sent and received (a client logs the server's rates when they differ from the last it got:
  the server sends the whole view on every change a mod makes).

**No wire change:** `kiln:speed` v1, the same two messages and codecs (`EncodeRates`/`DecodeRates`,
`EncodeItems`/`DecodeItems` are untouched), `required: false`. **Mixed versions:** a 31.32 guest of a 31.31 server now
gets that server's rates, and classifies with 31.32's routes, so its own bow shots and tool skills are predicted at the
rate while that server runs them at the game's timing (the server stays in charge; its corrections win). A 31.31 guest of
a 31.32 server classifies with 31.31's routes: its shots and tool skills stay at the game's timing on its side while the
server runs them fast. Pickaxes follow the server's item list either way, unless the guest's own catalog was read (it
played single player or hosted in that process), which then classifies.

Tests: `Kiln.Contract.Tests` `ActionSpeedStateTests` (`What_the_server_sends_while_the_client_is_still_loading...`,
`A_host_drops_its_own_copies`, `The_server_serves_each_kiln_client_again...`,
`A_client_logs_the_server_s_rates_when_they_change...`).

### 5. Status didn't say when nothing was classified (fixed)
`ActionSpeedStatus.Reason` ignored `KILN_SPEED_ITEMS`: with no item list, nothing scales and the status said all was
well. It now says "no items are classified yet". Test: `Status_says_when_no_item_is_classified_yet`.

### 6. kiln.log couldn't show what was scaled (fixed)
31.30 and 31.31 log what resolved and when the links go active, but not what the clock did. From 31.32, about once a
minute while it changes, `speed:` gives:
- the sequence steps scaled per kind, the graph evaluations, the bow parameter blocks and the runs outside a wrap;
- up to six (trigger, used-item class) pairs that the routes left at the game's timing while a rate was set, with the
  last unclassified item id.

Steps without an item (idle, falls, deaths, unarmed) aren't listed. The counters are relaxed and sit in the existing
hook path (no allocation there; the line is built on the tick, at most once a minute); nothing runs while every rate is
1. The minute is the clock's, not 2048 steps (a client world steps once a frame, and a host's two worlds both call).
Test: `speed_test` `census`.

## Checked and fine
- **Sites:** `sigdb_check` on both exes. `combat.action_speed`, `combat.action_speed.client` (C), `combat.bow_timing`
  and `combat.melee_sampling` are on. Every speed RVA equals the author's: SeqClock C 0x21A83F / S 0x377DC, GraphBind
  0x286080 / 0x97D70, GraphEval 0x92ED10 / 0x7673F0, BowTiming 0x2EBE15 / 0xD7DB5, sampler sites as in
  docs/re/action-speed.md. The constants are `seq.modrm` 0xA7 / 0x86, `graph.server_actor` 0x84 (= -0x7C),
  `graph.client_actor` 0x14 and `bow.params` 0x1B0. The build records list the same.
- **What Kiln scales:**
  - the sequence clock, for every classified step: hit windows (SpawnImpact events), combos, recovery;
  - the graph delta of the whole instance while a classified action runs;
  - the bow's fresh charge and fire durations, the same arithmetic as CATT's `ScaleBowTiming` / `ShortenBowDuration`.

  CATT confines the graph to the matched state or overlay, so Kiln scales more of it, not less.
- **SetDefault on the authority:** `Write` → `Apply` → `set_rates` installs the links and wraps on the first value
  other than 1. A guest's table comes from the relay (finding 4) and installs its prediction and presentation links the
  same way.
- **Clamp and the sampling threshold:** [0.5, 10] and above 2.0, the same as CATT, so nothing is cut off.
- **CATT's 0.25 s is a gate on the game's step, not a cap on the scaled one** (review of 31.32). `ScaleStep` scales
  the sequence step only when `0 < ns <= 250,000,000` and `ScalePoseDelta` the graph delta only when `0 < s <= 0.25`;
  the product is not capped. So at 10x a 41 ms server step becomes 0.41 s of pose and sequence in both, and CATT's pose
  doesn't fall behind. The real difference was a step longer than 250 ms (a stall: a save, a hitch, a client frame
  after loading): CATT kept the game's time for it, Kiln multiplied it (a 600 ms stall at 10x put 6 s of a swing into
  one step, every hit window at one pose). **Fix:** Kiln gates the same way
  (`speed_core.h` `kStepLimitNs`, `kDeltaLimitS`); such a step keeps the game's time on both and isn't counted as
  scaled. Test: `speed_test` `arithmetic`, `sequence_hook` and `graph_hooks`.
- **Capability reasons:** the rows lower `combat.action_speed`, `combat.bow_timing` and `combat.melee_sampling` with
  the native detail, and `combat.action_speed.prediction` with WrongSide on a dedicated server. One cosmetic point:
  missing sites are reported as Faulted (the core's sigdb row already says SymbolMissing).

## Not seen in a real game
- The shot scaled at the bow rate: arrows per second at 1.5x and 3x, against CATT beta.6 (lab 1.5x: charge 0.667 s,
  fire 0.333 s, draw to ready 750 ms).
- Pickaxe swings at the tool rate, and the axe's and pickaxe's skill swings.
- A guest of a host and a client of a dedicated server: their own swings and shots predicted at the rate. Look for
  `action speed: the server sent the rates: ...` and `... classified items` in the guest's kiln.log, and
  `action speed: sent <name> (0x.., player N) ...` twice per join in the server's.
- Melee in a real game, which statics can't settle: hits per swing at 2x, 3x and 10x, and whether a weapon class
  outside the four decoded items starts its attacks differently (through an Ability item, or another trigger). The
  census line names those.

## What to look for in p0nx77's logs (31.30 / 31.31)
| Failure | kiln.log on that build |
|---|---|
| Nothing resolved | `speed: combat.action_speed is off on this game build ...`, `speed: resolved: sequence clock NO ...` |
| No wraps | `speed: kiln.world's program wraps are not there ...`, `speed: kiln.world refused the ... wrap of ...` |
| Never activated | no `speed: active: sequence clock on, graph on, bow timing on` after CATT set its values; `action speed: the rates are kept but nothing is scaled ...` |
| No items on the server or host | no `speed: N of M items classified ...` line |
| Bow shot at 1x (finding 1) | no line: `active` and `items classified` look normal. It matches "bows not firing faster" on every route |
| Pickaxe at 1x (finding 2) | no line; the classified count leaves pickaxes out |
| A guest got nothing (finding 4) | the **guest's** kiln.log has no `speed: active:` line while the host's or server's has one (a guest only activates when the server's rates reach it) |

On 31.32 the census line (`speed: sequence steps scaled: ...; kept the game's timing while a rate was set: ...`) answers
"was it scaled" per kind on each side. The relay lines show the join.
