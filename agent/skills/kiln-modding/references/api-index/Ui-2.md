# Ui (Kiln.Ui): part 2 of 3

## RenderFrameEvent — Posted on the Kiln event bus once per presented frame of the game client, while anything subscribes to it (Forge: `RenderGuiEvent` / `RenderLevelStageEvent`).
- `Camera { get; } -> RenderCamera` — The camera the game renders with this frame (`RenderCamera.Valid` expires 500 ms after the last write, or is false...
- `Capturing { get; } -> bool` — A Kiln screen or window has the mouse and keyboard.
- `DeltaSeconds { get; } -> float` — Seconds since the previous frame (at most 0.25).
- `Draw { get; } -> RenderDraw` — Drawing in pixels, under Kiln's windows and over the game's picture, the game's menus included.
- `Fps { get; } -> float` — Frames per second, smoothed over about half a second.
- `Frame { get; } -> ulong` — Overlay frames since the game started.
- `Height { get; } -> float` — Screen height in pixels (`RenderFrameEvent.Width` is the width).
- `MenuOpen { get; } -> bool` — The Kiln menu is open.
- `PlayHud { get; } -> RenderDraw` `0.2.35` — Drawing in pixels like `RenderFrameEvent.Draw`, but only on the game's play HUD: it draws nothing while one of the...
- `PlayHudShown { get; } -> bool` `0.2.35` — True when the game's play HUD shows this frame: no known game menu covers the world, so `RenderFrameEvent.PlayHud`...
- `Scale { get; } -> float` — UI scale (DPI); multiply your own pixel sizes by it.
- `Screen { get; } -> GameScreen` — The game's screen (main menu, in game, map, ...): the one read for this frame (since 0.2.0-dev.31; read again at...
- `Width { get; } -> float` — Screen size in pixels.
- `World { get; } -> WorldDraw` — Drawing at world positions with `RenderFrameEvent.Camera`.
- `WorldOverMenus { get; } -> WorldDraw` `0.2.17` — Drawing at world positions like `RenderFrameEvent.World`, but also while a game menu (map, inventory, crafting, ...)...

## RenderStats — `Render.Stats`: handlers, frames posted, the time all handlers took (last frame and the slowest), handlers turned off, and the camera's state.
- `RenderStats()`
- `RenderStats(int Handlers, long Frames, double LastFrameMs, double MaxFrameMs, int Disabled, bool Camera, bool CameraValid, long CameraFrames)`
- `Camera { get; init; } -> bool` — The game's camera is found on this build (`Render.CameraAvailable`).
- `CameraFrames { get; init; } -> long` — Camera writes seen since the game started.
- `CameraValid { get; init; } -> bool` — A camera was written lately (`RenderCamera.Valid`).
- `Disabled { get; init; } -> int` — How many handlers were turned off (over budget, stalls or exceptions).
- `Frames { get; init; } -> long` — Frames posted to them.
- `Handlers { get; init; } -> int` — How many `RenderFrameEvent` handlers are subscribed.
- `LastFrameMs { get; init; } -> double` — The time all handlers took in the last frame, in milliseconds.
- `MaxFrameMs { get; init; } -> double` — The longest time all handlers took in one frame, in milliseconds.

## RenderTexture `0.2.42` — A picture Kiln keeps on the GPU for a mod (since 0.2.0-dev.32.14), filled by captures of the game's presented frame: the 3D view with the game's HUD and menus, and...
- `Capture(RenderCaptureArea? area = null, bool readBack = false) -> RenderTextureReason` — Asks for one capture of `area` (default: the whole picture) at Kiln's next overlay frame (a frame the budget has...
- `CaptureEvery(TimeSpan interval, RenderCaptureArea? area = null, bool readBack = false) -> RenderTextureReason` — Like `RenderTexture.Capture`, again every `interval` (16 ms to one hour) until `RenderTexture.StopCapturing`...
- `Captures { get; } -> long` — Captures completed into it.
- `Covered { get; } -> bool` — Kiln's screen pass (its effects, the blurred backdrop behind Kiln's menus) drew over the last captured frame.
- `Detail { get; } -> string` — Why, in words; empty when nothing is wrong.
- `DisplayName { get; } -> string` — The name given at creation, or "Render texture WxH".
- `Dispose() -> void` — Ends the texture now; its GPU image goes once no frame in flight uses it.
- `Frame { get; } -> ulong` — The overlay frame (present count) of the last completed capture; 0 before the first.
- `Height { get; } -> int` — Height in pixels (1..4096), fixed at creation.
- `Image { get; } -> UiImage` — The image to draw: Kiln's (its Dispose does nothing), the same object for the texture's life.
- `LastRefusal { get; } -> RenderTextureReason` — The last capture request's refusal (None: accepted).
- `Pending { get; } -> bool` — A capture waits for one of Kiln's overlay frames.
- `PixelsReady { get; } -> bool` — The last capture's pixels can be read (`RenderTexture.ReadPixels`; asked with readBack).
- `ReadPixels() -> byte[]?` — The last capture's pixels (asked with readBack): `RenderTexture.Width` x `RenderTexture.Height` x 4 bytes of 8-bit...
- `Reason { get; } -> RenderTextureReason` — Why the texture is in its state (None when Ready or freshly Waiting).
- `Repeating { get; } -> bool` — A repeating capture is on (`RenderTexture.CaptureEvery`).
- `State { get; } -> RenderTextureState` — The current state, also after disposal.
- `StopCapturing() -> void` — Cancels the waiting or repeating capture; the picture already in it stays.
- `TryReadPixels(Span<byte> rgba) -> bool` — `RenderTexture.ReadPixels` into `rgba` (at least `RenderTexture.Width` x `RenderTexture.Height` x 4 bytes); false...
- `Width { get; } -> int` — Width in pixels (1..4096), fixed at creation.

## RenderTextureReason `0.2.42` — Why a `RenderTexture` is in its state, or why a capture was refused (`RenderTexture.Capture`).
enum: None, NoBackend, OverlayOff, Unreadable, Format, Released, OwnerUnloaded, WorldChanged, DeviceChanged, GpuMemory, OwnerLimit, TotalLimit, MemoryLimit, PictureChanged, ImageLimit

## RenderTextureState `0.2.42` — A `RenderTexture`'s state.
enum: Waiting, Ready, Ended, Failed, Unavailable

## RenderTextureStats `0.2.42` — `Render.TextureStats`: the render textures of every mod.
- `RenderTextureStats()`
- `RenderTextureStats(bool Available, int Live, int Pending, long Bytes, long Captures, long Deferred, string Detail)`
- `Available { get; init; } -> bool` — Textures and captures work now (`Render.TextureCapability`'s native side).
- `Bytes { get; init; } -> long` — GPU and read-back memory the textures hold.
- `Captures { get; init; } -> long` — Captures recorded since the game started.
- `Deferred { get; init; } -> long` — Overlay frames in which a due capture had to wait for the budget.
- `Detail { get; init; } -> string` — Why render textures are off, in words; empty when they work.
- `Live { get; init; } -> int` — Live textures, all mods.
- `Pending { get; init; } -> int` — Captures waiting for one of Kiln's overlay frames.

## ScreenChangedEvent — Posted on Kiln's event bus when the game screen changes (Forge: ScreenEvent.Opening / Closing).
- `ScreenChangedEvent(GameScreen previous, GameScreen current)`
- `Current { get; } -> GameScreen` — The screen after the change.
- `KindChanged { get; } -> bool` — The kind opened (`ScreenChangedEvent.Current`.Kind) when it differs from the previous one.
- `Previous { get; } -> GameScreen` — The screen before the change.

## ScreenKind — What kind of screen the player looks at (a summary of `GameUiState` and `HudScreen`).
enum: None, Title, MainMenu, Loading, Cinematic, Credits, InGame, PauseMenu, Settings, Inventory, Map, Journal, Character, Crafting, SkillTree, Storage, Dialog, Chat, Other

## SilhouetteReason `0.2.41` — Why a through-walls silhouette was not drawn as asked in the latest overlay frame (`WorldOutline.SilhouetteReason`).
enum: None, NotThroughWalls, OutlineNotShown, ShapePending, NoMeshShape, MeshUnavailable, NotInView

## SilhouetteShape `0.2.41` — The shape of a through-walls silhouette (`OutlineOptions.Silhouette`, `WorldOutline.SilhouetteShown`).
enum: Auto, Box, Mesh

## SlotButton `0.2.12` — A mouse button on a slot.
enum: Left, Right, Pad `0.2.14`

## SlotClick `0.2.12` — A click on a slot the game drew.
- `SlotClick(SlotButton Button, SlotModifiers Modifiers, VisibleSlot Slot, GameScreen Screen, bool Taken)`
- `Button { get; init; } -> SlotButton` — The button that was pressed.
- `Holder { get; } -> EntityId` — The entity whose inventory holds the slot (the player, a chest), when the game's models said.
- `Item { get; } -> ItemId` — The item in the slot (`VisibleSlot.Item`); 0 for an empty slot.
- `ItemEntity { get; } -> EntityId` — The item entity (weapons, tools, armour, cans).
- `Level { get; } -> int` `0.2.14` — The item's level as the game drew the slot (`VisibleSlot.Level`).
- `Modifiers { get; init; } -> SlotModifiers` — The modifier keys held with it.
- `Pad { get; init; } -> KeyChord?` `0.2.14` — The controller chord pressed, for a `SlotClickOptions.Pad` click (`SlotButton.Pad`); null for a mouse click.
- `Pointer { get; init; } -> Vector2?` `0.2.13` — Where the button went down, in the overlay's pixels: the space `UiDraw` draws in and `UiDraw.Pointer` reports, with...
- `Rarity { get; } -> ItemRarity?` `0.2.14` — The item's rarity as the game drew the slot (`VisibleSlot.Rarity`).
- `Screen { get; init; } -> GameScreen` — The game screen the click was on.
- `Slot { get; init; } -> VisibleSlot` — The slot that was clicked, as the game drew it.
- `Taken { get; init; } -> bool` — True when Kiln kept the press from the game (`SlotClickOptions.Take`).

## SlotClickOptions `0.2.12` — Which clicks a handler gets (`Inventory.OnClick`).
- `Button { get; init; } -> SlotButton` — The mouse button.
- `Modifiers { get; init; } -> SlotModifiers` — Held exactly (None: a plain click).
- `Pad { get; init; } -> KeyChord?` `0.2.14` — A game controller's button or combination instead of a mouse click (`KeyChord.Parse("Pad:LS")`, `"Pad:LB+A"`...
- `Take { get; init; } -> bool` — The game never sees the press (no pick-up, no move).

## SlotMark `0.2.12` — A mark on a slot: drawn over the game's slot, in this player's game only.
- `SlotMark()`
- `SlotMark(Color Color, SlotMarkStyle Style = SlotMarkStyle.Border, float Thickness = 3)`
- `Color { get; init; } -> Color` — The mark's colour (use alpha for `SlotMarkStyle.Fill`).
- `Deconstruct(out Color Color, out SlotMarkStyle Style, out float Thickness) -> void`
- `Equals(SlotMark other) -> bool`
- `static operator !=(SlotMark left, SlotMark right) -> bool`
- `static operator ==(SlotMark left, SlotMark right) -> bool`
- `Style { get; init; } -> SlotMarkStyle` — How the mark is drawn.
- `Thickness { get; init; } -> float` — The line width of a border, and the gap of a corner square, in pixels at UI scale 1 (at least 1 pixel is drawn).

## SlotMarkStyle `0.2.12` — How a mark is drawn on a slot.
enum: Border, Fill, Corner

## SlotModifiers `0.2.12` — Modifier keys held with a click (exact: Ctrl alone is not Ctrl+Shift).
enum: None, Ctrl, Shift, Alt

## StatusLine — A status line of a mod (see `StatusLines`).
- `Dispose() -> void` — Removes the line.
- `Id { get; } -> string` — The line's name within its mod: giving the same one again replaces the line.
- `ModId { get; } -> string` — The mod that added it ("kiln" for Kiln's own).
- `Text { get; } -> IReadOnlyList<string>` — The lines this entry reports right now (a source runs now, on the calling thread).

## StatusLines — Persistent status lines of mods.
- `static Add(Func<string?> source, string? id = null) -> StatusLine` — Adds a line whose text `source` computes whenever someone looks.
- `static All() -> IReadOnlyList<ModStatus>` — Every mod that has lines, in load order, with the lines as of now.
- `static Lines(string modId) -> IReadOnlyList<string>` — The mod's lines now (in the order it added them); empty when it has none.
- `static Remove(string id) -> bool` — Removes the calling mod's line `id`; false when it has none.
- `static Set(string id, string? text) -> StatusLine?` — Sets the text of line `id` of the calling mod, creating it (it stays until changed).
- `static Summary() -> string` — The status as text, one block per mod: `mod-id 1.2.0` and its lines indented.
- `static WriteToLog(Logger? log = null) -> void` — Writes `StatusLines.Summary` into the log (one line per status line, tagged "status").

## TextAlign — Text alignment for `RenderDraw.Text` and its game-style overload.
enum: Left, Center, Right

## TextStyle — Text look for `RenderDraw.Text`.
enum: Plain, Shadow, Outline

## ToastKind — The kind of a `Hud.Toast` message, which sets its look.
enum: Info, Success, Warning, Error

## ToolInput `upcoming` — Tool input sessions: a mod holds keys, mouse buttons, the wheel, the hotbar and game actions back from the game while one of its tools is in use, and gets them itself.
- `static Available { get; } -> bool` — Sessions can begin here (capability `ui.tool_input`).
- `static Begin(ToolInputOptions options) -> ToolInputSession` — Begins a session with `options`: from now until it ends, what they name is the mod's and not the game's.
- `static HotbarAvailable { get; } -> bool` — `ToolInputOptions.Hotbar` works here (capabilities `ui.tool_input` and `client.actionbar_hold`).

## ToolInputEnd `upcoming` — Why a tool input session ended (`ToolInputSession.Ended`).
enum: None, Closed, GameMenu, Death, World, Unloaded

## ToolInputOptions `upcoming` — What `ToolInput.Begin` holds back from the game and hands to the mod.
- `Chords { get; init; } -> IReadOnlyCollection<KeyChord>` — Presses taken only with exactly these modifiers (Ctrl+Z, Shift+R); the same key with other modifiers goes on to the...
- `DisplayName { get; init; } -> string?` — A name for kiln.log and the refusals of other sessions; null or empty: the mod's id.
- `HoldActions { get; init; } -> IReadOnlyCollection<GameAction>` — The game's own actions held released at every input sample, whatever the player bound them to (capability...
- `Hotbar { get; init; } -> bool` — The game's action bar (hotbar) keeps its slot, whatever the player bound to change it: the wheel, the slot keys, a...
- `Keys { get; init; } -> IReadOnlyCollection<uint>` — Keyboard keys taken with any modifiers, as `KeyPress.Code` gives them (the Keys page's codes: letters and digits are...
- `OnEnd { get; init; } -> Action<ToolInputEnd>?` — Once, when the session ends, with the reason, on the thread that ended it (as the mod; not for...
- `OnKey { get; init; } -> Action<KeyPress>?` — A taken key or button: its press, repeats and release (`KeyPress.Owned` for the repeats and the release...
- `OnWheel { get; init; } -> Action<ToolInputWheel>?` — A taken notch of the wheel.
- `Pointer { get; init; } -> bool` — The left and right mouse buttons over the game's view go to `ToolInputOptions.OnKey` (press, release, with...
- `Wheel { get; init; } -> bool` — The wheel's notches go to `ToolInputOptions.OnWheel` (with the modifiers held), not to the game.

## ToolInputSession `upcoming` — A tool input session (`ToolInput.Begin`).
- `Active { get; } -> bool` — It began and has not ended.
- `DisplayName { get; } -> string` — Its name: `ToolInputOptions.DisplayName`, else the mod's id.
- `Dispose() -> void` — Ends the session (`ToolInputEnd.Closed`); nothing after it.
- `Ended { get; } -> ToolInputEnd` — Why it ended; `ToolInputEnd.None` while active or when it never began.
- `IsDown(uint code) -> bool` — A key or button the session took (`ToolInputOptions.Keys`, `ToolInputOptions.Chords`, `ToolInputOptions.Pointer`) is...
- `Ok { get; } -> bool` — The session began.
- `Reason { get; } -> string?` — Why it did not begin; null when `ToolInputSession.Ok`.

## ToolInputWheel `upcoming` — One notch of the mouse wheel a session took (`ToolInputOptions.Wheel`).
- `ToolInputWheel()`
- `ToolInputWheel(int Delta, bool Horizontal, KeyMods Mods)`
- `Delta { get; init; } -> int` — +1 for a notch up (or right, `Horizontal`), -1 for down (or left).
- `Horizontal { get; init; } -> bool` — A tilt of the wheel (left or right) rather than a turn.
- `Mods { get; init; } -> KeyMods` — Ctrl, Shift and Alt held at the notch.

## TooltipColor `0.2.12` — A tooltip line's colour: the game's own palette (the rarity colours of the detail's header), a positive and a negative colour, and a muted one.
enum: Default, Positive, Negative, Common, Uncommon, Rare, Epic, Legendary, Unique, Muted

## TooltipLine `0.2.12` — One line in the game's item detail view: its text, colour, and whether it uses the game's smaller detail text size.
- `TooltipLine()`
- `TooltipLine(UiText Text, TooltipColor Color = TooltipColor.Default, bool Small = false)`
- `Color { get; init; } -> TooltipColor` — The line's colour.
- `Deconstruct(out UiText Text, out TooltipColor Color, out bool Small) -> void`
- `Equals(TooltipLine other) -> bool`
- `static operator !=(TooltipLine left, TooltipLine right) -> bool`
- `static operator ==(TooltipLine left, TooltipLine right) -> bool`
- `Small { get; init; } -> bool` — True to use the game's smaller detail text size.
- `Text { get; init; } -> UiText` — The line's text.

## TooltipPlace `0.2.12` — Where a tooltip line goes in the game's item detail view.
enum: End, AfterStats

## Ui — Kiln's overlay: windows, per-frame drawing, the Kiln menu; the game's screens (`Screens`), entries in its menus (`Menus`), crafting menus (`Crafting`) and full mod...
- `static AddConfigPage(string modId, Action<UiDraw> draw) -> IDisposable` — Adds a page to the Kiln menu's config tab for `modId` (the seam for the config registry: a config editor registers...
- `static Available { get; } -> bool` — The overlay exists in this process (a game client with a supported renderer).
- `static CanConfirm { get; } -> bool` `0.2.35` — The game's own confirmation dialog can ask the player now (capability `ui.confirm`): a game client on the build Kiln...
- `static CanOpenEntityScreen(EntityScreenKind screen) -> bool` `0.2.35` — True when `Ui.OpenEntityScreen` can ask the game for `screen` now (capability `ui.entity_screens`): a game client on...
- `const CharacterPreviewCapability = "ui.character_preview" -> string` `0.2.35` — The local-character preview's capability: available on a game client whose build has every engine site the preview...
- `static Confirm(string title, string body, string yes, string no, CancellationToken cancellationToken = default(CancellationToken)) -> Task<bool>` `0.2.35` — Asks the player a yes/no question in the game's own confirmation dialog (the window the game uses for its...
- `const ConfirmCapability = "ui.confirm" -> string` `0.2.35` — The game's own confirmation dialog for a mod's question (`Ui.Confirm`).
- `static ConfirmUnavailableReason { get; } -> string` `0.2.35` — Why `Ui.CanConfirm` is false, in plain words; empty when it is true.
- `static CreateCharacterPreview(int width, int height) -> UiCharacterPreview` `0.2.35` — Creates a session/local-player-bound character preview (each dimension 1..4096).
- `static EntityScreenNavAvailable { get; } -> bool` `upcoming` — True when `Ui.OpenEntityScreenSession` can open a session now (capability `ui.entity_screens.nav`): a game client on...
- `const EntityScreenNavCapability = "ui.entity_screens.nav" -> string` `upcoming` — The capability of `Ui.OpenEntityScreenSession`: a navigation session over an NPC's or a station's crafting screen.
- `static EntityScreenNavUnavailableReason { get; } -> string` `upcoming` — Why `Ui.EntityScreenNavAvailable` is false, in plain words; empty when it is true.
- `const EntityScreensCapability = "ui.entity_screens" -> string` `0.2.35` — The capability of `Ui.OpenEntityScreen`: the game's screens about an entity.
- `static EntityScreenUnavailableReason(EntityScreenKind screen) -> string` `0.2.35` — Why `Ui.CanOpenEntityScreen` is false for `screen`, in plain words; empty when it is true.
- `static FindWindow(string modId, string placementId) -> UiWindowHandle?` `0.2.23` — A window of `modId` that accepts docks (`UiWindowOptions.AcceptDock`), by its `UiWindowOptions.PlacementId` (else...
- `static Frame -> Action<UiDraw>?` — Every overlay frame (render thread).
- `static ItemIconsAvailable { get; } -> bool` `0.2.7` — Whether `Ui.ItemImage` draws the game's icons here (a game client whose overlay draws, with this Kiln's kiln.ui and...
- `static ItemImage(ItemId item) -> UiImage?` `0.2.7` — The game's own icon of `item` as an image for `UiDraw.Image`, `UiDraw.ImageButton` and `RenderDraw.Image` (since...
- `static ItemImageAsShown(ItemId item) -> UiImage?` `0.2.34` — `Ui.ItemImage` of the item the game shows for `item` (`Items.ShownAs`; since 0.2.0-dev.32.1): for an item as a slot...
- `static LoadFont(byte[] ttf) -> UiFontFile?` `0.2.8` — A TrueType or OpenType font (TTF or OTF) for your own windows (a theme's `UiThemeSpec.Font`, or `UiDraw.ModFont`).
- `static LoadFont(string path) -> UiFontFile?` `0.2.8` — A font file (absolute, or relative to the calling mod's folder); null when it is missing (see `Ui.LoadFont`).
- `static LoadImage(byte[] png) -> UiImage?` — A PNG (8-bit RGBA/RGB/grey, up to 4096x4096) as an image for Kiln windows; null when it is not a PNG or there is no...
- `static LoadImage(string path) -> UiImage?` — A PNG file (absolute, or relative to the calling mod's folder).
- `static MenuOpen { get; set; } -> bool` — The Kiln menu (mods, network, keys).
- `static OpenEntityScreen(EntityId target, EntityScreenKind screen, CancellationToken cancellationToken = default(CancellationToken)) -> Task<EntityScreenOpenResult>` `0.2.35` — Opens one of the game's own screens about an entity for the local player: `screen` about `target`, the screen the...
- `static OpenEntityScreenSession(EntityId target, EntityScreenKind screen, IReadOnlyList<EntityScreenNavEntry> entries, int selected = 0, CancellationToken cancellationToken = default(CancellationToken)) -> Task<EntityScreenSessionResult>` `upcoming` — Opens `screen` about `target` (as `Ui.OpenEntityScreen`) with the mod's own `entries` in the screen's top navigation...
- `static OpenScreens { get; } -> IReadOnlyList<UiScreen>` — The screens open now, the top one last.
- `static OpenWheel(IReadOnlyList<string> entries, Action<int>? onResult = null, UiWheelOptions? options = null) -> UiWheel?` — Opens a radial wheel (`UiWheel`) with `entries`; `onResult` gets the chosen index or -1 (render thread).
- `static Screen(UiText title, Action<UiDraw> draw, UiScreenOptions? options = null) -> UiScreen` — A full screen drawn by `draw` every frame while open (closed at first).
- `static Status { get; } -> UiStatus` — Overlay diagnostics.
- `static Window(string title, Action<UiDraw> draw, UiWindowOptions? options = null) -> UiWindow` — Creates a window drawn by `draw` every frame while open.

## Ui.AmmoList `0.2.15` — The HUD's ammunition (arrows) and spell lists: rows a mod adds or puts in place of the game's, and picks of rows the game cannot equip itself (`AmmoList.Picked`).
- `static Available { get; } -> bool` — Whether `AmmoList.Provide` works on this game build (capability `ui.ammo.list`)...
- `const ListCapability = "ui.ammo.list" -> string` — The capability row of `AmmoList.Provide`: the game build's list builder is measured.
- `const PickCapability = "ui.ammo.pick" -> string` — The capability row of `AmmoList.Picked`: the build's pick of a list row is measured, so Kiln can keep the game from...
- `static Picked -> Action<AmmoListPick>?` — One of this mod's rows that the game cannot equip itself (the item is not in the backpack) was selected: the game...
- `static PicksAvailable { get; } -> bool` — Whether `AmmoList.Picked` works on this game build (capability `ui.ammo.pick`).
- `static Provide(AmmoListKind kinds, Func<AmmoListContext, IReadOnlyList<AmmoListRow>> rows, AmmoListOptions? options = null) -> AmmoListProvider` — Adds rows to the lists in `kinds` (or puts them in place of the game's rows, `AmmoListOptions.Mode`) until the...

## Ui.Crafting — The game's crafting menus: `Ui.Crafting.Current`, `AddPanel`, `AddTab`, `AddSubcategory`.
- `static AddPanel(UiText title, Action<UiDraw, CraftingScreen> draw, CraftingPanelOptions? options = null) -> IDisposable` — A panel drawn next to every open crafting menu (or those `CraftingPanelOptions.When` picks), with the menu's...
- `static AddSubcategory(uint workshop, int tab, UiText label, IEnumerable<uint> recipes) -> CraftingMenuAddition?` — A new subcategory with its own label at the end of tab `tab` (index, -1 = the last) of `workshop`'s crafting menu.
- `static AddTab(uint workshop, UiText label, IEnumerable<uint> recipes, int iconFromTab = -1) -> CraftingMenuAddition?` — A new tab in the crafting menu of `workshop` (keen::WorkshopId; 0 = the player's own crafting), with one subcategory...
- `static Current { get; } -> CraftingScreen?` — The crafting menu open now (station or own, workshop, selected recipe), or null.
- `static Describe(uint workshop = 0) -> string` — The menu configuration and Kiln's additions as JSON (0 = every workshop).
- `static MenuAvailable { get; } -> bool` — The menu extension works on this build (kiln.craftmenu: the client's kiln.content).

## Ui.GameCompass `0.2.41` — A mod's marks on the game's own compass, the strip of bearings at the top of the play HUD (Kiln's own compass strip is another thing: Markers).
- `static Available { get; } -> bool` — Marks can show here (capability `ui.game_compass`): a game client whose compass Kiln found, with kiln-core's...
- `const Capability = "ui.game_compass" -> string` — The capability row: `ui.game_compass`.
- `static Clear() -> void` — Takes all of your mod's marks away (unloading the mod does too).
- `static Remove(string id) -> bool` — Takes your mod's mark `id` away; false when there was none.
- `static Set(string id, GameCompassMark mark) -> GameHudResult` — Adds or replaces your mod's mark `id`.
- `static TryPlace(RenderFrameEvent frame, WorldPosition position, out GameCompassPlace place) -> bool` — Where `position` sits on the game's compass in `frame`, to draw a mark of your own there: false while marks cannot...
- `static UnavailableReason { get; } -> string` — Why `GameCompass.Available` is false, in plain words; empty when it is true.

## Ui.GameHints `0.2.41` — A mod's entries in the game's own key-hint bar, the row of key caps and controller glyphs at the bottom of the game's menu screens (the inventory, a chest, a crafting...
- `static Available { get; } -> bool` — Entries can show here (capability `ui.game_hints`): a game client whose hint bar Kiln found, with kiln-core's...
- `const Capability = "ui.game_hints" -> string` — The capability row: `ui.game_hints`.
- `static Clear() -> void` — Takes all of your mod's entries away (unloading the mod does too).
- `const MaxShown = 8 -> int` — Entries shown in one bar at most (every mod together).
- `static Remove(string id) -> bool` — Takes your mod's entry `id` away; false when there was none.
- `static Set(string id, GameHint hint) -> GameHudResult` — Adds or replaces your mod's entry `id`.
- `static UnavailableReason { get; } -> string` — Why `GameHints.Available` is false, in plain words; empty when it is true.

## Ui.GameScreenRows `0.2.43` — A mod's rows on the game's own screens, drawn with the game's own widgets: value rows (a label and a value, with an optional next value) in a screen's stat list...
- `static Available { get; } -> bool` — Rows can show on at least one screen (`GameScreenRows.Screens`).
- `static CapabilityOf(HudScreen screen) -> string` — The capability row of `screen`: `ui.screen_rows.FlameAltar` for `HudScreen.FlameAltar`.
- `const CapabilityPrefix = "ui.screen_rows." -> string` — The start of every screen's capability row: `ui.screen_rows.`, then the screen's name.
- `static Clear() -> void` — Takes all of your mod's rows away (unloading the mod does too).
- `static IsAvailable(HudScreen screen) -> bool` — Rows can show on `screen` (`GameScreenRows.Support`).
- `const MaxRows = 8 -> int` — Rows of one kind on one screen at most, for your mod (a screen shows this many of a kind, every mod together).
- `const MaxTextBytes = 128 -> int` — UTF-8 bytes of a label, value, next value or tooltip at most.
- `static Remove(string id) -> bool` — Takes your mod's row `id` away (from the next UI frame on); false when there was none.
- `static Screens { get; } -> IReadOnlyList<GameScreenRowSupport>` — The game's screens Kiln knows rows for on this game build, and what each takes now.
- `static Set(string id, GameScreenRow row) -> GameHudResult` — Adds or replaces your mod's row `id`.
- `static Support(HudScreen screen) -> GameScreenRowSupport` — What `screen` takes now; never null (a screen Kiln knows no rows for is not `GameScreenRowSupport.Available`, with...
- `static UnavailableReason { get; } -> string` — Why `GameScreenRows.Available` is false, in plain words; empty when it is true.

## Ui.Inventory `0.2.12` — The game's own inventory slots (backpack, chests, stations): marks and clicks; panels beside the backpack and chest screens, and which of them is open with the...
- `static AddChestButton(string caption, Action<InventoryScreen> handler) -> IDisposable` `0.2.17` — Adds a native game entry to the storage chest's action row, not a Kiln overlay panel.
- `static AddPanel(UiText title, Action<UiDraw, InventoryScreen> draw, InventoryPanelOptions? options = null) -> IDisposable` — A Kiln panel docked beside the game's backpack and chest screens while they are open (Kiln.Ui's widgets, the...
- `const ChestButtonCapability = "ui.chest.buttons" -> string` `0.2.17` — A game-drawn button in the storage chest's own action row.
- `static ClearMarks() -> void` — Removes every mark of your mod.
- `const ClickCapability = "ui.slots.click" -> string` — The capability row of `Inventory.OnClick`.
- `static Hovered { get; } -> VisibleSlot?` — The slot under the cursor in the game's latest UI frame (null: none, or not known).
- `static Mark(EntityId item, SlotMark mark) -> void` — Marks the item's slot wherever the game draws it (backpack, chest, hotbar) until `Inventory.Unmark` or your mod unloads.
- `const MarkCapability = "ui.slots.inspect" -> string` — The capability row of marks and `Inventory.Hovered` (the slot inspection).
- `static MarkWhen(Func<VisibleSlot, SlotMark?> rule) -> IDisposable` — A rule asked for each slot the game drew, every overlay frame (render thread: keep it a lookup). null = no mark.
- `static OnClick(SlotClickOptions options, Action<SlotClick> handler) -> IDisposable` — Calls `handler` (on the client's main thread, after the next UI frame) for each click matching `options` on a slot...
- `const PanelCapability = "ui.inventory.panels" -> string` — The capability row of `Inventory.AddPanel` (where the slots are drawn, the chest's entity).
- `static Screen { get; } -> InventoryScreen?` — The game's backpack or chest screen open now, or null (any thread).
- `static ScreenChanged -> Action<InventoryScreen?, InventoryScreen?>?` — (previous, current) on the game's UI thread right after the UI frame in which a backpack or chest screen opened...
- `static Selected { get; } -> VisibleSlot?` `0.2.14` — The slot the game's own selection is on in its latest UI frame, on a screen with a pointer (the backpack and...
- `const TintCapability = "ui.slots.tint" -> string` `0.2.17` — Native background colour rules for the game's own inventory slots.
- `static TintWhen(Func<UiItemView, Color?> rule, ItemId item = default(ItemId)) -> IDisposable` `0.2.17` — Changes the game's own slot background, not an overlay mark.
- `static Unmark(EntityId item) -> void` — Removes your mod's mark from the item's slots (see `Inventory.Mark`).

## Ui.Menus — Entries in the game's own menus (Forge: adding buttons in ScreenEvent.Init): `Ui.Menus.Add`.
- `static Add(MenuLocation where, UiText text, Action onClick, int order = 0) -> MenuEntry?` — Adds an entry to the main menu or the pause menu.
- `static AddToBoth(UiText text, Action onClick, int order = 0) -> (MenuEntry? Main, MenuEntry? Pause)` — Adds the same entry to the main menu and the pause menu.
- `static Available { get; } -> bool` — The game-menu entries work on this build (features ui.main_menu / ui.system_menu).
- `static KilnEntryVisible { set; }` — Kiln's own "Mods" entry (both menus; opens the Kiln menu).

## Ui.Screens — The game's screens (client): `Ui.Screens.Current`, `Ui.Screens.Changed`.
- `static Available { get; } -> bool` — The game-UI integration runs on this build (feature ui.screens).
- `static Changed -> Action<GameScreen, GameScreen>?` — (previous, current) on the game's UI thread right after the UI frame in which the screen changed, in the main menu too.
- `static Current { get; } -> GameScreen` — The screen kiln.ui reads from the game's UI (any thread).
- `static UiTick -> Action<GameScreen>?` — Every game UI frame on the game's UI thread (menus included).

## Ui.Themes `0.2.8` — Themes for mods' own windows, and the ones mods offer the player (docs/kiln/ui.md "Looks and themes").
- `static Define(string name, UiThemeSpec spec) -> UiTheme` — Defines (or, for a name this mod defined before, changes in place) a theme: the base look's palette with the spec's...
- `static Offered { get; } -> IReadOnlyList<UiTheme>` — The themes mods offer to the player now (Kiln's Look setting lists them).
- `static Player { get; } -> UiPlayerLook` — The player's look setting (kiln.json `ui`).

## Ui.Tooltip `0.2.12` — Lines and stat numbers inside the game's own item detail view, on this client.
- `static AddLines(ItemId item, UiTooltipLinesProvider provider, TooltipPlace place = TooltipPlace.End) -> UiValueRegistration` — Adds lines for `item` (default: every item) to the game's item detail view, at `place`, and to Kiln's "Item details"...
- `static AddLines(UiTooltipLinesProvider provider, TooltipPlace place = TooltipPlace.End) -> UiValueRegistration` — Adds lines for every item.
- `static AddValues(ItemId item, UiTooltipValuesProvider provider) -> UiValueRegistration` — Multiplies the stat numbers the game's item detail view draws for `item` (default: every item) by the provider's...
- `static AddValues(UiTooltipValuesProvider provider) -> UiValueRegistration` — Multiplies the stat numbers of every item.
- `static InGame { get; } -> bool` — True while lines are drawn into the game's item detail view (false: they show in Kiln's "Item details" window only...
- `const LinesCapability = "ui.tooltip.lines" -> string` — The row of drawing lines into the game's item detail view.
- `const ValuesCapability = "ui.tooltip.values" -> string` — The row of `Tooltip.AddValues`.

## Ui.Values `0.2.3` — Values in the game's own UI: replace what the game draws for an item's detail number and bar, a slot's bar, the held item's indicator and the local player's HUD pairs.
- `static CloseTooltipDetails() -> void` — Closes the details window.
- `const DetailCapability = "ui.values.detail" -> string` — The capability rows.
- `static GemForgeCandidates() -> GemForgeCandidatesResult` `0.2.5` — Copies the latest completed GEMS grid snapshot.
- `const GemForgeCandidatesCapability = "ui.gemforge.inspect" -> string` `0.2.5` — The read-only Gem Forge snapshot capability.
- `static HeldBar(UiBarProvider provider) -> UiValueRegistration` — Replaces the held item's indicator pair (raw fuel units; Max above 0).
- `const HeldCapability = "ui.values.held" -> string` — The capability rows.
- `static Hud(HudValue vital, UiBarProvider provider) -> UiValueRegistration` — Replaces one of the local player's HUD pairs (Current/Max in the vital's units; Max above 0).
- `const HudCapability = "ui.values.hud" -> string` — The capability rows.
- `static ItemBar(ItemId item, UiBarProvider provider) -> UiValueRegistration` — Replaces the number and bar of `item`'s detail view (`ItemId` 0: every item).
- `static ItemDetail(EntityId entity, ItemId item = default(ItemId), int? level = null, ItemRarity? rarity = null) -> UiItemDetailResult` `0.2.14` — Starts capture on first use and reads a completed panel for this CLIENT presentation entity (for example...
- `static ItemDetail(ItemId item, int? level = null, ItemRarity? rarity = null) -> UiItemDetailResult` `0.2.14` — Reads the most recently inspected matching variant in this client session, optionally constrained by level and rarity.
- `const ItemDetailCapability = "ui.item_detail" -> string` `0.2.14` — Passive capture of the game's item-detail text and computed numbers, not on-demand computation or drawing.
- `static OpenTooltipDetails() -> UiTooltipOpenResult` — Opens the details window on the last inspected item's lines (a frozen snapshot, refreshed only by its Refresh button).
- `static SlotBar(ItemId item, UiBarProvider provider) -> UiValueRegistration` — Replaces the bar on `item`'s inventory slots (0: every item).
- `const SlotCapability = "ui.values.slot" -> string` — The capability rows.
- `static Slots() -> VisibleSlotsResult` — The slots of the latest completed UI frame (a copy).
- `const SlotsCapability = "ui.slots.inspect" -> string` — The capability row of `Values.Slots` and `Values.SubscribeSlots`.
- `static SubscribeGemForgeCandidates(Action<GemForgeCandidatesResult> onFrame) -> UiValueRegistration` `0.2.5` — Calls onFrame after each UI frame on the client's main thread, including unavailable frames.
- `static SubscribeSlots(Action<VisibleSlotsResult> onFrame) -> UiValueRegistration` — Calls `onFrame` once per completed UI frame, on the game client's main thread right after the frame.
- `const TooltipCapability = "ui.values.tooltip_lines" -> string` — The capability row of the tooltip lines and the details window.
- `static TooltipLines(ItemId item, UiTooltipProvider provider) -> UiValueRegistration` — Adds lines for `item` (0: every item) to Kiln's "Item details" window.

## Ui.World `0.2.13` — The game's world as this player's client draws it: outlines on entities with the game's own highlight (`World.Outline`).
- `static ClearOutlines() -> void` — Takes every outline of your mod away (their handles end with `OutlineReason.Removed`).
- `static DefaultOutlineColor { get; } -> Color` — The colour of an outline whose options name none: gold, (255, 196, 64).
- `const MeshSilhouetteCapability = "ui.world_outline.mesh" -> string` `0.2.41` — The capability row of `SilhouetteShape.Mesh` silhouettes (and of `SilhouetteShape.Auto`'s model shape): a sigdb...
- `static MeshSilhouettesAvailable { get; } -> bool` `0.2.41` — Kiln draws through-walls silhouettes in the model's shape in this process: the row `World.MeshSilhouetteCapability`...
- `static Outline(EntityId entity, OutlineOptions? options = null) -> WorldOutline` — Outlines `entity`'s model with the game's own highlight, in this player's game, until you dispose the handle, your...
- `const OutlineCapability = "ui.world_outline" -> string` — The capability row of `World.Outline`: a sigdb feature of the game client (kiln.render's palette hooks); kiln.render...
- `static OutlinesAvailable { get; } -> bool` — Outlines work in this process: the row `World.OutlineCapability` is on and kiln.render has its outline functions (v2).
- `static ThroughWallsAvailable { get; } -> bool` `0.2.14` — Kiln draws through-walls silhouettes in this process: the row `World.ThroughWallsCapability` is on.
- `const ThroughWallsCapability = "ui.world_outline.through_walls" -> string` `0.2.14` — The capability row of `OutlineOptions.ThroughWalls`: `World.OutlineCapability` on, kiln.render v3 (the entity's...

## UiBarEdit `0.2.3` — What a provider changes; a null field keeps the value.
- `UiBarEdit(float? Fraction = null, uint? Current = null, uint? Max = null, UiLabelEdit? Label = null)`
- `Current { get; init; } -> uint?` — The current number; null keeps it.
- `Fraction { get; init; } -> float?` — The bar's fill, 0 to 1; null keeps it.
- `Label { get; init; } -> UiLabelEdit?` — What to do with the label (detail bars only); null keeps it.
- `Max { get; init; } -> uint?` — The maximum number; null keeps it.
- `static readonly None -> UiBarEdit` — Changes nothing.

## UiBarProvider `0.2.3` — A value provider.
- `Invoke(in UiValueContext context, in UiItemView item, UiBarValue accumulated) -> UiProviderDecision`

## UiBarValue `0.2.3` — A value as the game would draw it after the earlier providers.
- `UiBarValue(float Fraction, uint Current, uint Max, UiText? LabelOverride)`
- `Current { get; init; } -> uint` — The current number, in the units of the kind (`UiValueKind`).
- `Fraction { get; init; } -> float` — How full the bar is, 0 to 1.
- `LabelOverride { get; init; } -> UiText?` — The label.
- `Max { get; init; } -> uint` — The maximum number, in the units of the kind.

## UiCharacterPreview `0.2.35` — A disposable local-character preview for Kiln UI/render callbacks, bound to the current client session and local player.
- `Detail { get; } -> string` — A non-null diagnostic; empty when nothing is wrong.
- `Dispose() -> void` — Ends the handle immediately; backend resources retire only when their last use completes.
- `Frame { get; } -> ulong` — The last completed backend frame; 0 before a frame exists.
- `Height { get; } -> int` — The latest requested height in pixels, 1..4096.
- `Reason { get; } -> uint` — Native reason code (0 none, 1 no backend, 2 released, 3 binding changed, 4 owner revoked, 5 backend failed).
- `Resize(int width, int height) -> void` — Queues a size (each dimension 1..4096).
- `Session { get; } -> ulong` — The client session this preview was created in; never rebinds.
- `State { get; } -> UiCharacterPreviewState` — The current state, also after disposal.
- `Width { get; } -> int` — The latest requested width in pixels, 1..4096.

## UiCharacterPreviewState `0.2.35` — A character preview's state.
enum: Waiting, Ready, Ended, Failed, Unavailable

## UiChildFlags — Flags of `UiDraw.BeginChild`.
enum: None, Border, Padding, AutoHeight, FrameStyle, NavFlattened

## UiColorSlot — A colour of the current look (`UiDraw.PushColor`).
enum: Text, TextDisabled, WindowBg, ChildBg, Border, FrameBg, FrameBgHovered, FrameBgActive, Button, ButtonHovered, ButtonActive, Header, HeaderHovered, HeaderActive, Separator, ScrollbarBg, ScrollbarGrab, NavCursor, CheckMark, SliderGrab, TitleBg `0.2.8`, TitleBgActive `0.2.8`, PopupBg `0.2.8`, Tab `0.2.8`, TabHovered `0.2.8`, TabSelected `0.2.8`, TableHeaderBg `0.2.8`, TextSelectedBg `0.2.8`

## UiCursor — Where the next widget goes (`UiDraw.Cursor`).
- `UiCursor()`
- `UiCursor(float X, float Y, float ScreenX, float ScreenY, float AvailWidth, float AvailHeight, float WindowX, float WindowY, float WindowWidth, float WindowHeight, float FontSize, float LineHeight, float ScrollY, float ScrollMaxY)`
- `AvailHeight { get; init; } -> float` — The height left in the current window or child region, from the cursor.
- `AvailWidth { get; init; } -> float` — The width left in the current window or child region, from the cursor.
- `FontSize { get; init; } -> float` — The current font size in pixels, the UI scale applied.
- `LineHeight { get; init; } -> float` — The height of one text line plus the item spacing, in pixels.
- `ScreenX { get; init; } -> float` — The same position's x in screen pixels.
- `ScreenY { get; init; } -> float` — The same position's y in screen pixels.
- `ScrollMaxY { get; init; } -> float` — The largest vertical scroll position.
- `ScrollY { get; init; } -> float` — The vertical scroll position.
- `WindowHeight { get; init; } -> float` — The current window's (or child region's) height in pixels.
- `WindowWidth { get; init; } -> float` — The current window's (or child region's) width in pixels.
- `WindowX { get; init; } -> float` — The current window's (or child region's) left edge in screen pixels.
- `WindowY { get; init; } -> float` — The current window's (or child region's) top edge in screen pixels.
- `X { get; init; } -> float` — Where the next widget goes, x, window-local (scrolling included).
- `Y { get; init; } -> float` — Where the next widget goes, y, window-local (scrolling included).

## UiDockChange `0.2.23` — A window's dock changed (`UiWindow.DockChanged`).
- `ByPlayer { get; } -> bool` — The player did it: dragged it away with Shift held (undocked), or dropped it beside its old target (docked again).
- `DockedTo { get; } -> UiWindowHandle?` — The window it is docked to now; null: it is no longer docked.
- `Offset { get; } -> float` — The offset along the shared edge, pixels at UI scale 1 (for an undock: the one it had).
- `Side { get; } -> DockSide` — The side of the dock (for an undock: the side it had).

## UiDraw — Immediate-mode drawing inside a Kiln window or a frame handler (a small wrapper over Dear ImGui).
- `BeginChild(string id, float width = 0, float height = 0) -> bool` — A scrolling region (call `UiDraw.EndChild` always).
- `BeginChild(string id, float width, float height, UiChildFlags flags, UiWindowFlags windowFlags = UiWindowFlags.None) -> bool` — A child region (call `UiDraw.EndChild` always).
- `BeginControlledTab(string label, bool select) -> bool` `0.2.17` — A tab of a tab bar (`UiDraw.BeginTabBar`) that code can select: with `select` it becomes the selected tab (from this...
- `BeginTab(string label) -> bool` — A tab of the tab bar; true while it is the selected one (then draw its contents and call `UiDraw.EndTab`).
- `BeginTabBar(string id) -> bool` — Starts a tab bar; true when it is shown (then add tabs with `UiDraw.BeginTab` and end it with `UiDraw.EndTabBar`).
- `BeginTable(string id, params string[] columns) -> bool` — A table; returns false when hidden (then skip the rows).
- `Button(string label, float width = 0, float height = 0) -> bool` — A button; true on the frame it is clicked.
- `ButtonHeld(UiMouseButton button = UiMouseButton.Left) -> bool` `0.2.13` — `button` is held down now (pressed in an earlier frame or this one, not yet released), wherever the pointer is.
- `Capturing { get; } -> bool` — Kiln captures mouse and keyboard right now.
- `CharacterPreview(UiCharacterPreview preview, float width = 0, float height = 0) -> void` `0.2.35` — Draws a character preview through its kiln.ui image, or nothing before a frame exists.
- `Checkbox(string label, ref bool value) -> bool` — A check box; true on the frame `value` was toggled.
- `CloseScreen() -> void` — Closes the `UiScreen` being drawn (inside its draw callback).
- `CollapsingHeader(string label, bool defaultOpen = false) -> bool` — A header that folds what follows it; true while it is open.
- `Combo(string label, ref int index, IReadOnlyList<string> items) -> bool` — A drop-down list; true when `index` changed.
- `CurrentScreen { get; } -> UiScreen?` — The `UiScreen` being drawn, if any.
- `Cursor { get; } -> UiCursor` — Where the next widget goes and the space left.
- `DefaultFocus() -> void` — The widget drawn last gets the gamepad / keyboard focus when its window appears.
- `DeltaSeconds { get; } -> float` — Seconds since the previous overlay frame.
- `DragSource(string kind, string payload, string? preview = null) -> bool` `0.2.13` — Makes the widget drawn last a drag source (Dear ImGui's drag and drop): press it and move, and while the button is...
- `DrawRect(UiLayer layer, float x0, float y0, float x1, float y1, Color color, float rounding = 0, float thickness = 0) -> void` — A rectangle on `layer` (screen pixels).
- `DrawRect(float x0, float y0, float x1, float y1, Color color, float rounding = 0, bool filled = true) -> void` — A rectangle between two corners in screen pixels, over everything: filled, or only its outline.
- `DrawText(UiLayer layer, float x, float y, string text, Color color, float size = 0, float wrap = 0) -> void` — Text on `layer` at (x, y) screen pixels; size 0 = the current font size; wrap > 0 wraps at that width.
- `DrawText(float x, float y, string text, Color? color = null, float size = 0) -> void` — Text at (`x`, `y`) screen pixels, over everything.
- `DropTarget(string kind) -> string?` `0.2.13` — Makes the widget drawn last a drop target for payloads of `kind` (Dear ImGui's drag and drop): the payload's text on...
- `EndChild() -> void` — Ends a child region begun with `BeginChild`; call it whether or not the region was shown.
- `EndTab() -> void` — Ends a tab that `UiDraw.BeginTab` returned true for.
- `EndTabBar() -> void` — Ends a tab bar that `UiDraw.BeginTabBar` returned true for.
- `EndTable() -> void` — Ends a table that `UiDraw.BeginTable` returned true for.
- `FocusKeyboardHere(int offset = 0) -> void` — The keyboard goes to the next widget (a text field: type into it at once).
- `Font(UiFont font) -> UiDraw.FontChoice` — Text drawn inside the scope uses `font` at the current size: `using (ui.Font(UiFont.GameBold)) ui.Text("MODS");`.
- `FontSize(float size) -> UiDraw.FontScope` — Text drawn inside the scope uses `size` pixels at UI scale 1 (the scale applies on top)...
- `FrameNumber { get; } -> ulong` — Overlay frames since start.
- `HasBlockWidgets { get; } -> bool` `0.2.17` — Whether this Kiln has the calls below (kiln.ui.blocks); without it they fall back to the plain ones and a tab or...
- `HasLayout { get; } -> bool` — This kiln.ui has the layout calls in this file (version 3).
- `Height { get; } -> float` — Screen height in pixels (`UiDraw.Width` is the width).
- `HeldMods { get; } -> KeyMods` — The modifier keys held now: Ctrl, Shift and Alt as Dear ImGui's io has them this frame (`KeyCtrl`, `KeyShift`...
- `Id(string id) -> UiDraw.IdScope` — Scopes widget ids (needed when the same label appears twice).
- `Image(UiImage image, float width = 0, float height = 0) -> void` — Draws an image (`Ui.LoadImage`, or an item's icon from `Ui.ItemImage`); 0 = its own size (scaled by `UiDraw.Scale`).
- `ImageButton(string id, UiImage image, float width = 0, float height = 0) -> bool` — An image as a button; true when clicked.
- `ImageButtonTrimmed(string id, UiImage image, float width, float height) -> bool` `0.2.8` — An image as a button, like `UiDraw.ImageButton`, showing only its art, fitted inside the image's box (see...
- `ImagePart(UiImage image, float width, float height, float u0, float v0, float u1, float v1) -> void` `0.2.8` — Draws part of an image (since 0.2.0-dev.29.16): the rectangle (`u0`, `v0`) to (`u1`, `v1`) in texture coordinates...
- `ImageTrimmed(UiImage image, float width, float height) -> void` `0.2.8` — Draws only an image's art (since 0.2.0-dev.29.16), otherwise like `UiDraw.Image`: the transparent margin around it...
- `InputMultiline(string label, ref string value, int maxBytes = 4096, float width = -1, float height = 0) -> bool` — A multi-line text field (at most `maxBytes` UTF-8 bytes).
- `InputText(string label, ref string value, int maxBytes = 256) -> bool` — A one-line text field editing `value` (at most `maxBytes` UTF-8 bytes).
- `ItemClicked(UiMouseButton button = UiMouseButton.Left) -> bool` — True on the frame `button` went down over the widget drawn last: `if (ui.Button("Item"))` answers a left click...
- `ItemHovered { get; } -> bool` — The mouse is over the widget drawn last.
- `ItemIcon(ItemId item, float size = 0) -> void` `0.2.7` — Draws the game's own icon of `item` (since 0.2.0-dev.29.15), `size` pixels square (0: 64 times `UiDraw.Scale`), as...
- `ItemIconAsShown(ItemId item, float size = 0) -> void` `0.2.34` — Draws the icon the game shows for `item` (since 0.2.0-dev.32.1): `UiDraw.ItemIcon` of `Items.ShownAs`.
- `ItemIconTrimmed(ItemId item, float size) -> void` `0.2.8` — Draws the game's own icon of `item` like `UiDraw.ItemIcon`, but only its art (since 0.2.0-dev.29.16): the game's...
- `ItemIconTrimmedAsShown(ItemId item, float size) -> void` `0.2.34` — `UiDraw.ItemIconTrimmed` of the item the game shows for `item` (`Items.ShownAs`; since 0.2.0-dev.32.1), as...
- `KeyPressed(UiKey key, bool repeat = false, bool claim = false) -> bool` — `key` went down this frame (only while Kiln has the input).
- `LastItem { get; } -> UiItem` — The rectangle and state of the widget drawn last.
- `LastItemState { get; } -> UiItemState` `0.2.17` — The edit state of the widget drawn last; `UiItemState.None` on a Kiln without kiln.ui.blocks.
- `Look(UiStyle style) -> UiDraw.LookScope` — Switches the look (the player's, the game's, Kiln's) for the windows begun inside the scope...
- `MeasureText(string text, float size = 0) -> (float Width, float Height)` — The size in pixels of `text` at `size` (0 = the current font size).
- `MeasureText(string text, float size, float wrap) -> (float Width, float Height)` — The size of `text` in the current font (size 0 = current size), wrapped at `wrap` when > 0.
- `MenuOpen { get; } -> bool` — The Kiln menu is open (input belongs to Kiln).
- `ModFont(UiFontFile font) -> UiDraw.FontChoice` `0.2.8` — Text drawn inside the scope uses a mod's font at the current size.
- `NextColumn() -> bool` — Moves to the next cell of the row; false when that column is not visible.
- `NextItemWidth(float width) -> void` — The width of the next widget (pixels; negative = the rest of the line minus that much).
- `NextRow() -> void` — Starts a new table row (after `UiDraw.BeginTable`).
- `Palette { get; } -> UiPalette` `0.2.8` — The colours of the look in use here (the player's outside any `UiDraw.Look`): draw your own shapes and text to match it.
- `Pointer { get; } -> Vector2?` `0.2.13` — The pointer (the mouse cursor) now, in the overlay's pixels: the space `UiDraw.DrawRect`, `UiDraw.DrawText`...
- `Progress(float fraction, string? overlay = null, float width = -1, float height = 0) -> void` — A progress bar for `fraction` (0 to 1, clamped) with optional text over it.
- `PushColor(UiColorSlot slot, Color color) -> UiDraw.PopScope` — A colour of the current look until the scope ends: `using (ui.PushColor(UiColorSlot.Text, gold)) ...`.
- `PushVar(UiStyleVar var, float x, float y = 0) -> UiDraw.PopScope` — A spacing or rounding of the current look until the scope ends (y is ignored for one-value vars).
- `Row(params string[] cells) -> void` — Starts a row and fills its cells with `cells` as text.
- `SameLine(float offset = 0, float spacing = -1) -> void` — Puts the next widget on the same line.
- `Scale { get; } -> float` — UI scale: pixels per unit of the look in effect here; multiply your own pixel sizes by it.
- `ScrollHere(float ratio = 0.5) -> void` — Scrolls the current window so the cursor sits at `ratio` (0 top, 0.5 middle, 1 bottom).
- `Selectable(string label, bool selected = false) -> bool` — A selectable row that fills the line's width; true on the frame it is clicked.
- `Selectable(string label, bool selected, float width, float height = 0, UiSelectableFlags flags = UiSelectableFlags.None) -> bool` — A selectable row of a size (0 = the rest of the line / one text line).
- `Separator() -> void` — A horizontal line.
- `Separator(string text) -> void` — A horizontal line with `text` in it.
- `SetCursor(float x, float y) -> void` — Moves the next widget to (x, y), window-local like `UiCursor.X`.
- `SetNextItemOpen(bool open) -> void` `0.2.17` — Opens or closes the next `UiDraw.TreeNode` this frame, whatever the player did before.
- `Slider(string label, ref float value, float min, float max) -> bool` — A slider for a float between `min` and `max`; true on the frame `value` changed.
- `Slider(string label, ref int value, int min, int max) -> bool` — A slider for an integer between `min` and `max`; true on the frame `value` changed.
- `SmallButton(string label) -> bool` — A small button (no frame padding, fits a line of text); true on the frame it is clicked.
- `Space(float width, float height) -> void` — Empty space.
- `Spacing() -> void` — A small vertical gap.
- `Text(Color color, string text) -> void` — A line of text in `color`.
- `Text(string text) -> void` — A line of text.
- `TextDisabled(string text) -> void` — A line of text in the look's disabled (greyed) colour.
- `TextField(string label, ref string value, int maxBytes, UiTextFieldFlags flags = UiTextFieldFlags.None, float width = 0, float height = 0) -> bool` `0.2.17` — A text field editing `value` (at most `maxBytes` UTF-8 bytes, 2..65536), with `flags` and a size in pixels (0: the...
- `TextWrapped(string text) -> void` — Text that wraps at the right edge of the window.
- `Theme(UiTheme theme) -> UiDraw.LookScope` `0.2.8` — Switches to a mod's theme for the windows begun (and the text drawn) inside the scope...
- `Tooltip(string text) -> void` — Shows `text` as a tooltip while the previous widget is hovered.
- `TreeNode(string label) -> bool` — A tree node; call `UiDraw.TreePop` when it returns true.
- `TreePop() -> void` — Ends a `UiDraw.TreeNode` that returned true.
- `Width { get; } -> float` — Screen size in pixels.
- `WindowMovedByUser { get; } -> bool` `0.2.23` — The player holds the current window to drag it this frame (also while the pointer stays still), as Dear ImGui has...
- `WindowRect { get; } -> (float X, float Y, float Width, float Height)` — Position and size of the current window in pixels.
- `WindowResizedByUser { get; } -> bool` `0.2.23` — The player holds one of the current window's resize grips or borders this frame.
