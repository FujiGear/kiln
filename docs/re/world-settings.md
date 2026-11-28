# A hosted world's own settings (`keen::ecs::GameSettings` in the world save slot) on the game client

Client build 26430625 (`enshrouded.exe` sha256 `5d9ef2f1…`, image base `0x140000000`, RVAs below). Static analysis only
(capstone over the PE image, a `.pdata` caller walk, `tools/sigport/sigdb_check.py`); the game was never run. A read-only
copy of the exe: `/mnt/Dongus/kiln-wave/sfi/out/binaries/client-26430625/enshrouded.exe`. For the dedicated server's
settings (the live block, the reflection, `enshrouded_server.json`) see [settings.md](settings.md); this page is what
`Settings.Save()` does on a client-hosted or single-player world (feature `settings.world_save`,
`sigdb/symbols/client.d/settings.json`, `native/services/settings/world_save.cpp`).

## 1. Where a hosted world's settings live

Three copies of the same 144-byte block:

| Copy | Where | Who writes it |
|---|---|---|
| The world's own settings | the world's save slot record in the game's save system (Save2): record `+0xD8` (144 bytes), its `gameSettingsPreset` at `+0xC0` | the world menu's difficulty dialog (section 3), saved with the slot (section 4) |
| The session's host settings | the client app's session object `+0x35080` (144 bytes), preset `+0x35110`, "set" byte `+0x35118` | filled from the world's record when the world starts (section 2) |
| The live block | the GameServer instance `+0x1758` points at the session's host settings: the same memory | kiln.settings' `Set`, the in-game admin action (`admin_player`) |

So kiln.settings' live writes change the session copy only. Nothing copies that back into the world's record: the record
changes only through the difficulty dialog's message (section 3), and the dedicated-server path (`enshrouded_server.json`)
does not exist on a client.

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
  is running), independent of the world's own 30-second autosave (`requestServerSave`, saves.md).

## 4. What kiln.settings does (Save() on a client-hosted world)

1. On the tick thread (server world): the instance's slot (`+0x1754`, set) must be the save system's current world and its
   record loaded; the live block is read; every setting inside the record's 144 bytes is held (all 38 on this build), any
   other would be refused by name; the bytes to store are the record's block with every held setting's live bytes.
2. Posted to the client world (`post_world(KILN_WORLD_CLIENT)`), which steps on the game's main thread, the thread of the app's
   0x1D handler and of the slot pump: the checks again, then `WorldSettingsStore(save2, bytes, Custom)` under a guard, then a
   read-back (block, preset 4, state 4). Without the symbol (a later build) Kiln writes the same three fields itself (warned
   once). The pump writes the slot as for the menu's own change.
3. Not changed: the live block (it already holds the values), the session copy, the running server.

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

Feature `settings.world_save`: every constant above (the store's symbol is optional: without it kiln.settings writes the
record itself). Client only; the dedicated server's composition has none of these names. Checked by
`tools/sigport/tests/test_settings_world_save.py` (`KILN_SETTINGS_CLIENT_EXE=<copy of 26430625>`).

## 6. Open questions (not seen in a game)

- That the client world steps on the same thread as the app update (the save pump, the 0x1D handler): Kiln's core says the
  client world steps on the main thread; the app's update is reached from the same frame (static).
- That the pane shows the saved values with the preset "Custom" after a Kiln save (it reads the same record through 0x1C).
- `GameSettingsPresetsResource`'s min/max on this build (a game resource, not read): kiln.settings warns about values outside
  the readme's ranges, which the game may clamp at the next start.
- Whether a joined player's own copy of a world (their saves) has a record: Save() refuses on a joined client.
