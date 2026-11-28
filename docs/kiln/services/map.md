# kiln.map / Kiln.Map: the world map's view, clicks, menu entries and map actions

Since dev.32 (mod API 0.2.29; GitHub issue 154). A mod reacts to the game's world map on a client: it reads the map's
view (open or not, centre, zoom, screen-to-world and back), gets every click on the map with the world position and the
Kiln marker under the cursor, adds entries to Kiln's menu at a right-click, and runs the server half of an entry as a
**map action** with a permission check it chooses. Kiln carries the request, the sender's identity and the answer; no
mod writes networking for it. Kiln provides the framework for map mods: players see nothing new until they run a mod that uses it. Evidence for the game's side: [docs/re/map.md](../../re/map.md) section 8.

| Part | Where | What |
|---|---|---|
| `kiln.map` v1 | the core (`native/core/abi/services/kiln_map.h`, `src/services/ui_map.cpp`) | the view of each UI frame, read only |
| `kiln.markers.map` v1 | kiln-markers.dll (`kiln_markers_map.h`) | the Kiln markers a client step put on the map (for the hit test) |
| `Kiln.Map` | `managed/services/Kiln.Map` | `Map`, `MapView`, `MapClick`, `MapMenu`, `MapActions`, `MapPermission` |

## The view (`Map.View`)

`Map.IsOpen` and `Map.View` (any thread): the M screen or the in-game menu's map tab, as the last UI frame drew it. A view
is a value in the game window's client pixels:

- `WorldRect`: the whole world on the screen (x east from its left edge, z north from its bottom edge); `Visible`: where
  the map shows (the game's `MapCenteringFrame`; `HasVisibleFrame` false where the build gave none).
- `Zoom` (the game's UI units per metre), `PixelsPerMetre`, `MetresPerPixel`, `Center`, `WorldWidth`, `WorldDepth`.
- `ScreenToWorld`, `TryScreenToWorld` (false off the visible map), `WorldToScreen`, `IsOnMap`, `IsVisible`,
  `MetresToPixels`, and `GameCursor` (the world point the game keeps under its own mouse cursor).

Positions from the map have height 0: the map is a view from above, and a client knows no height for a far spot.

## Clicks (`Map.Clicked`)

Every press of any mouse button (left, right, middle, the two side buttons) on the visible map, with the modifiers held,
the world position, the Kiln marker under the cursor (`MapMarkerRef`: its `Id`, its owning mod, local or received, its
icon and position) and the view at the time. The event runs on the game's main thread before the client world's next
step, never inside the game's input handler. The game gets the click too, except a right-click Kiln kept from it because
a mod cancelled or moved the game's map menu (`MapClick.ReachedGame`, below); `MapClick.OpenedMenu` says Kiln's menu
took it.

A marker is under the cursor within 14 of the game's UI units of its point (about half a map icon); the nearest wins.
Only Kiln markers are hit-tested so far (`MapMarkerKind.Kiln`); a followed marker is hit where the map drew it.

## Kiln's map menu (`MapMenu`)

```csharp
MapMenuRegistration[] entries =
[
    MapMenu.Add(new MapMenuEntry("Teleport here") { Scope = MapScope.Ground, Action = "teleport-here" }),
    MapMenu.Add(new MapMenuEntry("Remove base") { Scope = MapScope.OwnMarkers("base:"), Action = "remove-base" }),
    MapMenu.AddProvider(MapScope.AnyMarker, click => [new MapMenuEntry($"Inspect {click.Marker!.Id}", c => Inspect(c))]),
];
foreach (var r in entries) if (!r.Ok) Log.Warn($"map menu: {r.Reason}");   // no game client here, or kiln.map is off
```

- An entry has a label (or a `LabelKey` of the mod's locale files), a `Group` (default: the mod's name) and an `Order`,
  a `State` (shown, hidden, or disabled with a reason shown as its tooltip), `Children` (a submenu, three levels deep),
  `OnSelect`, and an optional `Action` of the same mod with an `Argument` and an `OnResult`.
- Scopes: `Anywhere`, `Ground` (no marker), `AnyMarker`, `OwnMarkers(idPrefix)`, `MarkersOf(modId, idPrefix)`,
  `MarkerIcon(icon)`. A provider is called per click in its scope and returns the entries for that spot; its entries are
  filtered by their own scope too.
- Entries of several mods coexist: groups in the order of their first registration, entries by `Order` then
  registration. A provider or state callback that throws is logged under its mod and left out; five in a row remove it.
  Nothing a mod does breaks the menu or the other mods' entries.
- **The right-click is the game's unless a mod opts in:** a plain right-click on the map opens the game's own menu (on
  empty map the "(Waypoint)" menu with Send Ping, Create Marker and Set Waypoint; on a marker its own menu). Kiln's menu
  opens only on a plain right-click the game does not get, because a mod cancelled the game's menu for that press or
  moved it to another trigger (`MapGameMenu`, below), and only where a registration's scope matches. With no mod opting
  in, every right-click stays the game's, exactly as without Kiln, also when mods have entries.
- **Why a Kiln popup:** the game's own map menu is a list of its input actions with fixed ids that its handler checks;
  a mod's entry has none, and rows there would need a hook inside the window the inventory's item menu shares and native
  rows whose look and focus nobody could check without a game client. [docs/re/map.md](../../re/map.md) section 8 has
  the details. Kiln's popup is drawn by its overlay at the cursor; it closes on a choice, "Cancel", a click outside it
  and when the map closes.
- Limits (Kiln's policy): 64 registrations per mod, 32 entries per mod in one menu, 128 in all, labels up to 128
  characters.

## The game's own map menu (`MapGameMenu`)

```csharp
// the game's waypoint menu on Shift+right-click; a plain right-click opens Kiln's menu (this mod's entries)
var binding = MapGameMenu.Rebind(MapTrigger.RightClickWith(KeyMods.Shift));
if (!binding.Ok) Log.Warn($"the game's map menu stays on right-click: {binding.Reason}");
// or per press: keep the game's menu off this mod's markers only
MapGameMenu.Opening += e => { if (e.Click.Marker?.IsOwnedBy("my-mod") == true) e.Cancel(); };
```

- `MapGameMenu.Opening` fires at each press the game's map menu is about to get on the visible map: the right button
  with the trigger's modifiers (any modifiers while no mod rebound it). It carries the click (`Button`, `Mods`, the world
  `Position`, the `Marker` under the cursor, the `View`). `Cancel()` keeps that press, and its release, from the game, so
  its menu does not open; a cancelled plain right-click opens Kiln's menu where an entry applies. The game may still open
  nothing for a press it got.
- `MapGameMenu.Rebind(trigger)` moves the game's menu to `MapTrigger.RightClickWith(mods)` (Ctrl, Shift, Alt) or
  `MapTrigger.Never`, with no per-click code, for as long as the returned binding is held. A right-click on the map that is
  not the trigger never reaches the game; the trigger's press does, unchanged. Kiln makes no clicks, so a trigger is
  always the right button.
- **Conflicts: later wins.** The newest binding still held applies; disposing it (or its mod unloading) falls back to
  the one before, then to the game's own behaviour. kiln.log says each change, the winner and whom it overrode
  ("the game's map menu opens on Shift+right-click now (mod-b; it overrides mod-a's Ctrl+right-click (later wins))");
  `MapGameMenu.Trigger` and `MapGameMenu.SetBy` read it.
- `MapClick.ReachedGame` says whether the game got a press; `MapClick.OpenedMenu` whether Kiln's menu took it.
- Mechanism, not policy: Kiln moves or cancels nothing by itself. Whether the game opens its menu with a modifier held
  is the game's: Kiln lets the trigger's press through unchanged (a real client shows it).
- **What a kept press costs:** Kiln decides at the press, the game decides click or drag at the release. A right press
  Kiln keeps from the game is no drag for it either: while the game's menu is rebound away from the plain right-click,
  a plain right-drag no longer pans the map (the game's canvas drags with both of its mouse buttons, docs/re/map.md;
  the left one still does). A controller opens the game's menu with its own button
  as before (Kiln sees no map press from a pad).
- Threads: `Opening` runs on the game's window thread at the press, before the game sees it, like a
  `KeyInput.Listen` listener: keep it short and call no game services from it. A handler that throws is logged under its
  mod and cancels nothing; five throws in a row remove it; one slower than 4 ms is logged once.

## Map actions (`MapActions`)

```csharp
// both halves in one mod (side "both")
MapActions.Handle("remove-base", MapPermission.AnyOf(MapPermission.Admin, MapPermission.Node("mymod.remove")), r =>
{
    if (r.Marker is not { } m || !m.IsOwnedBy(Context.Info.Id)) return MapActionResult.Refuse("not one of my markers");
    // ... look the base up again on the server, remove its altars ...
    return MapActionResult.Done("removed");
});
```

- The server (a dedicated server, or the hosting client's own server world) declares an action with a permission
  (`MapPermission.AnyPlayer`, `Admin`, `Node(node)`, `MarkerOwner(ownerOf)` where the mod says who owns a marker,
  `Custom(check)`, `AllOf`, `AnyOf`). Kiln provides them and picks none: `Handle` has no default.
- A client runs it with `MapMenuEntry.Action` or `MapActions.Run(id, click, argument)`; the answer is ok (with an optional
  message), refused (with the reason the player sees) or failed. Without `OnResult` Kiln shows a refusal or a failure as a
  toast.
- `MapActionRequest`: the action and mod, the asking player (`Player`, `PlayerName`, `AccountId`: from the connection,
  never from the message), the clicked `Position`, the `Marker`, the `Argument`, `Hosted`, `FindGround()` (the ground
  there in what the server has loaded, `queries.ground`) and `FindGroundAsync()` (loads the spot first, `Build.Load`,
  within `TimeLeft` by default). `TimeLeft` is how long the client still waits for the answer (its 10 seconds less a
  second's margin): budget a handler that waits with it, as the sample's teleport does; past it the client has said
  "no answer" while the action's effects would still happen.
- **Dedicated server:** the request travels over Kiln.Network's channel `kiln:map` v1 (not required: players without it
  are not refused). **Hosted game:** client and server are this process: the request is served on the server world's
  tick thread with the host's own player as the sender, without the network.
- Limits (Kiln's policy): ids of 1 to 48 of `A-Z a-z 0-9 _ . - :`, 64 actions per mod, arguments up to 512 UTF-8 bytes,
  20 requests a player per 10 seconds, 10 seconds for an answer.
- The marker, position and argument are what the client sent: check what matters on the server (the sample looks the
  base up again from the marker's id and only accepts its own markers).

## Threads

| Member | Thread |
|---|---|
| `Map.IsOpen`, `Map.View`, `MapView` members | any |
| `Map.Clicked`, providers, `State`, `OnSelect`, `OnResult` | the game's main thread, before the client world's next step |
| `MapGameMenu.Opening` | the game's window thread, at the press (keep it short) |
| `MapGameMenu.Rebind`, `Trigger`, `SetBy` | any |
| `MapMenu.Add`, `AddProvider`, `Close`, `MapActions.Handle`, `MapActions.Run` | any (`Run`'s task completes on the main thread) |
| a map action's permission check and handler | the server world's tick thread |
| the press decision, the popup | Kiln's own (the window thread, the overlay); only `Opening` handlers run there |

## Capabilities

| Row | Owner | What |
|---|---|---|
| `kiln.map` | core | kiln.map's table is here |
| `map.view` | sigdb | the map screen's view on this game build (client 5d9ef2f1; static only) |
| `map.view.clip` | sigdb | the map's visible frame (`MapView.Visible`) |
| `map.clicks` | Kiln.Map | the press listener (needs `map.view` and Kiln's overlay); wrong side on a server |
| `map.menu` | Kiln.Map | Kiln's map menu (needs `map.clicks`) |
| `map.actions` | Kiln.Map | map actions (needs `kiln.net`) |

A missing symbol turns `map.view` off with the reason, and Kiln.Map's rows follow; the game's own map works as without
Kiln, and nothing Kiln reads is written.

## Samples and tests

- `mods/samples/MapActionsSample`: the opt-in (`MapGameMenu.Rebind(MapTrigger.RightClickWith(KeyMods.Shift))`: the
  game's waypoint menu on Shift+right-click), then "Teleport here" (admins) and "Remove base" on base markers the server
  sends (admins or the node `map-actions-sample.remove-base`) in Kiln's menu on a plain right-click.
- `mods/tests/map-actions-test`: the lab command `maplab` serves the sample's actions for a lab bot through
  `MapActionsLab` (lab only, `KILNX001`: a lab server, kiln.json policy `"any"` and kiln.net's lab port as the row
  `labbot.join` reports, with `kiln/control/map.lab`; the file alone never turns it on).
- Lab (dev.32, 2026-11-27, dedicated server `dev32-map`, two lab bots and a tools/nettest lab peer; 17 of 17 checks):
  `teleport-here` refused for a 'least' bot ("only an admin may do this") and done for an admin bot (moved onto the
  ground at the clicked x, z); `remove-base` refused for the 'least' bot and for another mod's marker, done for the
  admin (the base's Flame Altar removed, the base gone); a lab peer's request over the `kiln:map` v1 wire answered on the
  wire (refused: a lab peer has no player, so the identity is the connection's). The client half (clicks, the popup,
  the view) needs a game client and is not proven.
- Review lab (dev.32, 2026-11-27, `dev32-rmap`, UDP 32360; 16 of 16 checks), with the lab entry behind the lab-server
  rule: the same refusals and removals, `teleport-here` to a far spot (9000, 9000) answered Ok in 0.7 s (the ground was
  found at once there, so `FindGroundAsync`'s load stage still did not run), and the `kiln:map` wire refused for a lab
  peer.
- Host tests: `native/core/tests/test-ui-map.sh` (the capture on fakes, and the sigdb anchors on the client exe),
  `native/services/markers/tests/run.sh` (`map_hits_test`), `managed/tests/Kiln.Map.Tests`.

## Later, without an API break

The game's own markers under the cursor (a new `MapMarkerKind`), the explored-map mask (fog), a minimap and canvases
read more of the same view block; `MapView` and `MapClick` gain members, nothing changes.
