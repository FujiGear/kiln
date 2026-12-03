# Map (Kiln.Map)

## Map `0.2.33` — The game's world map on this client: whether it is open, its view (centre, zoom, conversions between the screen and the world) and the clicks on it.
- `static Available { get; } -> bool` — The map view is read on this client (capability `map.view`).
- `static CanControl(MapOperation operation) -> bool` `0.2.39` — `operation` is available on this game build and Kiln.
- `static CenterOn(WorldPosition position, int? zoomStep = null, MapScreen screen = default(MapScreen)) -> Task<MapControlResult>` `0.2.39` — Centres the map that shows on `position` with the map's own focus, the one the game's map uses to show a marker: the...
- `static Clicked -> Action<MapClick>?` — A click with any mouse button on the open map (on its visible part), on the game's main thread after the click.
- `static Close() -> Task<MapControlResult>` `0.2.39` — Closes the map that shows now, with the game's own close: as if the player pressed Escape (the game's close sound...
- `static Close(MapScreen screen) -> Task<MapControlResult>` `0.2.39` — Closes the map only while `screen` still shows (a handle from `Map.State` or a click's `MapView.Screen`): once the...
- `static ControlUnavailableReason(MapOperation operation) -> string` `0.2.39` — Why `operation` is not available here ("" when it is).
- `static GameMarkersAvailable { get; } -> bool` `upcoming` — This game build's map hover is read here: `MapView.GameMarker` names the game's marker under the cursor while the...
- `static GameMarkersUnavailableReason { get; } -> string` `upcoming` — Why `Map.GameMarkersAvailable` is false ("" when it is true).
- `static IsOpen { get; } -> bool` — The game's world map is open now (the M screen or the in-game menu's map tab).
- `static Open(MapScreenKind kind = MapScreenKind.Standalone) -> Task<MapControlResult>` `0.2.39` — Opens the map as the game's own UI asks for a screen: `MapScreenKind.Standalone` as the map key opens it...
- `static State { get; } -> MapState` `0.2.39` — The map's screen state of the last UI frame (see `MapState`).
- `static SwitchTab(MapMenuTab tab, MapScreen screen = default(MapScreen)) -> Task<MapControlResult>` `0.2.39` — Switches the in-game menu (also the map key's map) to `tab`, as the game's own tab keys do; with `screen` only while...
- `static View { get; } -> MapView?` — The map's view now, in the game window's client pixels, or null while it is not open (or not `Map.Available`).

## MapActionRequest `0.2.33` — A map action as the server got it: who asked, and the click's context.
- `MapActionRequest(string Action, string Mod, EntityId Player, string PlayerName, ulong AccountId, WorldPosition Position, MapMarkerRef? Marker, string? Argument)`
- `AccountId { get; init; } -> ulong` — The game's account id of the player (0 when unknown).
- `Action { get; init; } -> string` — The action's id.
- `Argument { get; init; } -> string?` — The entry's `MapMenuEntry.Argument`, or null.
- `FindGround(double fromHeight = 1500) -> WorldPosition?` — The first downward air-to-solid voxel crossing below `fromHeight`, down to Y=-200.
- `FindGroundAsync(double fromHeight = 1500, TimeSpan? timeout = null) -> Task<WorldPosition?>` — `MapActionRequest.FindGround`, with a bounded load/retry when the column is unresolved.
- `Height { get; init; } -> double?` — The height the client knew there (a marker's), or null.
- `Hosted { get; init; } -> bool` — The game is hosted by the player who asked: client and server are this process.
- `Marker { get; init; } -> MapMarkerRef?` — The Kiln marker that was under the cursor, or null.
- `Mod { get; init; } -> string` — The mod the action is of (the one that registered it, and whose entry asked).
- `Player { get; init; } -> EntityId` — The player who asked: the sender's own player entity on the server world (from its connection, never from the message).
- `PlayerName { get; init; } -> string` — The player's name.
- `Position { get; init; } -> WorldPosition` — The clicked world position (height 0 unless `MapActionRequest.Height` is known).
- `TimeLeft { get; } -> TimeSpan` — How long the client still waits for the answer (its limit is 10 seconds from the request, less a second's margin for...

## MapActionResult `0.2.33` — A map action's answer.
- `MapActionResult(MapActionStatus Status, string? Reason)`
- `static Done(string? message = null) -> MapActionResult` — Done, with an optional message for the player.
- `static Fail(string reason) -> MapActionResult` — Failed, with the reason.
- `Message { get; init; } -> string?` — A line the action sends back with an ok (shown by the mod's `MapMenuEntry.OnResult`), or null.
- `Ok { get; } -> bool` — It ran (`MapActionStatus.Ok`).
- `Reason { get; init; } -> string?` — Why it was refused or failed, in words for the player; null when ok.
- `static Refuse(string reason) -> MapActionResult` — Refused, with the reason the player sees.
- `Status { get; init; } -> MapActionStatus` — Ok, refused or failed.

## MapActions `0.2.33` — Map actions: the server half of a map menu entry.
- `static Handle(string id, MapPermission permission, Func<MapActionRequest, MapActionResult> handler) -> IDisposable` — Declares the map action `id` of the calling mod on the server: `permission` is checked first, then `handler` runs...
- `static Handle(string id, MapPermission permission, Func<MapActionRequest, Task<MapActionResult>> handler) -> IDisposable` — Like `MapActions.Handle` for a handler that waits (a teleport): its task's result is the answer (the 10-second limit...
- `const MaxActionsPerMod = 64 -> int` — The most actions one mod declares.
- `const MaxArgumentBytes = 512 -> int` — The most UTF-8 bytes of `MapMenuEntry.Argument`.
- `static Run(string id, MapClick click, string? argument = null) -> Task<MapActionResult>` — Runs the calling mod's map action `id` on the server with `click`'s context.

## MapActionStatus `0.2.33` — How a map action ended.
enum: Ok, Refused, Failed

## MapButton `0.2.33` — A mouse button on the map.
enum: Left, Right, Middle, Back, Forward

## MapClick `0.2.33` — A click on the world map: which button, where in the world, the marker under the cursor if any, and the map's view at the time.
- `MapClick(MapButton Button, KeyMods Mods, Vector2 Pixel, WorldPosition Position, MapMarkerRef? Marker, MapView View)`
- `Button { get; init; } -> MapButton` — The mouse button.
- `Height { get; init; } -> double?` — The ground's height there when it is known (the marker's height on a marker), else null: the map is a view from...
- `Marker { get; init; } -> MapMarkerRef?` — The Kiln marker under the cursor, or null.
- `Mods { get; init; } -> KeyMods` — Ctrl, Shift and Alt held at the press.
- `OnGround { get; } -> bool` — The click was on no Kiln marker (`MapClick.Marker` null).
- `OpenedMenu { get; init; } -> bool` — Kiln's map menu took this click: a plain right-click the game did not get (a mod cancelled or moved the game's map...
- `Pixel { get; init; } -> Vector2` — The cursor in the game window's client pixels.
- `Position { get; init; } -> WorldPosition` — The world position under the cursor (height 0: see `MapClick.Height`); on a marker, the cursor's position, not the...
- `ReachedGame { get; init; } -> bool` — The game got this press as without Kiln.
- `View { get; init; } -> MapView` — The map's view at the press.

## MapControlRefusal `0.2.39` — Why a map control did nothing.
enum: None, Unavailable, NotOpen, StaleScreen, StaleSession, Busy, InputHeld, NotSeen, Closing, NotInGame, NotOnClient, WrongThread, QueueFull

## MapControlResult `0.2.39` — The end of a map control: done, or refused with the reason (nothing happened then).
- `MapControlResult(MapOperation Operation, MapControlRefusal Refusal, string Message)`
- `Message { get; init; } -> string` — What happened, or why not, in words (never null).
- `Ok { get; } -> bool` — It was done.
- `Operation { get; init; } -> MapOperation` — What was asked.
- `Reason { get; } -> string?` — Why not (the message, else the refusal), or null when it was done.
- `Refusal { get; init; } -> MapControlRefusal` — `MapControlRefusal.None` when it was done.

## MapEntryState `0.2.33` — Whether an entry shows, and whether it can be chosen.
- `MapEntryState()`
- `MapEntryState(bool Visible, bool Enabled, string? Reason)`
- `static Disabled(string reason) -> MapEntryState` — Shown greyed out with `reason`.
- `Enabled { get; init; } -> bool` — It can be chosen (a disabled entry shows greyed, with `Reason` as its tooltip).
- `static Hidden { get; } -> MapEntryState` — Not shown at all.
- `Reason { get; init; } -> string?` — Why it is disabled, shown to the player; null when enabled.
- `static Shown { get; } -> MapEntryState` — Shown and enabled.
- `Visible { get; init; } -> bool` — It shows in the menu.

## MapGameMarker `upcoming` — One of the game's own markers on the world map: the one under the game's mouse cursor in a frame (`MapView.GameMarker`).
- `DisplayName { get; } -> string` — The marker's name for players, never null or empty: the game's own text of `MapGameMarker.NameTag` in the game's...
- `DisplayNameSource { get; } -> DisplayNameSource` — Where `MapGameMarker.DisplayName` came from.
- `Height { get; } -> double?` — The marker's height (`MapGameMarker.Position`'s y) when the game keeps one, else null (the game keeps 0 for a marker...
- `Icon { get; } -> MarkerIcon` — Its marker type, the same ids as `Icons` (`MarkerIconInfo.Icon`).
- `MarkerId { get; } -> uint` — The game's id of the marker (a hash the game keeps with it; 0 for some).
- `NameTag { get; } -> uint` — The game's text tag of the marker's name, or 0 when the entry names none.
- `Position { get; } -> WorldPosition` — Where the game keeps the marker, metres, with its height (`WorldPosition.Y`; 0 where the game keeps none: see...

## MapGameMenu `0.2.33` — The game's own menu on the world map: the "(Waypoint)" popup a right-click opens on empty map (Send Ping, Create Marker, Set Waypoint) and the one it opens on a marker.
- `static Opening -> Action<MapGameMenuOpening>?` — A press the game's map menu is about to get, on the visible map: the right button (with the modifiers of...
- `static Rebind(MapTrigger trigger) -> MapGameMenuBinding` — Moves the game's map menu to `trigger` for as long as the returned binding is held (and the mod is loaded): a...
- `static SetBy { get; } -> string?` — The id of the mod whose trigger applies now (`MapGameMenu.Trigger`), or null.
- `static Trigger { get; } -> MapTrigger?` — The trigger the game's map menu opens on now, or null: no mod asked, the game gets every right-click as without Kiln.

## MapGameMenuBinding `0.2.33` — A trigger a mod gave the game's map menu (`MapGameMenu.Rebind`).
- `Dispose() -> void` — Takes the trigger back.
- `Ok { get; } -> bool` — It was registered (it may still be overridden by a newer one: `MapGameMenu.SetBy`).
- `Reason { get; } -> string?` — Why not, or null.
- `Trigger { get; } -> MapTrigger` — The trigger this binding asks for.

## MapGameMenuOpening `0.2.33` — A press the game's map menu is about to get (`MapGameMenu.Opening`): cancel it and the game never sees that press, so its menu does not open.
- `Cancel() -> void` — The game does not get this press: its map menu does not open, and where the press is a plain right-click Kiln's own...
- `Cancelled { get; } -> bool` — A handler cancelled it (also one before this handler).
- `CancelledBy { get; } -> string?` — The id of the mod whose handler cancelled it first, or null.
- `Click { get; } -> MapClick` — The press: the button, the modifiers, the world position, the Kiln marker under the cursor and the view.

## MapMarkerKind `0.2.33` — What kind of map marker a `MapMarkerRef` is.
enum: Kiln

## MapMarkerRef `0.2.33` — A marker under the cursor: a Kiln.Markers marker on the map (`MarkerSpec.Id` and the mod that set or sent it).
- `MapMarkerRef(string Id, string Owner, MarkerSource Source, MarkerIcon Icon, WorldPosition Position)`
- `Icon { get; init; } -> MarkerIcon` — Its map icon.
- `Id { get; init; } -> string` — The marker's id (`MarkerSpec.Id`), unique within `Owner`.
- `IsOwnedBy(string modId) -> bool` — The marker belongs to the mod `modId`.
- `Kind { get; init; } -> MapMarkerKind` — What kind of marker it is (Kiln markers only: the game's own marker under the cursor is `MapView.GameMarker`, since...
- `Owner { get; init; } -> string` — The id of the mod the marker belongs to (its namespace in Kiln.Markers: the mod that set it on this client, or the...
- `Position { get; init; } -> WorldPosition` — Where the map shows it (a marker that follows an entity: where it was at the click).
- `Source { get; init; } -> MarkerSource` — Set on this client (`MarkerSource.Local`) or sent by the server (`MarkerSource.Received`).

## MapMenu `0.2.33` — Kiln's menu at a right-click on the world map.
- `static Add(MapMenuEntry entry) -> MapMenuRegistration` — Adds a static entry for the calling mod.
- `static AddProvider(MapScope scope, Func<MapClick, IEnumerable<MapMenuEntry>?> entries) -> MapMenuRegistration` — Adds a provider for the calling mod: `entries` is called each time the menu opens on a spot in `scope`, with the...
- `static Close() -> void` — Closes Kiln's map menu if it is open.
- `static IsOpen { get; } -> bool` — Kiln's map menu is open now.
- `const MaxEntries = 128 -> int` — The most entries one menu shows.
- `const MaxEntriesPerMod = 32 -> int` — The most entries one mod shows in one menu.
- `const MaxRegistrationsPerMod = 64 -> int` — The most registrations one mod may hold.

## MapMenuEntry `0.2.33` — One entry of Kiln's map menu.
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

## MapMenuRegistration `0.2.33` — A registration in Kiln's map menu (`MapMenu.Add`, `MapMenu.AddProvider`).
- `Dispose() -> void` — Removes it.
- `Ok { get; } -> bool` — It was added.
- `Reason { get; } -> string?` — Why not, or null.

## MapMenuTab `0.2.39` — A tab of the game's in-game menu (the tabbed screen the map is one tab of).
enum: None, Map, Journal, Crafting, Inventory, Character, Skills, Social, Other

## MapOperation `0.2.39` — A map control operation.
enum: Close, Open, SwitchTab, CenterOn

## MapPermission `0.2.33` — Who may run a map action: the check runs on the server before the handler, on the tick thread.
- `MapPermission(MapPermission original)`
- `static Admin { get; } -> MapPermission` — Server admins only (Kiln.Permissions: `Permissions.IsAdmin` of the player).
- `static AllOf(params MapPermission[] all) -> MapPermission` — Allowed when every one of `all` allows (the first refusal's reason).
- `static AnyOf(params MapPermission[] any) -> MapPermission` — Allowed when any one of `any` allows (else the first refusal's reason).
- `static AnyPlayer { get; } -> MapPermission` — Every player.
- `abstract Check(MapActionRequest request) -> string?` — Null when `request` may run, else the reason the player sees.
- `static Custom(Func<MapActionRequest, string?> check) -> MapPermission` — The mod's own check: `check` returns null to allow, else the reason.
- `static MarkerOwner(Func<MapActionRequest, EntityId?> ownerOf) -> MapPermission` — The owner of the marker the click was on: `ownerOf` says who owns it (the mod knows: a base's owner, its own...
- `static Node(string node) -> MapPermission` — Players who hold the permission node `node` (Kiln.Permissions; register it with `Permissions.Register`).

## MapRect `0.2.33` — A rectangle: `MapRect.X`, `MapRect.Y` its top-left corner.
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

## MapScope `0.2.33` — Where a map menu entry applies: empty ground, any marker, the registering mod's own markers, another mod's markers, markers with an icon, or anywhere.
- `static AnyMarker { get; } -> MapScope` — Any marker, whoever's it is.
- `static Anywhere { get; } -> MapScope` — Anywhere on the map: empty ground and every marker.
- `static Ground { get; } -> MapScope` — Empty ground: no marker under the cursor.
- `Icon { get; } -> MarkerIcon` — The icon of `MapScope.MarkerIcon`.
- `IdPrefix { get; } -> string?` — The id prefix of `MapScope.OwnMarkers` and `MapScope.MarkersOf`, or null.
- `static MarkerIcon(MarkerIcon icon) -> MapScope` — Markers drawn with the map icon `icon` (any mod's).
- `static MarkersOf(string modId, string? idPrefix = null) -> MapScope` — The markers of the mod `modId`, optionally only those whose id starts with `idPrefix`.
- `Matches(MapClick click, string? modId) -> bool` — Whether a click at `click` is in this scope for the mod `modId` (the mod that registered it: "own" markers are its).
- `static OwnMarkers(string? idPrefix = null) -> MapScope` — The registering mod's own markers (set by it on this client, or sent by its server half), optionally only those...

## MapScreen `0.2.39` — A handle of one showing of the map (or of the in-game menu): the client session and Kiln's counter of screens.
- `MapScreen()`
- `MapScreen(ulong Session, ulong Generation)`
- `Generation { get; init; } -> ulong` — Kiln's number of that showing (0: none).
- `IsNone { get; } -> bool` — This is `MapScreen.None`.
- `static None { get; } -> MapScreen` — No screen: a control given it acts on whatever shows when Kiln acts.
- `Session { get; init; } -> ulong` — The client session it showed in.

## MapScreenKind `0.2.39` — How the game shows its world map.
enum: None, Standalone, MenuTab

## MapState `0.2.39` — The map's screen state of the last UI frame: whether the map shows and how, the in-game menu's tab, the map's centre and zoom, and the screen's handle.
- `MapState(bool IsOpen, MapScreenKind Screen, MapMenuTab Tab, MapScreen Handle)`
- `CanZoom { get; init; } -> bool` — This game build's zoom steps are read here: `MapState.ZoomStep` while the map shows, and `Map.CenterOn` takes a zoom...
- `Center { get; init; } -> WorldPosition?` — The world position at the middle of the map (height 0), or null while it does not show.
- `Closing { get; init; } -> bool` — The map's menu is closing (Escape, its key, or `Map.Close`) and fades out.
- `Frame { get; init; } -> ulong` — The UI frame this is of (0: none yet).
- `Handle { get; init; } -> MapScreen` — The screen that shows (the map, else the in-game menu); `MapScreen.None` before the first UI frame.
- `InGame { get; init; } -> bool` — The game's InGame HUD shows (no screen over the game).
- `IsOpen { get; init; } -> bool` — The map shows.
- `Screen { get; init; } -> MapScreenKind` — How it shows.
- `Tab { get; init; } -> MapMenuTab` — The in-game menu's tab while the tabbed menu shows (also on another tab than the map), else `MapMenuTab.None`.
- `TabDisplayName { get; } -> string` — The menu's tab as words for players ("Map", "Journal", ...; "No menu" without one).
- `Zoom { get; init; } -> double?` — The map's zoom (the game's UI units per metre), or null while it does not show.
- `ZoomStep { get; init; } -> int?` — The map's zoom step: 0 is its widest view, `MapState.ZoomStepCount` - 1 its closest (Kiln orders the game's steps by...
- `ZoomStepCount { get; init; } -> int?` — How many zoom steps the map has (the game's zoom buttons step through them), or null as for `MapState.ZoomStep`.

## MapTrigger `0.2.33` — When the game's own map menu opens: the right mouse button with exactly these modifiers, or never.
- `IsNever { get; } -> bool` — The game's map menu never opens from the mouse.
- `Matches(MapButton button, KeyMods mods) -> bool` — A press of `button` with `mods` is this trigger.
- `Mods { get; } -> KeyMods?` — The modifiers held with the right button, or null for `MapTrigger.Never`.
- `static Never { get; } -> MapTrigger` — Never: the game's map menu does not open from the mouse at all.
- `static RightClick { get; } -> MapTrigger` — A plain right-click (no Ctrl, Shift or Alt).
- `static RightClickWith(KeyMods mods) -> MapTrigger` — A right-click with exactly `mods` held (e.g. `KeyMods.Shift`).

## MapView `0.2.33` — The game's world map as one frame showed it on this client: where the world is on the screen, the part of it that shows, the zoom, and conversions between the game...
- `AgeMilliseconds { get; } -> long` — How old the view was when it was read, in milliseconds.
- `Center { get; } -> WorldPosition` — The world position at the middle of `MapView.Visible` (height 0).
- `ClientSize { get; } -> Vector2` — The game window's client size the pixels are of.
- `Frame { get; } -> ulong` — The game UI frame this view is of (it counts up while the game runs).
- `GameCursor { get; } -> WorldPosition?` — The world position under the game's own mouse cursor as the game kept it that frame, or null (a controller drives...
- `GameMarker { get; } -> MapGameMarker?` `upcoming` — The game's own map marker under the game's mouse cursor in that frame (the one its hover card names), or null: no...
- `HasVisibleFrame { get; } -> bool` — `MapView.Visible` is the map's own frame (feature `map.view.clip`).
- `InMenuTab { get; } -> bool` — The map is the in-game menu's map tab (true) or the map screen M opens (false).
- `IsOnMap(Vector2 pixel) -> bool` — `pixel` shows the map: inside `MapView.Visible` and inside the world.
- `IsVisible(WorldPosition world) -> bool` — `world` shows on the map now (inside `MapView.Visible`).
- `MetresPerPixel { get; } -> double` — Metres per client pixel at this zoom.
- `MetresToPixels(double metres) -> float` — The distance on the screen, in client pixels, of `metres` on the map at this zoom.
- `PixelsPerMetre { get; } -> double` — Client pixels per metre at this zoom.
- `Screen { get; } -> MapScreen` `0.2.39` — The map's screen this view is of: a handle that `Map.Close` and the other map controls check, so they do nothing...
- `ScreenToWorld(Vector2 pixel) -> WorldPosition` — The world position under `pixel` (client pixels), anywhere on the plane, also off the map (height 0).
- `TryScreenToWorld(Vector2 pixel, out WorldPosition world) -> bool` — The world position under `pixel` when it is on the map: inside `MapView.Visible` and inside the world.
- `Visible { get; } -> MapRect` — Where the map shows, client pixels (the map's frame; the whole `MapView.WorldRect` where the game build gave Kiln no...
- `WorldDepth { get; } -> double` — Metres the map covers from south to north (z).
- `WorldRect { get; } -> MapRect` — The whole world on the screen, client pixels: its left edge is x 0 and its right edge `MapView.WorldWidth`; its...
- `WorldToScreen(WorldPosition world) -> Vector2` — The client pixel where `world` is on the map (its height is ignored).
- `WorldWidth { get; } -> double` — Metres the map covers from west to east (x).
- `Zoom { get; } -> double` — The game's zoom: its UI units per metre (larger is closer).
