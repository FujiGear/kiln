# A hosted world's own settings (`keen::ecs::GameSettings` in the world save slot) on the game client

Client build 26430625 (`enshrouded.exe` sha256 `5d9ef2f1…`, image base `0x140000000`, RVAs below). Static analysis only
(capstone over the PE image, a `.pdata` caller walk, `tools/sigport/sigdb_check.py`); the game was never run. A read-only
copy of the exe: `/mnt/Dongus/kiln-wave/sfi/out/binaries/client-26430625/enshrouded.exe`. For the dedicated server's
settings (the live block, the reflection, `enshrouded_server.json`) see [settings.md](settings.md); this page is what
`Settings.Save()` does on a client-hosted or single-player world (feature `settings.world_save`,
`sigdb/symbols/client.d/settings.json`, `native/services/settings/world_save.cpp`).

## 1. Where a hosted world's settings live

Four copies of the same 144-byte block:

| Copy | Where | Who writes it |
|---|---|---|
| The world's own settings | the world's save slot record in the game's save system (Save2): record `+0xD8` (144 bytes), its `gameSettingsPreset` at `+0xC0` | the world menu's difficulty dialog (section 2), written to the slot by the slot pump (section 3); read back from disk when a world is left (section 3b) |
| The running world's copy | Save2 `+0xB7370` (144 bytes), its preset `+0xB7358`, for the world the save system loaded (slot id `+0xB7297`) | filled from the slot's file only when the world loads; **the world's own saves write the slot's settings from it** (section 3b) |
| The session's host settings | the client app's session object `+0x35080` (144 bytes), preset `+0x35110`, "set" byte `+0x35118` | filled from the world's record when the world starts (section 1, below) |
| The live block | the GameServer instance `+0x1758` points at the session's host settings: the same memory | kiln.settings' `Set`, the in-game admin action (`admin_player`) |

So kiln.settings' live writes change the session copy only. Nothing copies that back into the world's record or the
running world's copy: the record changes only through the difficulty dialog's message (section 2), the running copy
only at the world's load, and the dedicated-server path (`enshrouded_server.json`) does not exist on a client.

### The save slot record (Save2 world slot)

`ResolveWorldSaveSlot(save2, slotId)` `0xE16520`: record = `save2 + 0x990 + storage * 0xE60 + (index) * 0x170`, where the slot
id's high byte is the storage (`< 2`, checked by `0xEA52C0`) and its low byte is `index + 1` (`index < 10`, `0xE165BF`).
Record (`0x170` bytes):

| Offset | Field | Evidence |
|---|---|---|
| `+0x00` | u8 state: 0 empty, 2 loaded (clean), **4 changed** (the save system writes the slot), 6 delete; 2..6 count as loaded (`0xDEA1B0`'s table) | `0xE23B83` / `0xE1523E` / `0xE23485` set 4 after a change; `0xE28284` sets 2 when it takes the record; `0xDDCD08` sets 6 |
| `+0x58` | the world's name: `{char* data, u64 length, u64 capacity, grow fn}` | rename (app message 0x18) `0xE151E0`: `lea rcx,[rbx+0x58]` then the string assign `0x2AE910`, then state 4 |
| `+0xC0` | u8 `gameSettingsPreset` (0 Default … 4 Custom) | getter `0xDE77B0` (`movzx eax, byte [rbx+0xC0]` at `0xDE77F2`) |
| `+0xC8` | u64 (written by `0xE23430`, then state 4) | not needed here |
| `+0xD8` | the world's `keen::ecs::GameSettings`, 144 bytes | getter `0xDE7750` (`lea rcx,[rbx+0xD8]` at `0xDE7790`); the store `0xE23AC0` |

The save system knows the current world: u16 slot id at `save2 + 0x1192BB`, a "set" byte at `+0x1192BD` (both read by
every current-world accessor: `0xDE7750`, `0xDE77B0`, `0xE23AC0`, `0xDDCC80`; set by `0xE23A50`, app message 0x16).

### The server world's instance (how it maps to the record)

The play state (`0x854250`) starts the server with parameters built at `0x854F45`–`0x855138`: the settings pointer is
`session + 0x35080` when its "set" byte (`+0x35118`) is 1 (`0x854FA7`–`0x854FB2`), the preset `session + 0x35110`
(`0x854FB6`), the slot id `session + 0x35078` and its "set" byte `+0x3507A` (`0x8550C4`–`0x8550F3`, logged `[play] Load local
save Slot: '%k'`); `StartScene` `0xE5D2C0` queues them (command 4, `0xE58FC0`); the server manager (`0xE61110` →
`0xE5D390`) passes them to `InstanceInit` `0xE4F4B0`, which copies:

| Instance | From | At |
|---|---|---|
| `+0x1754` u16 world slot id, `+0x1756` u8 slot set (0 = an adventure) | start parameters `+0x1C` / `+0x1E` (InstanceInit's `+0xA0` / `+0xA2`) | `0xE4F627`, `0xE4F637` |
| `+0x1758` the settings block pointer, `+0x1760` the preset | start parameters `+0x00` / `+0x08` (InstanceInit's `+0xA8` / `+0xB0`) | `0xE4F649`, `0xE4F65D` |
| `+0x1C8` the save system (Save2): the object the app's message handler passes to the store (`app+0x140`, `0x873FBB`) | the start parameters' `+0x68` points at `{play+0x138, play+0x130, play+0x140}` (`0x854F5A`–`0x854FF9`); InstanceInit copies the third (`+0x78`) | `0xE4F6DA` |

`ApplySettings` `0xE53A10` then logs `[server] Game Settings '%k'` (`0xE544F8`) and sets the send flag `+0x18E0`
(`0xE544C6`), as on the dedicated server.

### When the world starts: the record becomes the host settings

`EnsureHostGameSettings(app)` `0x870C60` (from the play state `0x87CAA8`): when the session has no host settings yet, the
preset is the current world's (`0xDE77B0`; an adventure's own preset otherwise); **only with Custom (4)** (`0x870D4B`
`cmp dil, 4`) it takes the record's block (`0xDE7750`) and clamps every float factor, `fromHungerToStarving`, the two day
lengths and `flameLevelFogRemoval` into `GameSettingsPresetsResource`'s min/max (`0x3D1D30`: `minss`/`comiss` per
field, `cmovg` for the `keen::Time` fields, a byte clamp for `+0x89`); any other preset copies that preset's block from
the resource (`0x870DCC`, stride `0x98`). Then `session + 0x35080..` = the block, `+0x35110` = the preset, `+0x35118` = 1
(`0x870E63`–`0x870EE3`). So the world starts with its record's values only when its preset is Custom, and a value
outside the game's own range comes back clamped.

## 2. How the game's own menu changes them

The world settings ("Difficulty") are edited in the main menu's world inspector (`[GameUi] Open World Inspector V2 Edit
Pane`, `0xC8A7D0`, reached from the world browser `0xC87950` → `0xC5EF50`). Its difficulty dialogs
(`doDifficultyPresetSelectionV2` `0xB91B40`, `editDifficultyDialogWindow` `0xBA24D0`) post one UI→app message:

- `0xD75E50` (the dialogs' only call at `0xB92711` and in `0xBA24D0`): message **0x1D**, `{u8 type, u16 slot, …, GameSettings
  at +8 (144 bytes), u8 preset at +0x98}` into the UI→app queue (`ui+0xD0 → +0x33CE0`, `0xD75E73`).
- The app's message dispatcher `0x873710` (main thread; jump table `0x874DDC`/`0x874D04`) handles 0x1D at `0x873FAF`:
  `WorldSettingsStore(app.save2, &msg[8], msg[0x98])`.
- **`WorldSettingsStore` `0xE23AC0`** (sigdb `settings/WorldSettingsStore`): returns at once unless the save system is
  ready (`+0x980 != 1`, `+0x984 == 3`) and a current world is set; resolves it (`0xE16520`), checks the record is loaded
  (`0xDEA1B0`), copies the 144 bytes to `+0xD8` (nine `movups`, `0xE23B1E`–`0xE23B86`), the preset to `+0xC0` (`0xE23B7C`)
  and sets the state to 4 (`0xE23B83`). Its only caller is the 0x1D handler. This is the "apply and store" path: it marks
  the save dirty (state 4), it does not touch the running server.
- When the pane opens it posts 0x1C (`0xC8ADA9`); the handler `0x873F02` copies the current world's record (`0xDE7750`,
  `0xDE77B0`) into the UI model (`app+0x270 → +0x12CC0`, preset `+0x12D50`, revision `+0x12D58`), which the pane shows.

The in-game admin action (`admin_player`, program descriptor `0x1E20C50`, run `0x2D0110`; as on the server: settings.md
section 3) changes the live block only. Neither it nor anything else calls `WorldSettingsStore`; the client program
`client_update_game_settings` (`0x307EA0`) only copies a `GameSettingsChangedEvent` into the client world. So a change made
while the world runs (by the admin action or by kiln.settings) is not saved with the world by the game.

## 3. How the save writes them

- The save system's slot pump `0xE2F410` (main thread: app update `0x8580B0` → `0xDEA2A0` → `0xE2F410`) walks both storages'
  ten records (`0xE2F670`–`0xE2F6EB`); for a state 2..6 record it calls `0xE28260`, which for **state 4** sets the record to 2,
  copies the record (header, metadata through `0xDD1310`, the 144-byte block `+0xD8`…`+0x168`) into the slot job at
  `save2 + 0x2650` (`0xE282AD`–`0xE28332`; the block lands at `save2 + 0x2728`) and marks the job pending (`+0x18E = 1`,
  `0xE28342`). The pump then wakes the save thread (`save2 + 0xB7294 = 5`, `0xE2F6F9`). One record per pump; a busy job waits
  for the next update.
- The save thread runs the job in `0xDFB950`: `0xE38470(…, &job+0x20, …)` with the job's block (`lea rax,[rbx+0x2728]`,
  `0xDFBBE1`) writes the world slot's container; on failure `[save2] Failed to save to slot %k, %k` (`0xDFBC35`); after three
  failed tries the pump gives up with `[save2] Failed to %k WorldSlot %k %k` (`0xE2F48A`, `0xE2F4C8`).
- So once a record is at state 4 the game writes the slot at its next save-system update (within a frame unless a write
  is running), independent of the world's own 30-second autosave (`requestServerSave`, saves.md). For the loaded world's
  slot the job uses the loaded world's data (`0xDFBA38`: job slot == `save2 + 0xB7297`), else it loads the slot's file
  first (`[save2] Failed to load slot %k for updating metadata`, `0xDFBAED`).

## 3b. The running world's own saves, and leaving the world (why 31.31's Save() was lost)

netjunk (31.31, 2026-11-29): every `Save()` logged "the world's save slot record holds them with the Custom preset and is
marked for writing (the game's own store)", the world closed, and the main menu and every later start had the old values.
The record store and the slot pump worked; two later steps of the game put the old values back:

- **The world's load fills a copy.** The save thread's command 1 (`0xE16EF0` → `WorldLoad` `0xDEAB20`, requested by
  `0xDEBE70` from the server's `ApplySettings` `0xE53A10`) reads the slot's file (`0xDEC1F0`) into
  `save2 + 0xB72B8` (the slot's metadata, the same layout as record `+0x20..+0xD8`: its preset at `+0xA0` =
  `save2 + 0xB7358`) and `save2 + 0xB7370` (the 144-byte settings), and the slot id into `+0xB7297` (u16).
- **The world's own saves write that copy.** Command 2 (`WorldSave` `0xE1B550`, requested by `0xE24720` and committed
  by `0xDE3300`, both from the server's save state machine `0xE67410` on the GameServer thread) writes the whole slot
  container: the info entry (id 0xA, `0xE3AC00`) from `lea r8, [rsi+0xB72B8]` (`0xE1B931`) and, when
  `cmp byte [rsi+0xB7358], 4` (`0xE1BA8F`), the settings entry (id 0xB, `0xE34510`) from `lea r8, [rsi+0xB7370]`
  (`0xE1BB00`). Nothing refreshes the copy from the record: the only other writer of `+0xB7370`, the leaf `0xE23010`
  (nine `movups` into it), has no caller and no pointer to it anywhere in the image; `+0xB7358` and `+0xB72B8` have no
  other writer by displacement (a scan of `.text`). The job reset `0xE15F00`, called with `save2 + 0xB7290` (by the
  load, by leaving the world `0xDDF650`, by the slot pump's job for another slot `0xDFB950`, by `0xDF7F00`), zeroes the
  copy and the loaded slot through that base (`+0x7`, `+0xC8`, `+0xE0..`); it never copies the record in. So every
  save of the running world (the autosave, a player leaving, the shutdown save: netjunk's log has Kiln.Saves' "player
  left" and "shutdown" saves at 10:58:42) wrote the settings and preset the world had when it loaded, over what the slot
  pump had written at 10:58:29.
- **Leaving the world reads every slot back.** The play state's exit (`0x855D10`) calls `0xDDF650`, which drops the
  loaded world (`0xE15F00`) and sets `save2 + 0x984 = 1`, `+0x980 = 1`; the save thread then reads every slot record from
  disk again (`0xDDF360` → `0xE16650`). The record, which the main menu shows and the next start uses, so held the old
  values again.
- **The save thread's flag.** `save2 + 0xB7290` (u32) is 1 from a job's commit until the save thread finishes it; the
  save request `0xE24720` refuses while it is 1, and the game's accessors of the loaded world's data (`0xDE47C0`,
  `0xDE6250`, `0xDE7250`) return nothing then. Who sets it (an `xchg` of 1, then the save thread's event `0xF51190`):
  - `0xDE3300`: the world's save (command 2), from the server's save state machine `0xE67410` (state 4 requests it with
    `0xE24720`, fills the save in the same call, state 5 commits it) on the **GameServer thread**: thread "GameServer"
    `0xE52690` (created at `0xE4D7E8`) -> `0xE61110` -> `0xE5FA70` -> the save tick `0xE66750` -> `0xE67410`;
  - `0xDEBE70`: the world's load (command 1), from the server's `ApplySettings` `0xE53A10`, at the world's start;
  - `0xE23770`: command 3 (set by `0xDF7F00`, which first resets the loaded world), from the app update `0x87C220`;
    it writes other files (`+0xB7798`, `+0xB7780`), not the world's slot;
  - `0xE2F410`: the slot pump's job (command 5, `0xDFB950`); for the loaded world's slot it writes the staged record
    (`+0x2670` info, `+0x2728` settings, through the same writers `0xE3AC00` / `0xE34510` as `WorldSave`) and reads
    only the 20 bytes at `+0xB72A4` of the job, not the copy.

  The save thread stores 0 when a job is done (`0xE1752E` after commands 1-3, `0xDFBCAF` after the pump's job). So a
  world save can start at any moment of the main thread: a check of the flag there does not hold it off. On the
  GameServer thread, between two calls of the save state machine, either a save is committed (the flag is 1) or none can
  start before that thread's next call: a write made there while the flag is 0 cannot meet `WorldSave` reading.

## 4. What kiln.settings does (Save() on a client-hosted world)

1. On the tick thread (server world): the instance's slot (`+0x1754`, set) must be the save system's current world and its
   record loaded; the live block is read; every setting inside the record's 144 bytes is held (all 38 on this build), any
   other would be refused by name; the bytes to store are the record's block with every held setting's live bytes.
2. Posted to the client world (`post_world(KILN_WORLD_CLIENT)`), which steps on the game's main thread, the thread of the app's
   0x1D handler and of the slot pump: the checks again, then `WorldSettingsStore(save2, bytes, Custom)` under a guard, then
   a read-back (block, preset 4, state 4). Without the symbol (a later build) Kiln writes the same three fields itself
   (warned once). The pump writes the slot as for the menu's own change.
3. Since 0.2.0-dev.31.34, then posted to the server world (`post_world(KILN_WORLD_SERVER)`, the tick thread: on a hosted
   client the GameServer thread, which commits the world's own saves): while the world flag (`+0xB7290`) is 1 (a save,
   or the world's load, which resets the copy and its slot id first) nothing is written and the job runs again at the
   next server step (up to 600 steps, 10 s); then, when the save system's loaded world is still this slot and the
   current world, the running world's copy gets the same bytes (`+0xB7370`) and the Custom preset (`+0xB7358`), read
   back, so the world's own saves (section 3b) write the saved values, and the slots read back when the world is left
   hold them. A job still waiting when a later Save() is posted is dropped (the later one
   holds every value); one whose world closed (the server world stopped) is dropped with an error line.
4. Not changed: the live block (it already holds the values), the session copy, the running server.

## 5. sigdb (`sigdb/symbols/client.d/settings.json`, over `server.d/settings.json`)

| Name | 26430625 | From |
|---|---|---|
| settings/WorldSettingsStore | `0xE23AC0` | function pattern; captures `save2.world_slot(_set)`, `slot.settings`, `slot.preset`, `slot.dirty`, `WorldSlotResolve` |
| settings/WorldSlotResolve | `0xE16520` | rel32 from the store; probe: `save2.storage_stride` `0xE60`, `save2.slot_count` 10, `slot.stride` `0x170`, `save2.slots` `0x990`, `WorldSlotIdValid` |
| settings/WorldSlotIdValid | `0xEA52C0` | rel32; probe: `save2.storage_count` 2 |
| settings/WorldSettingsCustom | `0xDE7750` | rel32 from `EnsureHostGameSettings`' Custom branch (`preset.custom` 4); second votes for `save2.world_slot(_set)`, `slot.settings` |
| @settings/WorldSlotRename.fields | in `0xE151E0` | `slot.name` `0x58`, a second vote for `slot.dirty` |
| @settings/InstanceInit.fields | in `0xE4F4B0` | `instance.slot` `0x1754` (next to a second vote for `instance.settings` `0x1758`), `instance.save2` `0x1C8` |
| slot.settings_size 144, slot.loaded_min 2, slot.loaded_max 6 | fixed | the store's nine moves; `0xDEA1B0`'s table |
| @settings/WorldSave.fields | in `0xE1B550` | `save2.loaded_slot` `0xB7297` (`0xE1B8D3`), `save2.loaded_preset` `0xB7358` with a second vote for `preset.custom` 4 (`0xE1BA8F`), `save2.loaded_settings` `0xB7370` (`0xE1BB00`) |
| @settings/WorldSaveRequest.fields | in `0xE24720` | `save2.world_job` `0xB7290`, anchored on the request's command 2 (`0xE24783`) |

Feature `settings.world_save`: every constant above (the store's symbol is optional: without it kiln.settings writes the
record itself). The four running-world constants are required since 0.2.0-dev.31.34: without them `Save()` would again
be undone by the world's next save. Client only; the dedicated server's composition has none of these names (on server
26430253 the three `WorldSave` patterns match nothing; the save request's pattern matches once, over the server's own
save system, with its flag at `+0xD8`). Checked by `tools/sigport/tests/test_settings_world_save.py`
(`KILN_SETTINGS_CLIENT_EXE=<copy of 26430625>`, optional `KILN_SETTINGS_SERVER_EXE=<copy of server 26430253>`).

REA's Ghidra provider did not finish importing this 35 MB image within its 330 s start-up limit (2026-11-29); section 3b
was read with capstone over the image and a `.pdata` / displacement / rel32 scan of `.text`.

## 6. Open questions (not seen in a game)

- That the client world steps on the same thread as the app update (the save pump, the 0x1D handler): Kiln's core says the
  client world steps on the main thread; the app's update is reached from the same frame (static).
- That the pane shows the saved values with the preset "Custom" after a Kiln save (it reads the same record through 0x1C),
  and that after leaving the world the slots read back from disk hold them (section 3b).
- That the server world's step, where Kiln writes the running world's copy, and the save tick `0xE66750` run on the same
  thread (static: `0xE66750` is reached only from the GameServer thread's function `0xE52690`; the server world steps on
  the GameServer thread on a hosted client, seen at runtime).
- `GameSettingsPresetsResource`'s min/max on this build (a game resource, not read): kiln.settings warns about values outside
  the readme's ranges, which the game may clamp at the next start.
- Whether a joined player's own copy of a world (their saves) has a record: Save() refuses on a joined client.
