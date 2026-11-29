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

No setting needs a restart on the server. Values are checked against the ranges in the server's
`enshrouded_server_readme.txt`; out of range is refused (never clamped) with a message that names the range.
`anyValue: true` skips that check (still sane for the type: factors 0–100, durations 1 s–24 h, valid options).

Readiness: the settings are found at the end of the server's first world step, which is when Kiln loads mods. So
`Settings.Ready` is false during a mod's first `OnLoad`; one step later it is true. The game's own programs start a few
seconds later still (when the scene switches to Run); a change made before that is simply used from then on.

## C#

```csharp
using Kiln;

if (!Settings.Ready) return;                          // e.g. check again on the next tick
var dmg = (double)Settings.Get("enemyDamageFactor");  // bool, double, long (ints, ns durations) or string (options)
var change = Settings.Set("enemyDamageFactor", 2.5);  // -> SettingChange { Before = 1, After = 2.5, Changed = true }
Settings.Set("weatherFrequency", "Rare");             // option by name (any case) or value
Settings.Set("dayTimeDuration", TimeSpan.FromMinutes(45));   // or 2700000000000 (ns) or "45m"
Settings.Set("enableDurability", false);
if (!Settings.TrySet("playerStaminaFactor", 9, out _, out var why)) Log.Warn(why); // "playerStaminaFactor: allowed 0.25 to 4"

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
- Exceptions: `ArgumentException` (value refused; the message says why), `KeyNotFoundException` (no such setting),
  `InvalidOperationException` (not ready yet / wrong thread; from `Save` in a game client also a refusal, the message
  says why: [below](#in-a-game-client-hosted-worlds)), `KilnUnavailableException` naming `kiln.settings` (service
  unavailable on this build; a `NotSupportedException`, as before), `IOException` from `Save` on a dedicated server.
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
| `settings_get` → `{values, write_supported}` | `{ values = Settings.Values, write_supported = Settings.Ready }` |
| `settings_set {path, value}` → `{path, before, after}` | `var c = Settings.Set(path, value)` (value as the JSON element) → `{ path, before = c.Before, after = c.After }`; `ArgumentException.Message` is the user-facing refusal |
| "Make permanent" | `Settings.Save()` |

`Settings.All` provides names, ranges and option lists from the game (options from reflection, ranges from the readme).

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
- **The game's own range:** when the world starts, the game keeps a Custom world's factors, `fromHungerToStarving`, the
  day and night lengths and `flameLevelFogRemoval` inside its own range. A value outside the range Kiln knows (set with
  `anyValue: true`) is saved as it is and named in the result ("outside the range Kiln knows, the game may clamp them");
  it may come back clamped at the next start.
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
