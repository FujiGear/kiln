# The game's key-hint bar and compass: mod entries and marks (since 0.2.0-dev.32.13)

Kiln.Ui, client only (namespace `Kiln`). `Ui.GameHints` puts a mod's entries in the game's own key-hint bar, the row of key
caps and controller glyphs at the bottom of the game's menu screens. `Ui.GameCompass` draws a mod's marks on the game's own
compass at the top of the play HUD. Kiln's own compass strip (Markers, `docs/kiln/services/markers.md`) is a separate thing.

Built after Greeneye's MIT mods by GreeneyeDS (Greeneye0): [Quick Deposit](https://github.com/Greeneye0/enshrouded-quick-deposit)
(`src/hints.cpp`: its entries in the bar), [The Worst Map Mod](https://github.com/Greeneye0/worst-map-mod-enshrouded)
(`src/game_hints.h`: the binding record's layout and its key and button numbers) and
[Find](https://github.com/Greeneye0/find-enshrouded) (`src/find.cpp` and `src/ui.cpp`: the compass's place, scale and star).
Their findings are carried into Kiln's sigdb per game build; Kiln's code is its own. See [CREDITS.md](../../../CREDITS.md)
and their [MIT licence](../../../licenses/GreeneyeGameHud-LICENSE.txt), included in the release's `THIRD-PARTY-NOTICES.txt`.

| Layer | Where |
|---|---|
| Managed | `managed/services/Kiln.Ui/GameHud.cs` (`Ui.GameHints`, `Ui.GameCompass`, `GameHint`, `GameCompassMark`, `GameCompassGlyph`, `GameCompassPlace`, `GameHudResult`) |
| Native | kiln-core's `kiln.ui.gamehud` v1 (`native/core/abi/services/kiln_ui_gamehud.h`, `native/core/src/services/ui_native_gamehud.cpp`, rules in `ui_gamehud_core.h`). Internal: mods use Kiln.Ui |
| sigdb | `sigdb/symbols/client.d/ui-game-hud.json`: features `ui.game_hints` and `ui.game_compass` |
| Tests | `native/core/tests/test-ui-gamehud.sh` (`ui_gamehud_test.cpp`); `managed/tests/Kiln.Ui.Tests/GameHudTests.cs` |
| Capability | `ui.game_hints`, `ui.game_compass` |

```csharp
// an entry on the inventory and chest screens, following the player's binding of "mymod.stack"
var stack = KeyBindings.Register("mymod.stack", "G", StackAll, "Stack into chest");
if (Ui.GameHints.Available)
{
    var r = Ui.GameHints.Set("stack", new GameHint(UiText.Of(("en-us", "Stack all"), ("de-de", "Alles stapeln")))
    {
        Binding = stack,                                   // the keyboard key, as the player binds it
        Pad = KeyChord.Parse("Pad:LB+X"),                  // what a controller shows
        Screens = [HudScreen.StorageChest],                // only with a chest open
        When = s => s.Target != EntityId.None,             // and only while the game names the chest
    });
    if (!r.Ok) Log.Info(r.Reason);
}
Ui.GameHints.Remove("stack");

// a star on the game's compass
if (Ui.GameCompass.Available)
    Ui.GameCompass.Set("home", new GameCompassMark(homePosition) { Label = "Home", MaxDistance = 2000 });
```

## Entries in the key-hint bar (`ui.game_hints`)

- An entry is a label (literal text, or one per game language with `UiText.Of`; 1..128 UTF-8 bytes) and a glyph: `Key` for the
  keyboard and mouse (a key with Ctrl, Shift or Alt, or the middle or a side mouse button), `Pad` for a controller ("Pad:A",
  "Pad:LB+X", at most three held buttons), or `Binding`, a `KeyBinding` whose key the entry follows as the player rebinds it.
- The game draws the entry like its own: the key cap or the controller glyph from a binding record, the half for the device the
  game is using. Kiln shows an entry only when it has a glyph for the device the player used last (`UiWidgets.Input.Device`):
  a `Key`-only entry is left out while a controller is in use, a `Pad`-only one while the keyboard is.
- Context: `Screens` (the game's `HudScreen`s; none: every screen with a bar) and `When`, a condition run as your mod on the
  game's UI thread once a UI frame while the screen matches. A `When` that throws takes the entry off (kiln.log says why).
- Each UI frame Kiln picks the entries that match, ordered by `Order` and then the order they were set, at most
  `Ui.GameHints.MaxShown` (8) from every mod together, and hands them to kiln-core. They show from the next frame, before the
  game's own entries, in the screen's main bar: where a screen draws two bars in a frame (the inventory's own and an item
  card's), the one with more game entries. A bar holds at most 24 entries in all; the game's come first.
- Entries are kept by id per mod; `Set` replaces, `Remove` and `Clear` take them away, unloading the mod takes them all.
- The entry only shows a key. Act on the key yourself, with a `KeyBinding` (the game does nothing for Kiln's entries). Clicking
  an entry with the mouse is not wired to anything Kiln knows of (below).
- Refusals: `Set` answers `GameHudResult` (`Ok`, `Reason`). Not kept: entries cannot show here (`Ui.GameHints.UnavailableReason`),
  a label that is empty, over 128 bytes or holds a NUL in a language, no key, no button and no binding, a controller chord as
  `Key` or a key as `Pad`. A key the game has no key cap for shows without one; the wheel never shows.

How kiln-core does it (`ui_native_gamehud.cpp`): three mid-function links in the game's hint drawing. At the bar's draw
(`ui/ActionHints`) it points the call at a copy of the bar with Kiln's entries first, each a copy of a shown game entry with
Kiln's label (the text view and its flag, `ui/hint.text`, `ui/hint.text_flag`). At one entry's draw (`ui/ActionHint`) it notes
the entry. After that draw has copied the action's binding record onto its stack (`ui/ActionHintCopied`, `rbp + ui/hint.copy`),
it writes Kiln's binding into that copy for one of Kiln's entries. The game's bar, its entries and its binding table are read and
never written (Greeneye's mods swap the global record for the draw; Kiln writes only the draw's own copy). The record's inner
layout (`ui/hintkey.*`, `ui/hintmouse.*`, `ui/hintpad.*`) is Greeneye's reading, kept in sigdb as fixed values that the link's
guards check against the record's captured size.

## Marks on the game's compass (`ui.game_compass`)

- A mark is a world position with a `Color`, a `Glyph` (`Star`: the game's star art `icons.genericIcons.star5`, a drawn star
  while it loads; `Diamond`; `Dot`) or an `Image` of your own, a `Size` in UI units (8..96, default 24) and an optional
  `MaxDistance`. Kept by id per mod (at most 256), as entries are.
- Kiln draws each mark at its bearing from the camera's pivot (the character in third person) relative to the view's heading,
  on the play HUD only (`RenderFrameEvent.PlayHud`: never over the game's menus), where the bearing is within the compass's
  ends. `Ui.GameCompass.TryPlace(frame, position, out place)` gives the same place (screen pixels, the relative bearing, pixels
  per UI unit) for a mark you draw yourself in your `RenderFrameEvent` handler.
- The compass's layout is Find's measurement of the game's HUD compass, kept in sigdb (`ui/compass.y`: icons 44 UI units from
  the top at the screen's centre; `ui/compass.quarter`: 314 UI units per quarter turn; `ui/compass.half_span_mrad`: 1.36 rad
  either side). The feature needs the game's compass function (`rules/client.HudCompass`) on the build, as a guard that the
  game has it. A UI unit is a pixel of a 1920x1080 screen: Kiln scales by the game's own pixels per unit where it reads it
  (`UiGameLook.Scale`), else by min(width / 1920, height / 1080).
- `Available` also needs Kiln's drawing (kiln.render) and the camera (`render.camera`).

## Builds

| Client | `ui.game_hints` | `ui.game_compass` |
|---|---|---|
| 26430625 | off: the entry's text flag is tested in a vector shift there, so `@ui/ActionHint.text` has no capture | on |
| 27054636, 27063612 | on | on |

A build where a name does not resolve keeps that feature off with the reason in kiln.log and the capability row.

## Not checked in a game

Neither feature has been seen in a running game. Read from the game's code and Greeneye's mods only:

- the entry shows the game's look with Kiln's label and glyph, on the inventory, chest and crafting screens;
- which bar is the "main" one on each screen (Kiln's rule: the most game entries in the last 250 ms);
- whether the play HUD itself draws a hint bar (for "looking at a chest" without a screen open), and what a mouse click on one
  of Kiln's entries does (it carries a copy of a game entry's action);
- the compass marks' place and scale at other UI scales and aspect ratios, and with the game's compass hidden by a setting.

Since 0.2.0-dev.32.13.
