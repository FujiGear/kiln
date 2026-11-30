# Map (Kiln.Map)

## Map `upcoming` — The game's world map on this client: whether it is open, its view (centre, zoom, conversions between the screen and the world) and the clicks on it.
- `static Available { get; } -> bool` — The map view is read on this client (capability `map.view`).
- `static Clicked -> Action<MapClick>?` — A click with any mouse button on the open map (on its visible part), on the game's main thread after the click.
- `static IsOpen { get; } -> bool` — The game's world map is open now (the M screen or the in-game menu's map tab).
- `static View { get; } -> MapView?` — The map's view now, in the game window's client pixels, or null while it is not open (or not `Map.Available`).

## MapActionRequest `upcoming` — A map action as the server got it: who asked, and the click's context.
- `MapActionRequest(string Action, string Mod, EntityId Player, string PlayerName, ulong AccountId, WorldPosition Position, MapMarkerRef? Marker, string? Argument)`
- `AccountId { get; init; } -> ulong` — The game's account id of the player (0 when unknown).
- `Action { get; init; } -> string` — The action's id.
- `Argument { get; init; } -> string?` — The entry's `MapMenuEntry.Argument`, or null.
- `FindGround(double fromHeight = 1500) -> WorldPosition?` — The ground at `MapActionRequest.Position` on the server world as far as it is loaded now: the first voxel surface...
- `FindGroundAsync(double fromHeight = 1500, TimeSpan? timeout = null) -> Task<WorldPosition?>` — `MapActionRequest.FindGround`, after asking the server to load the column under `MapActionRequest.Position`...
- `Height { get; init; } -> double?` — The height the client knew there (a marker's), or null.
- `Hosted { get; init; } -> bool` — The game is hosted by the player who asked: client and server are this process.
- `Marker { get; init; } -> MapMarkerRef?` — The Kiln marker that was under the cursor, or null.
- `Mod { get; init; } -> string` — The mod the action is of (the one that registered it, and whose entry asked).
- `Player { get; init; } -> EntityId` — The player who asked: the sender's own player entity on the server world (from its connection, never from the message).
- `PlayerName { get; init; } -> string` — The player's name.
- `Position { get; init; } -> WorldPosition` — The clicked world position (height 0 unless `MapActionRequest.Height` is known).
- `TimeLeft { get; } -> TimeSpan` — How long the client still waits for the answer (its limit is 10 seconds from the request, less a second's margin for...

## MapActionResult `upcoming` — A map action's answer.
- `MapActionResult(MapActionStatus Status, string? Reason)`
- `static Done(string? message = null) -> MapActionResult` — Done, with an optional message for the player.
- `static Fail(string reason) -> MapActionResult` — Failed, with the reason.
- `Message { get; init; } -> string?` — A line the action sends back with an ok (shown by the mod's `MapMenuEntry.OnResult`), or null.
- `Ok { get; } -> bool` — It ran (`MapActionStatus.Ok`).
- `Reason { get; init; } -> string?` — Why it was refused or failed, in words for the player; null when ok.
- `static Refuse(string reason) -> MapActionResult` — Refused, with the reason the player sees.
- `Status { get; init; } -> MapActionStatus` — Ok, refused or failed.

## MapActions `upcoming` — Map actions: the server half of a map menu entry.
- `static Handle(string id, MapPermission permission, Func<MapActionRequest, MapActionResult> handler) -> IDisposable` — Declares the map action `id` of the calling mod on the server: `permission` is checked first, then `handler` runs...
- `static Handle(string id, MapPermission permission, Func<MapActionRequest, Task<MapActionResult>> handler) -> IDisposable` — Like `MapActions.Handle` for a handler that waits (a teleport): its task's result is the answer (the 10-second limit...
- `const MaxActionsPerMod = 64 -> int` — The most actions one mod declares.
- `const MaxArgumentBytes = 512 -> int` — The most UTF-8 bytes of `MapMenuEntry.Argument`.
- `static Run(string id, MapClick click, string? argument = null) -> Task<MapActionResult>` — Runs the calling mod's map action `id` on the server with `click`'s context.

## MapActionStatus `upcoming` — How a map action ended.
enum: Ok, Refused, Failed

## MapButton `upcoming` — A mouse button on the map.
enum: Left, Right, Middle, Back, Forward

## MapClick `upcoming` — A click on the world map: which button, where in the world, the marker under the cursor if any, and the map's view at the time.
- `MapClick(MapButton Button, KeyMods Mods, Vector2 Pixel, WorldPosition Position, MapMarkerRef? Marker, MapView View)`
- `Button { get; init; } -> MapButton` — The mouse button.
- `Height { get; init; } -> double?` — The ground's height there when it is known (the marker's height on a marker), else null: the map is a view from...
- `Marker { get; init; } -> MapMarkerRef?` — The Kiln marker under the cursor, or null.
- `Mods { get; init; } -> KeyMods` — Ctrl, Shift and Alt held at the press.
- `OnGround { get; } -> bool` — The click was on empty map (no marker under the cursor).
- `OpenedMenu { get; init; } -> bool` — Kiln's map menu took this click: a plain right-click the game did not get (a mod cancelled or moved the game's map...
- `Pixel { get; init; } -> Vector2` — The cursor in the game window's client pixels.
- `Position { get; init; } -> WorldPosition` — The world position under the cursor (height 0: see `MapClick.Height`); on a marker, the cursor's position, not the...
- `ReachedGame { get; init; } -> bool` — The game got this press as without Kiln.
- `View { get; init; } -> MapView` — The map's view at the press.

## MapEntryState `upcoming` — Whether an entry shows, and whether it can be chosen.
- `MapEntryState()`
- `MapEntryState(bool Visible, bool Enabled, string? Reason)`
- `static Disabled(string reason) -> MapEntryState` — Shown greyed out with `reason`.
- `Enabled { get; init; } -> bool` — It can be chosen (a disabled entry shows greyed, with `Reason` as its tooltip).
- `static Hidden { get; } -> MapEntryState` — Not shown at all.
- `Reason { get; init; } -> string?` — Why it is disabled, shown to the player; null when enabled.
- `static Shown { get; } -> MapEntryState` — Shown and enabled.
- `Visible { get; init; } -> bool` — It shows in the menu.

## MapGameMenu `upcoming` — The game's own menu on the world map: the "(Waypoint)" popup a right-click opens on empty map (Send Ping, Create Marker, Set Waypoint) and the one it opens on a marker.
- `static Opening -> Action<MapGameMenuOpening>?` — A press the game's map menu is about to get, on the visible map: the right button (with the modifiers of...
- `static Rebind(MapTrigger trigger) -> MapGameMenuBinding` — Moves the game's map menu to `trigger` for as long as the returned binding is held (and the mod is loaded): a...
- `static SetBy { get; } -> string?` — The id of the mod whose trigger applies now (`MapGameMenu.Trigger`), or null.
- `static Trigger { get; } -> MapTrigger?` — The trigger the game's map menu opens on now, or null: no mod asked, the game gets every right-click as without Kiln.

## MapGameMenuBinding `upcoming` — A trigger a mod gave the game's map menu (`MapGameMenu.Rebind`).
- `Dispose() -> void` — Takes the trigger back.
- `Ok { get; } -> bool` — It was registered (it may still be overridden by a newer one: `MapGameMenu.SetBy`).
- `Reason { get; } -> string?` — Why not, or null.
- `Trigger { get; } -> MapTrigger` — The trigger this binding asks for.

## MapGameMenuOpening `upcoming` — A press the game's map menu is about to get (`MapGameMenu.Opening`): cancel it and the game never sees that press, so its menu does not open.
- `Cancel() -> void` — The game does not get this press: its map menu does not open, and where the press is a plain right-click Kiln's own...
- `Cancelled { get; } -> bool` — A handler cancelled it (also one before this handler).
- `CancelledBy { get; } -> string?` — The id of the mod whose handler cancelled it first, or null.
- `Click { get; } -> MapClick` — The press: the button, the modifiers, the world position, the Kiln marker under the cursor and the view.

## MapMarkerKind `upcoming` — What kind of map marker a `MapMarkerRef` is.
enum: Kiln

## MapMarkerRef `upcoming` — A marker under the cursor: a Kiln.Markers marker on the map (`MarkerSpec.Id` and the mod that set or sent it).
- `MapMarkerRef(string Id, string Owner, MarkerSource Source, MarkerIcon Icon, WorldPosition Position)`
- `Icon { get; init; } -> MarkerIcon` — Its map icon.
- `Id { get; init; } -> string` — The marker's id (`MarkerSpec.Id`), unique within `Owner`.
- `IsOwnedBy(string modId) -> bool` — The marker belongs to the mod `modId`.
- `Kind { get; init; } -> MapMarkerKind` — What kind of marker it is (Kiln markers only so far; the game's own markers may follow).
- `Owner { get; init; } -> string` — The id of the mod the marker belongs to (its namespace in Kiln.Markers: the mod that set it on this client, or the...
- `Position { get; init; } -> WorldPosition` — Where the map shows it (a marker that follows an entity: where it was at the click).
- `Source { get; init; } -> MarkerSource` — Set on this client (`MarkerSource.Local`) or sent by the server (`MarkerSource.Received`).

## MapMenu `upcoming` — Kiln's menu at a right-click on the world map.
- `static Add(MapMenuEntry entry) -> MapMenuRegistration` — Adds a static entry for the calling mod.
- `static AddProvider(MapScope scope, Func<MapClick, IEnumerable<MapMenuEntry>?> entries) -> MapMenuRegistration` — Adds a provider for the calling mod: `entries` is called each time the menu opens on a spot in `scope`, with the...
- `static Close() -> void` — Closes Kiln's map menu if it is open.
- `static IsOpen { get; } -> bool` — Kiln's map menu is open now.
- `const MaxEntries = 128 -> int` — The most entries one menu shows.
- `const MaxEntriesPerMod = 32 -> int` — The most entries one mod shows in one menu.
- `const MaxRegistrationsPerMod = 64 -> int` — The most registrations one mod may hold.

## MapMenuEntry `upcoming` — One entry of Kiln's map menu.
- `MapMenuEntry(string Label, Action<MapClick>? OnSelect = null)`
- `Action { get; init; } -> string?` — A map action of the same mod to run on the server with the click when the entry is chosen (`MapActions.Handle`)...
- `Argument { get; init; } -> string?` — A string for `MapMenuEntry.Action` (`MapActionRequest.Argument`; at most 512 UTF-8 bytes).
- `Children { get; init; } -> IReadOnlyList<MapMenuEntry>?` — A submenu: choosing the entry opens these (its `MapMenuEntry.OnSelect` and `MapMenuEntry.Action` are not used).
- `Group { get; init; } -> string?` — The heading it is shown under (default: the mod's name).
- `Label { get; init; } -> string` — The text shown (1 to 128 characters); `MapMenuEntry.LabelKey` takes its place when set.
- `LabelKey { get; init; } -> string?` — A key of the mod's locale files (`ModContext.Locale`): the text in the game's language is shown instead of...
- `OnResult { get; init; } -> Action<MapActionResult>?` — The action's answer (main thread).
- `OnSelect { get; init; } -> Action<MapClick>?` — Runs when the player chooses it, with the click (main thread).
- `Order { get; init; } -> int` — Its place within its group, smaller first (then the order entries were added).
- `Scope { get; init; } -> MapScope` — Where it applies (default anywhere).
- `State { get; init; } -> Func<MapClick, MapEntryState>?` — Asked when the menu opens (main thread): shown, hidden, or disabled with a reason.

## MapMenuRegistration `upcoming` — A registration in Kiln's map menu (`MapMenu.Add`, `MapMenu.AddProvider`).
- `Dispose() -> void` — Removes it.
- `Ok { get; } -> bool` — It was added.
- `Reason { get; } -> string?` — Why not, or null.

## MapPermission `upcoming` — Who may run a map action: the check runs on the server before the handler, on the tick thread.
- `MapPermission(MapPermission original)`
- `static Admin { get; } -> MapPermission` — Server admins only (Kiln.Permissions: `Permissions.IsAdmin` of the player).
- `static AllOf(params MapPermission[] all) -> MapPermission` — Allowed when every one of `all` allows (the first refusal's reason).
- `static AnyOf(params MapPermission[] any) -> MapPermission` — Allowed when any one of `any` allows (else the first refusal's reason).
- `static AnyPlayer { get; } -> MapPermission` — Every player.
- `abstract Check(MapActionRequest request) -> string?` — Null when `request` may run, else the reason the player sees.
- `static Custom(Func<MapActionRequest, string?> check) -> MapPermission` — The mod's own check: `check` returns null to allow, else the reason.
- `static MarkerOwner(Func<MapActionRequest, EntityId?> ownerOf) -> MapPermission` — The owner of the marker the click was on: `ownerOf` says who owns it (the mod knows: a base's owner, its own...
- `static Node(string node) -> MapPermission` — Players who hold the permission node `node` (Kiln.Permissions; register it with `Permissions.Register`).

## MapRect `upcoming` — A rectangle: `MapRect.X`, `MapRect.Y` its top-left corner.
- `MapRect()`
- `MapRect(float X, float Y, float Width, float Height)`
- `Bottom { get; } -> float` — The bottom edge.
- `Center { get; } -> Vector2` — The centre.
- `Contains(Vector2 point) -> bool` — `point` is inside (the right and bottom edges are outside).
- `Height { get; init; } -> float` — The height.
- `IsEmpty { get; } -> bool` — The rectangle has an area.
- `Right { get; } -> float` — The right edge.
- `Width { get; init; } -> float` — The width.
- `X { get; init; } -> float` — The left edge.
- `Y { get; init; } -> float` — The top edge.

## MapScope `upcoming` — Where a map menu entry applies: empty ground, any marker, the registering mod's own markers, another mod's markers, markers with an icon, or anywhere.
- `static AnyMarker { get; } -> MapScope` — Any marker, whoever's it is.
- `static Anywhere { get; } -> MapScope` — Anywhere on the map: empty ground and every marker.
- `static Ground { get; } -> MapScope` — Empty ground: no marker under the cursor.
- `Icon { get; } -> MarkerIcon` — The icon of `MapScope.MarkerIcon`.
- `IdPrefix { get; } -> string?` — The id prefix of `MapScope.OwnMarkers` and `MapScope.MarkersOf`, or null.
- `static MarkerIcon(MarkerIcon icon) -> MapScope` — Markers drawn with the map icon `icon` (any mod's).
- `static MarkersOf(string modId, string? idPrefix = null) -> MapScope` — The markers of the mod `modId`, optionally only those whose id starts with `idPrefix`.
- `Matches(MapClick click, string? modId) -> bool` — Whether a click at `click` is in this scope for the mod `modId` (the mod that registered it: "own" markers are its).
- `static OwnMarkers(string? idPrefix = null) -> MapScope` — The registering mod's own markers (set by it on this client, or sent by its server half), optionally only those...

## MapTrigger `upcoming` — When the game's own map menu opens: the right mouse button with exactly these modifiers, or never.
- `IsNever { get; } -> bool` — The game's map menu never opens from the mouse.
- `Matches(MapButton button, KeyMods mods) -> bool` — A press of `button` with `mods` is this trigger.
- `Mods { get; } -> KeyMods?` — The modifiers held with the right button, or null for `MapTrigger.Never`.
- `static Never { get; } -> MapTrigger` — Never: the game's map menu does not open from the mouse at all.
- `static RightClick { get; } -> MapTrigger` — A plain right-click (no Ctrl, Shift or Alt).
- `static RightClickWith(KeyMods mods) -> MapTrigger` — A right-click with exactly `mods` held (e.g. `KeyMods.Shift`).

## MapView `upcoming` — The game's world map as one frame showed it on this client: where the world is on the screen, the part of it that shows, the zoom, and conversions between the game...
- `AgeMilliseconds { get; } -> long` — How old the view was when it was read, in milliseconds.
- `Center { get; } -> WorldPosition` — The world position at the middle of `MapView.Visible` (height 0).
- `ClientSize { get; } -> Vector2` — The game window's client size the pixels are of.
- `Frame { get; } -> ulong` — The game UI frame this view is of (it counts up while the game runs).
- `GameCursor { get; } -> WorldPosition?` — The world position under the game's own mouse cursor as the game kept it that frame, or null (a controller drives...
- `HasVisibleFrame { get; } -> bool` — `MapView.Visible` is the map's own frame (feature `map.view.clip`).
- `InMenuTab { get; } -> bool` — The map is the in-game menu's map tab (true) or the map screen M opens (false).
- `IsOnMap(Vector2 pixel) -> bool` — `pixel` shows the map: inside `MapView.Visible` and inside the world.
- `IsVisible(WorldPosition world) -> bool` — `world` shows on the map now (inside `MapView.Visible`).
- `MetresPerPixel { get; } -> double` — Metres per client pixel at this zoom.
- `MetresToPixels(double metres) -> float` — The distance on the screen, in client pixels, of `metres` on the map at this zoom.
- `PixelsPerMetre { get; } -> double` — Client pixels per metre at this zoom.
- `ScreenToWorld(Vector2 pixel) -> WorldPosition` — The world position under `pixel` (client pixels), anywhere on the plane, also off the map (height 0).
- `TryScreenToWorld(Vector2 pixel, out WorldPosition world) -> bool` — The world position under `pixel` when it is on the map: inside `MapView.Visible` and inside the world.
- `Visible { get; } -> MapRect` — Where the map shows, client pixels (the map's frame; the whole `MapView.WorldRect` where the game build gave Kiln no...
- `WorldDepth { get; } -> double` — Metres the map covers from south to north (z).
- `WorldRect { get; } -> MapRect` — The whole world on the screen, client pixels: its left edge is x 0 and its right edge `MapView.WorldWidth`; its...
- `WorldToScreen(WorldPosition world) -> Vector2` — The client pixel where `world` is on the map (its height is ignored).
- `WorldWidth { get; } -> double` — Metres the map covers from west to east (x).
- `Zoom { get; } -> double` — The game's zoom: its UI units per metre (larger is closer).
