# kiln.client.build_cursor / `BuildCursor`: a mod's target for the game's building cursor

A session-scoped target for the game client's own building cursor. While a mod's session has a target, the game's
building input (the hammer's shapes, a held prop, any placeable item) aims at that world position and surface normal
instead of what its cursor query found under the crosshair: a piece can be placed in the air, at a distance the mod
chooses. The game builds its ghost, its own placement checks and the cursor it sends to the server from the target exactly
as it does from a real hit. Kiln changes only where the cursor stands; it trusts nothing new.

**Since 0.2.0-dev.32.16.** Bound on game clients 26430625, 27054636, 27063612 and 27093864 (sigdb feature
`client.build_cursor_query`). **Not checked in a real game yet:** a read-only sigdb test on each exe, host tests of the
session, the store and the write, and C# tests over a stand-in host cover it. How the ghost feels at a distance, and what
the server says to a far target, only a real client shows. Tell us what you see.

| Layer | Where |
|---|---|
| C table | `native/core/abi/services/kiln_client_build_cursor.h` (`kiln.client.build_cursor` v1, in-core) |
| Native | `native/core/src/services/client_build_cursor.cpp` (layout, session, target store, the write, the lazy installer), `client_build_cursor_service.cpp` (the hook, the table) |
| Managed | `managed/services/Kiln.Ui/BuildCursor.cs`: `BuildCursor`, `BuildCursorSession`, `BuildCursorOptions`, `BuildCursorEnd` |
| sigdb | `sigdb/symbols/client.d/client-build-cursor.json` (`client.build_cursor_query`) |
| Game side | [docs/re/client.md, "The building cursor's query"](../../re/client.md#the-building-cursors-query-kilnclientbuild_cursor-since-020-dev3216) |
| Tests | `native/core/tests/test-client-build-cursor.sh` (asan, tsan), `test-caps.sh`; `tools/sigport/tests/test_client_build_cursor.py`; `managed/tests/Kiln.Ui.Tests/BuildCursorTests.cs` |

## C#

```csharp
if (!BuildCursor.Available) return;                       // client.build_cursor: a game client, this build verified
using var session = BuildCursor.Begin(new BuildCursorOptions
{
    DisplayName = "Air placement",
    OnEnd = why => Log.Info($"building cursor ended: {why}"),   // GameMenu, Death, World, Fault ... (not Unloaded)
});
if (!session.Ok) { Log.Info(session.Reason!); return; }  // another session, a menu, dead, no world ...

// 6 m in front of the camera, standing on a surface that faces up: the game's ghost and placement go there
session.SetTarget(new WorldPosition(x, y, z), Vector3.UnitY);
// ... every step the mod may move it; ClearTarget() gives the game its own hit back; Dispose() ends the session
```

- `BuildCursor.Available`: the row `client.build_cursor` is on. Any thread; never throws.
- `BuildCursor.Begin(BuildCursorOptions? options = null)`: the calling mod's session, without a target yet (the game's
  own hit is used until `SetTarget`). One session at a time in the game. Not `Ok`, with the reason, where the row is off,
  a game screen is open, the local player is dead or not in a world, another session is active, or the game's first hook
  was refused (try again later). Throws `InvalidOperationException` outside mod code or while the mod unloads.
- `BuildCursorSession.SetTarget(WorldPosition position, Vector3 normal)`: the target the game's next cursor step uses,
  and every step after until it changes, is cleared or the session ends. The normal may have any length but zero (Kiln
  normalises it). False when the session is not active (`Ended` says why). Throws `ArgumentOutOfRangeException` for a
  coordinate that is not finite or outside the game's world range (+-2^31 m), or a zero or non-finite normal.
- `ClearTarget()`: the game's own hit again; the session stays. `Dispose()`: ends it (`Closed`).
- `Target`, `TargetNormal`: the target while one is set. `Applied`: the game's cursor steps that took this session's
  target so far. `Active`, `Ended`, `Ok`, `Reason`, `DisplayName` (never null: the option, else the mod's id).
- `BuildCursorOptions.OnEnd`: once, as the mod, with the reason; not for `Unloaded` (the mod is going).

## What the game does with the target

- **Everything after the hit is the game's.** The game's building cursor (its transforms, snapping, the ghost, its own
  placement verdict: "too far", "not enough free space", surface angle, terrain material) is made of the query's result,
  and so of the target. The cursor the client sends is judged again by the server as for the player's own cursor.
- **Reach.** The server keeps its reach rule: a target farther than the player may build is refused there ("too far
  away"), as a far hit would be. A mod that wants far placement says so with Kiln.Rules, as for any other waiver:
  `Rules.Apply(player, new PlayerRules { IgnoreTooFarAway = true })`. Zones, the Shroud, base permissions and occupied
  space work the same way (their own `PlayerRules` waivers).
- **The normal** is what the game's surface-angle check and the piece's orientation read; that check is one the game
  leaves to the client, as always.
- **The hovered material** Kiln writes with a target is none (0), as for a hit on something that is not a voxel. What
  the game's own terrain-material verdict makes of that at a target in the air is not checked in a real game yet.
- **Not the crosshair.** `Crosshair` (kiln.client.crosshair) keeps reporting the game's own crosshair trace; the target
  changes only the building cursor.

## Ends

| `BuildCursorEnd` | When |
|---|---|
| `Closed` | the mod's `Dispose` |
| `GameMenu` | a game screen opened over play (the pause menu, the inventory, the map, a crafting menu, a chest, a dialog, the chat): any `ScreenKind` but `InGame`, where `Ui.Screens` knows it |
| `Death` | the local player died (Kiln.Players' `PlayerStateId.Dead`) |
| `World` | the client world it began in stopped, another one is live, or the local player is another entity |
| `Unloaded` | the mod that began it unloads (no `OnEnd`) |
| `Fault` | writing the target into the game's result faulted (kiln.log says more) |

The menu, death and world checks run on Kiln's own client tick; the native service ends a session itself at the world's
stop, the owner's revocation and a fault, and the C# session takes that reason. A session begun through the C table
alone has no menu or death end: the C caller ends it (`end` with `GAME_MENU` or `DEATH` records why). Where the game's screens are not known
(row `ui.screens` off), a session ends only by the mod, death, the world, the unload and a fault.

## Threads

Any thread for every member. The game never waits for a mod: the target is copied out of a lock-free store by a kiln.hooks
mid link where the game runs its cursor program (the client step), and a set in progress makes that one step use the
target before (or skip the write). A mod usually moves the target on `Client.Tick`.

## The lazy hook

Kiln adds its link at the **first `Begin` of the process**, never at boot: a game without a mod that uses the building
cursor never has the hook. The install is a checked one (every other thread stopped and checked to stand outside the
replaced bytes). When some thread could not be checked nothing is written and that `Begin` is refused with "try again
later" (the row stays available); a `Begin` at least a second later tries again, three attempts in all. Any other
failure, or the third refusal, is final for the process: the row turns `faulted`.

## Capability row `client.build_cursor`

| State | Reason | When |
|---|---|---|
| available | none | a game client with kiln.client.build_cursor, the query verified on this build: "ready ... hooked at the first begin", then "hooked" |
| unavailable | `wrong-side` | a dedicated server |
| unavailable | `policy` | safe idle |
| unavailable | `service-missing` | kiln.client.build_cursor did not start, or an older Kiln (Kiln.Ui says so then) |
| unavailable | `symbol-missing` | sigdb `client.build_cursor_query` did not resolve on this build, or its layout is out of range (the text names it) |
| unavailable | `faulted` | the first begin's install failed for good |

## C

```c
const KilnClientBuildCursorApi* bc =
    (const KilnClientBuildCursorApi*)api->service((KilnStr){"kiln.client.build_cursor", 24}, 1);
uint64_t session = 0;
if (bc && bc->begin(owner, &session) == KILN_OK) {
    KilnBuildCursorTarget t = { sizeof t, KILN_BUILD_CURSOR_TARGET_SET, { x, y, z }, { 0.0f, 1.0f, 0.0f }, 0 };
    bc->set(owner, session, &t);          /* NULL (or flags 0): the game's own hit again */
    /* ... */
    bc->end(owner, session, KILN_BUILD_CURSOR_END_CLOSED);
}
```

- `begin(owner, &session)`: `KILN_OK`; `KILN_BUILD_CURSOR_ERR_BUSY` (a session of any owner is active),
  `KILN_BUILD_CURSOR_ERR_STALE` (no client world is live), `KILN_ERR_UNAVAILABLE` (the row is off, or the first install
  was refused: try again later), `KILN_ERR_REVOKED`, `KILN_ERR_INVALID_ARGUMENT`.
- `set(owner, session, target)`: the target; `KILN_ERR_INVALID_ARGUMENT` for a short record, unknown flags, a position
  not finite or outside +-2^31 m, or a normal that is not unit length within 1e-2; `KILN_BUILD_CURSOR_ERR_STALE` when it
  is not the caller's active session.
- `end(owner, session, reason)`: `CLOSED`, `GAME_MENU` or `DEATH` (another value is `CLOSED`).
- `status(owner, session, &out)`: `KilnBuildCursorStatus` (32 bytes): `state` (`UNKNOWN`, `ACTIVE`, `ENDED`),
  `end_reason` (`KILN_BUILD_CURSOR_END_*`), `client_session`, `has_target`, `applied`. The newest ended session is kept.
- `KilnBuildCursorTarget` is 48 bytes: `size`, `flags`, `position[3]` (double, world metres), `normal[3]` (float),
  `reserved`.
