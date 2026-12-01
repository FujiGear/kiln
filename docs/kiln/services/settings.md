# kiln.settings: the server's game settings, live

Reads and changes the running world's game settings, the `gameSettings` block of `enshrouded_server.json` (player,
enemy and boss factors, durability, starving, day/night length, tombstone mode, weather, XP, ...), without a restart,
and on request writes them back to `enshrouded_server.json` so they survive one. Evidence and the per-setting table:
[docs/re/settings.md](../../re/settings.md).

| Layer | File |
|---|---|
| C table | `native/core/abi/services/kiln_settings.h` (`kiln.settings` v1) |
| Native | `native/services/settings/` → `kiln/services/kiln-settings.dll` |
| Symbols | `sigdb/symbols/server.d/settings.json` (features `settings.live`, `settings.resend`, `settings.world`, `settings.daytime`); on the game client also `client.d/settings.json` (feature `settings.world_save`: [Save() in a hosted world](#in-a-game-client-hosted-worlds), evidence [docs/re/world-settings.md](../../re/world-settings.md)) |
| Managed | `managed/services/Kiln.Settings/` → `kiln/host/Kiln.Settings.dll`, static class `Kiln.Settings` |
| Test mod | `mods/tests/settings-test/` |

## What a change does
1. It writes the value into the live `keen::ecs::GameSettings` block, the object every game system reads (the same
   memory the game's own admin menu writes). The server uses it from the next step (see the table for settings that
   apply to the *next* event: a buff, a death, a loot roll, a spawn).
2. It sets the game's own "send the settings to the players" flag: the next server-info message carries the whole block
   to every connected player. A player who joins later gets the block from the game at login.
3. It changes nothing on disk. `Save()` writes the live values into `enshrouded_server.json` with
   `"gameSettingsPreset": "Custom"` (the game ignores `gameSettings` with any other preset), keeping every other key;
   the old file stays as `enshrouded_server.json.kiln-backup`. The server reads the file when it starts (and rewrites
   it in its own format then). In a hosted or single-player world `Save()` writes them into the world's own settings
   instead ([below](#in-a-game-client-hosted-worlds)).

The list is the running build's: kiln.settings reads the block's fields from the game's own reflection. A setting a
game update removed is absent on that build (server 27054986 removed `fishingDifficulty`: 37 settings there, 38 on
26430253): not in `Settings.All`, refused as an unknown name, without a row in the launcher's world settings, and
kiln.log names it once at start ("not on this game build ... absent here"), as information.

No setting needs a restart on the server. A mod's value is not limited to a range (since 0.2.0-dev.32, below): it is
refused only where its kind or its storage needs it, never clamped. `anyValue: true` is needed only for a setting Kiln
does not know on this game build (`SettingFlags.Unknown`).

Readiness: the settings are found at the end of the server's first world step, which is when Kiln loads mods. So
`Settings.Ready` is false during a mod's first `OnLoad`; one step later it is true. The game's own programs start a few
seconds later still (when the scene switches to Run); a change made before that is simply used from then on.

### No limits for mods (since 0.2.0-dev.32)

Owner decision of 2026-11-27: "no limits for mods, allow them to break things". It covers Kiln mods, EMF mods
(`world_setting_set`, [emf-compat.md](../../re/emf-compat.md)) and SET mods (`Admin.changeSettings`,
[set.md](../set.md#adminchangesettings-no-limits-for-a-set-mod)). `Settings.Set` / `TrySet` (and the C table's `set`)
refuse a value only where its kind or its storage needs it:
- a factor: a number, finite, that the game's float32 holds. NaN and infinity stay refused because the formats a setting
  goes through are JSON (`enshrouded_server.json`, which `Save()` writes, and the registry's bounds below), which has
  neither;
- a whole number (`flameLevelFogRemoval`): a whole number that fits the game's field (a byte: 0 to 255);
- a duration: a whole number of nanoseconds that the game's 64-bit count holds (`"45m"` and `TimeSpan` as before; a
  `TimeSpan`, text or number past it, such as `TimeSpan.MaxValue` or `"1e12h"`, is refused, never wrapped around). The C
  table takes a whole number given as a double (`kind` `KILN_SETTING_FLOAT`) for a whole number or a duration too, up to
  that count; past it the refusal says so;
- a switch: on or off; an enum: one of its options.

A value outside the game's own range is set like any other:
- **Min/Max** report the game's own range: the bounds of Kiln's `difficulty` registry
  (`difficulty.<setting>.min` / `.max`, [registries/difficulty.md](../modding/registries/difficulty.md)), which the game
  keeps a world's own (Custom) settings inside when it reads them at start. A bound another mod set through the registry
  counts (with `difficulty.enemyDamageFactor.max` raised to 10, Max is 10); the bounds Kiln widens below do not. Where
  the registry cannot say (no kiln.registry, a bound not mapped on this build), the server readme's range stands. They
  differ in places: `enemyDamageFactor` is 2.5 in the game and 5 in the readme (docs/re/settings.md section 8). kiln.log
  names the ones that differ once, at the start.
- **`SettingInfo.OutsideGameRange`** (`SettingFlags.OutsideGameRange`, C `KILN_SETTING_F_OUTSIDE`) is true while the
  value is outside Min..Max.
- **kiln.log** says it once per setting: `settings: enemyDamageFactor: <mod> set 8, outside the game's own range 0.25 to
  2.5 (...); Kiln widens difficulty.enemyDamageFactor.max for <mod> ...`.
- **It sticks.** The game would take a Custom value back inside its bounds at the next start. So when a Kiln mod or a
  SET mod sets a value outside them, Kiln widens that bound for the mod, as the mod's own layer in the difficulty
  registry:
  - kiln.settings keeps the widened bounds per mod in `kiln/state/settings-bounds.json`
    (`{"format": 1, "mods": {"<mod>": {"enemyDamageFactor.max": 8}}}`, the registry's units: durations in seconds; a SET
    mod's are in a `"set"` section by its folder, `"set": {"myheal": {...}}`, written only when there is one). The
    mod's latest value decides: a value back inside the range drops its widening of that setting. `Reset` (back to the
    world's own value) keeps a widening the mod already has in step with that value, and gives a mod with none no
    widening: the world's own value can be outside the range only through another mod's widening, and removing that mod
    still takes it away.
  - At each start Kiln.Host submits them, before the registry's stage, as each installed mod's batch (stage `final`,
    source `kiln.settings`; a raised max is `{"min": 8, "raiseOnly": true}`, so a bound another mod set higher stays).
    kiln-set does the same for each installed SET mod's (its `"set"` rows) as the mod `kiln-set.<folder>` (below);
    Kiln.Host never reads them.
    registry.json shows the widened bound with the mod as its writer. A mod that is not installed at a start gets no
    layer (kiln.log says whose were left out): removing the mod removes it, as for any registry edit. Later wins, as for
    any registry edit: a later mod's edit of the same bound that no longer keeps the value (a lower max, a higher min)
    decides, and kiln.log names it at the start (`settings: difficulty.enemyDamageFactor.max: <mod>'s 8, then <other>'s 3
    (later wins) ...`).
  - A file Kiln cannot read as a format-1 store (cut short, edited by hand, a newer Kiln's) is never taken for an empty
    one: Kiln.Host says at the start that no bound is widened then, and kiln.settings keeps it as
    `settings-bounds.json.unreadable` before it writes a new store.
  - The value itself survives a restart the way any setting does: `Save()` writes it into `enshrouded_server.json`
    (in a client-hosted world into the world's own settings, [below](#save-in-a-hosted-world)). With the widened bound
    the game keeps it there.
  - Each bound field reaches what its value's type holds (`difficulty` 0.1.1, owner 2026-11-27): a factor's float32
    (±3.4028234663852886e+38), a duration's 64-bit nanoseconds (±9223372036 s), `flameLevelFogRemoval`'s byte (0 to 255).
    So any value a mod can set is kept after a restart.
  - The game's settings block at the next start then holds the value, and kiln.settings reads it as one (its layout
    check takes what the game keeps at that start: a 0 or negative duration, a factor above 1000).
  - **SET mods** (since 0.2.0-dev.32): kiln-set runs each SET Lua mod under an owner of its own, `set:<folder>` (its
    sub-owner in the Gate; `kiln-set/<folder>` before dev.32 round 3, and the store keeps that key, so a file an older
    Kiln wrote still reads), and `Admin.changeSettings` sets the value under it. So kiln.settings
    attributes the widening to that SET mod, not to kiln-set as a whole. At each start kiln-set (its `on_ready`, before
    the registry's stage) submits each installed SET mod's widened bounds (a folder of `shrouded_engine_tweaks/mods`
    with an `init.lua`) as the registry mod `kiln-set.<folder in lower case>`. A folder name that is no Kiln mod id
    (a space, other letters, over 55 characters) gets `_` for those characters and `-` plus an 8-digit hex hash of the
    folder name, so two folders never share a layer. registry.json names that mod as the writer. A SET mod that is not installed gets no layer (kiln.log names it), and with kiln-set off
    (SET's own runtime loaded, play-once without mods) none is submitted.
  - **EMF mods** (since 0.2.0-dev.32 round 3): kiln-emf runs each EMF package under its Gate sub-owner `emf:<id>`, and
    `world_setting_set` sets the value under it. A value outside the game's range is kept for the package in the
    store's `"emf"` section (by package id), and kiln-emf submits it at each start (its `on_ready`, before the registry's
    stage) as the registry mod `kiln-emf.<id>`. So a value set without `EMF_WS_PERSIST` that a `Settings.Save()` wrote
    into the world is not taken back into the game's range when the world loads. A package that is not installed, or is
    switched off, gets no layer. EMF's own `persist` (`EMF_WS_PERSIST`, stored per world slot and applied again after each
    load) still works as before, under the package that kept the value.
  - When the Gate removes a mod's value (the mod was uninstalled or switched off: reverted at once, or at a world's
    load), the mod's widened bound of that setting goes with it.
  - Only a Kiln mod's, a SET mod's or an EMF package's value gets a layer (its owner from Kiln.Host, kiln-set or
    kiln-emf). Any other caller's value (a native plugin, another loader's package) is set live as well; at the next
    start the game takes it back into its range.
- **For mods only.** An operator's changes keep their ranges: the game's own admin menu keeps the game's bounds; the SET
  console (code typed into SET tools' Console or a `kiln/control/set/*.lua` file) keeps Min..Max for
  `Admin.changeSettings`; the
  launcher's server settings (the Servers page and kiln-manage, which edit `enshrouded_server.json`) keep their own
  table, as before; the launcher's live world settings (Kiln.Admin's `settings_set`) refuse a value outside the game's
  own range, Min..Max (`enemyDamageFactor: allowed 0.25 to 2.5 (the game's own range; ...)`), so an operator's change never
  gets a widened bound. A value as text is read as kiln.settings reads it (`"90m"` is 90 minutes, outside a 2 to 60
  minute day), and text it cannot read is refused there. `settings_get` reports each numeric setting's range (`ranges`,
  durations in nanoseconds), and the launcher's sliders follow it, so they never offer a value `settings_set` refuses.

kiln.settings reads the bounds once, at the end of its start stage (the registry's report and its resolved values), so
they are what this start's game got.

## C#

```csharp
using Kiln;

if (!Settings.Ready) return;                          // e.g. check again on the next tick
var dmg = (double)Settings.Get("enemyDamageFactor");  // bool, double, long (ints, ns durations) or string (options)
var change = Settings.Set("enemyDamageFactor", 2.5);  // -> SettingChange { Before = 1, After = 2.5, Changed = true }
Settings.Set("weatherFrequency", "Rare");             // option by name (any case) or value
Settings.Set("dayTimeDuration", TimeSpan.FromMinutes(45));   // or 2700000000000 (ns) or "45m"
Settings.Set("enableDurability", false);
if (!Settings.TrySet("playerStaminaFactor", double.NaN, out _, out var why)) Log.Warn(why); // "playerStaminaFactor: not a finite number ..."
Settings.Set("enemyDamageFactor", 8);                 // above the game's 2.5: set, kept after a restart (see above)
if (Settings.Info("enemyDamageFactor").OutsideGameRange) Log.Info("beyond the game's own range");

foreach (var s in Settings.All)                       // SettingInfo: Name, Group, Kind, Value, Initial, Default,
    Log.Info($"{s.Name} = {s.Value} ({s.Effect})");   //   Min, Max, Options, Flags (Live, PlayersRead, NextEvent, ...)

Settings.Set("bossHealthFactor", 2, resend: false);   // batch several changes ...
Settings.Set("bossDamageFactor", 2, resend: false);
Settings.Resend();                                    // ... and send them to the players once
Settings.Reset("bossHealthFactor");                   // back to the value the server started with
Settings.ResetAll();
string msg = Settings.Save();                         // "saved 38 settings (2 changed) to ...enshrouded_server.json; ..."
                                                      // hosted world: "saved 38 settings (2 changed) to the world 'Embervale' ..."
var st = Settings.Status;                             // Ready, Revision, ResendsSent, Preset, DayDuration, TimeOfDay, ...
```

- Everything except `Available`, `Ready`, `Status` and `Revision` runs on the tick thread (mods are called there).
- Exceptions: `ArgumentException` (value refused for its kind or storage; the message says why), `KeyNotFoundException`
  (no such setting), `InvalidOperationException` (not ready yet / wrong thread; from `Save` in a game client also a
  refusal, the message says why: [below](#in-a-game-client-hosted-worlds)), `KilnUnavailableException` naming
  `kiln.settings` (service unavailable on this build; a `NotSupportedException`, as before). `Save()` throws
  `IOException` if it cannot read the live settings, read a hosted world's save slot record, or update the dedicated
  server's configuration file.
- The contract (dev.27, [contract.md](../modding/contract.md)): server side only (`[ServerOnly]`). Capability rows
  `kiln.settings` and `settings.ready` (session: pending until the live settings are found at the end of the server's
  first world step; the same as `Ready`); without the service Kiln.Settings lowers the sigdb features `settings.live`,
  `settings.world`, `settings.resend`, `settings.daytime` and `settings.world_save` (game client only: `Save()` in a
  hosted world). A call before the settings are ready keeps throwing
  `InvalidOperationException`: a `catch` written for it would not catch `KilnUnavailableException`. `TrySet` already
  gives the reason of a refused value; there is no result record. Every change posts `SettingChangedEvent`.
- Values are JSON-friendly, as `enshrouded_server.json` has them: factors `double` (rounded to 6 decimals), whole
  numbers and durations `long` (nanoseconds), options `string`, switches `bool`. `Set` also takes a `JsonElement`.
- `Revision` goes up on every change kiln.settings sees, including one made in the game's admin menu (logged as
  `changed outside kiln.settings`). Poll it to refresh a UI.
- Kiln.Settings holds no per-mod state: nothing to clean up on unload.

### For Kiln.Admin
| Admin op | Kiln |
|---|---|
| `settings_get` → `{values, write_supported, ranges}` | `{ values = Settings.Values, write_supported = Settings.Ready, ranges = {name: {min, max}} }`: `ranges` (since 0.2.0-dev.32) is `Min`/`Max` of each numeric setting, the game's own range (durations in ns) |
| `settings_set {path, value}` → `{path, before, after}` | `var c = Settings.Set(path, value)` (value as the JSON element) → `{ path, before = c.Before, after = c.After }`; `ArgumentException.Message` is the user-facing refusal |
| "Make permanent" | `Settings.Save()` |

`Settings.All` provides names, ranges and option lists from the game (options from reflection, ranges from the game's
difficulty bounds, else the readme). `settings_set` is an operator's change: since 0.2.0-dev.32 Kiln.Admin refuses a
number outside Min..Max itself before it calls `Settings.TrySet` (which limits no mod's value).

## C (native services and plugins)

```c
#include "services/kiln_settings.h"
const KilnSettingsApi* s = api->service(KilnStr{"kiln.settings", 13}, 1);   /* in on_ready; NULL = unavailable */
/* on the tick thread: */
uint32_t i;
if (s->find(KilnStr{"enemyDamageFactor", 17}, &i) == KILN_OK) {
    KilnSettingValue v = { .kind = KILN_SETTING_FLOAT, .number = 2.5 }, before;
    if (s->set(owner, i, &v, 0, &before) == KILN_ERR_INVALID_ARGUMENT) { char why[256]; s->last_error(why, sizeof why, NULL); }
}
```
`status` (any thread), `count`, `info`, `find`, `option`, `get`, `set`, `reset`, `resend`, `save`, `last_error`; see the
header for flags (`KILN_SETTINGS_SET_NO_RESEND`, `KILN_SETTINGS_SET_ANY_VALUE`) and value kinds.

## Testing in a lab
```sh
export KILN_OUT=<build dir>
tools/lab/lab.sh new settings 25750                           # once
dotnet build mods/tests/settings-test -c Release -o $KILN_OUT/mods/settings-test --artifacts-path $KILN_OUT/dotnet
tools/deploy-server.sh ~/srv/enshrouded/labs/settings --policy any --samples
tools/lab/lab.sh start settings; grep -E 'PASS|FAIL|SUMMARY' ~/srv/enshrouded/labs/settings/kiln/logs/kiln.log
```
The test compares every live value with the lab's `enshrouded_server.json`, changes factors/options/switches/durations
and reads them back (API and the block), checks that the game sent the block (its flag went back to 0), checks the day
/night clock takes new durations and runs at the new speed, checks refusals, `Save()` (file content, key order,
passwords kept, backup) and `Reset`, and restores everything (the config byte for byte). Restart check: `touch
kiln/data/settings-test/arm-restart`, run once (it saves changed values), restart the server: the second run checks the
server started with them, then restores the file. Re-run without a restart: `echo 'reload settings-test' >
kiln/control/st.cmd`.

## Client checklist (needs a joined player)
- After `Set("playerStaminaFactor", 2)` the stamina bar is half as long within a few seconds; back at 4 it returns.
- After `Set("dayTimeDuration", "2m")` the sky moves visibly faster for the player; the player's clock stays in step
  with the server's (no jumps after a reconnect).
- `enableGliderTurbulences false`: no turbulence while gliding; `flameLevelFogRemoval`: altar placement in the Shroud
  follows the new level; `perkCostFactor`: the upgrade cost shown changes.
- `enemyDamageFactor 5`: enemies hit much harder; `enemyHealthFactor 4`: health bars of enemies near the player grow.
- A change in the in-game admin settings menu shows up in kiln.log (`changed outside kiln.settings`) and in
  `Settings.Get`.

## In a game client (hosted worlds)
- Live reads and changes work on a hosted or single-player world as on a server: the running world uses them at once and
  every connected player gets them.
- A client-hosted world has no `enshrouded_server.json`: its settings belong to the world, the record the game saves
  with the world (its save slot), shows in the main menu's world settings ("Difficulty") and starts the world with.
  `status.config_path` is empty there.
- When the game closes the server world, the instance, the block and the world's original values (what `reset()`
  restores) are dropped; the next world is read fresh, even when the game reuses the addresses.

### Save() in a hosted world
Since 0.2.0-dev.31.31. `Settings.Save()` writes the live values into the world's own settings, with
the Custom preset, through the game's own store (the one its world settings dialog uses), and returns what it did:

```
saved 38 settings (2 changed) to the world 'Embervale' with the Custom preset; the game stores them on its next frame
and writes the world's save slot then, so the world starts with them and its world settings show them
```
"changed" counts the settings that differ from what the world had saved. Rules:
- **What is saved:** every setting (all 38 on game client 26430625: the world's record holds the whole block). A setting
  the record would not hold (a future field past its 144 bytes) is listed as "not saved" in the result.
- **When it is on disk:** Kiln takes the values on the tick thread and hands them to the game's main thread, where the
  game's store puts them into the world's record on the next frame and marks it; the game's save system writes the save
  slot at its next update (within a frame or two), not only at the world's next autosave. On the next server step Kiln
  also puts them into the save system's copy of the running world, from which the world's own saves (the autosave, a
  player leaving, the shutdown save) write the slot; while the game is saving the world, Kiln tries again at the next
  server step (up to 600 steps, 10 s). The kiln.log line `settings: save: the world '<name>' (slot 0x0001): 38
  settings: the world's save slot record holds them ...; the running world's copy holds them too, so its own saves
  (autosave, leaving, shutdown) keep them` says both took them; an `ERROR` line there says they did not (the world
  changed in that frame, for example).
  Before 0.2.0-dev.31.34 the running world's copy was not written: the world's next save put the old values back, so
  they were gone after the world closed (netjunk's report).
- **The preset becomes Custom:** the game starts a world with its record's own values only with the Custom preset; with
  any other preset it takes that preset's values. The main menu's world settings then show Custom with your values.
- **Values outside the game's range.** `Save()` writes the live value and names it in the result. At the next start the
  game clamps a Custom world's factors, `fromHungerToStarving`, day and night lengths, and `flameLevelFogRemoval` to
  the difficulty bounds resolved for that start. If a mod's widened bound still covers the saved value, the world
  starts with it. EMF also reapplies values set with `EMF_WS_PERSIST` after the world loads.
  See [No limits for mods](#no-limits-for-mods-since-020-dev32).
- **Refused** (`InvalidOperationException`, the message says which; nothing is written): a joined game (the world runs
  on its host: the host's `Save()` saves it), a world with no save slot of its own (an adventure), a world that is not
  the save system's current world, and a game build without capability `settings.world_save` (`symbol-missing` there).
  Before `Ready` it throws as every call does.
- **Not saved by the game itself:** a change made in the game's in-game admin settings, or by `Set`, stays in the running
  world only until something saves it; `Save()` is that something.
- **Dedicated servers are unchanged:** `Save()` writes `enshrouded_server.json` there.

### Example: a time mod that keeps its day length
```csharp
using Kiln;

// after the player picked new lengths in the mod's own menu (on the tick thread)
Settings.Set("dayTimeDuration", TimeSpan.FromMinutes(50), resend: false);
Settings.Set("nightTimeDuration", TimeSpan.FromMinutes(10));    // this one resends both
try
{
    Log.Info(Settings.Save());   // dedicated server: enshrouded_server.json; hosted world: the world's own settings
}
catch (InvalidOperationException e)
{
    Log.Warn($"day length kept for this session only: {e.Message}");   // e.g. a joined game: the host's mod saves it
}
```
On a joined game the world's settings are the host's: run the mod on the host (or the server) and call `Save()` there.

C: `save()` answers the same; on a client `KILN_ERR_UNAVAILABLE` with `last_error` for the refusals above. Evidence and
RVAs: [docs/re/world-settings.md](../../re/world-settings.md). Not yet seen in a real game (see the release notes).
