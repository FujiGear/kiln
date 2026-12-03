# kiln.ui's offline render harness

Runs Kiln's real UI drawing code on a headless Dear ImGui context and writes PNGs, with no game, GPU or Wine: the looks
and fonts (`style.cpp`), kiln.ui.theme (`theme.cpp`: tokens, `push_look`, styled text, nine-slice), the game's UI art
and sounds (`game_art.cpp`), the one UI scale (`ui_scale.cpp`, fed a game canvas each frame) and kiln.render's styled
text (`render.cpp`). A small software rasteriser (`raster.h`) turns ImGui's draw data into pixels over a painted, dimmed
stand-in for the game's picture. Later lanes add their scenes here and compare them with the design's plates
(`/mnt/Dongus/kiln-wave/dev32/out/kiln-ui-mock/renders`, private).

```sh
native/services/ui/tests/render_harness/run.sh                      # every scene at 1920x1080
native/services/ui/tests/render_harness/run.sh --size 3440x1440 --size 3840x2160 --scene window
native/services/ui/tests/render_harness/run.sh --check              # what the pictures rely on (exit 1 otherwise)
native/services/ui/tests/render_harness/run.sh --no-game            # the placeholders even when the game is installed
native/services/ui/tests/render_harness/run.sh --text-scale 1.4 --player-scale 1.25 --game-ui-scale 0.8
```

Output: `$KILN_OUT/ui-harness/<scene>-<W>x<H>[-placeholders].png` (`KILN_OUT` default `native/build`). Needs g++; zlib's
header, when there, compresses the PNGs; python3 for the game data. `tests/run.sh` runs `--check --no-game`.

Scenes (`harness.cpp`, `kScenes`): `window` (a plain ImGui window under `push_look`, and the same window under a mod's
`push_tokens`), `type` (the `KILN_TEXT_STYLE_UI_*` type scale, the four faces, the text-scale steps), `panel` (the
ornamented frame, panel body and pattern by nine-slice; primary, secondary and destructive buttons with and without the
hover glow and at two widths; toggles, slider knob, scroll rail; one frame at three sizes), `masks` (the game's white
masks tinted with the colour tokens), `components` (plate 13: every kiln.ui.widgets control in its six states, drawn
through the service table with `kui::widgets_specimen` for the hover / pressed / focused / open states;
`scene_components.h`; compare with the plate at its own size: `run.sh --scene components --size 2400x2520
--game-ui-scale 1.25`, one pixel per unit), `hints` (key hints for the keyboard and the three pad families); kiln.ui.chrome's (`scenes_chrome.inl`): `flame-altars`
(plate 09: a mod window in the game look's frame and title row), `notices` (plate 10: the HUD line, the server notice and
the four toasts, frozen), `mod-window` (an existing mod's plain ImGui window in the player's game look, a window without a
title row, a wrapped toast, a HUD line at the right). Add one by writing a `scene_*` function and listing it. `--check` also runs kiln.ui.widgets' checks (`widgets_check` in
`scene_components.h`: what a mod leaves open or unused, the drop-down's placement, a 300-widget page's cost).

Game data: when `KILN_GAME` names a copy of the game folder (there is no installed-game default), `game_ui_data.py` reads what kiln.ui would read at run time with `tools/kfc` (the
UI configuration `keen::FbUiBundle`, the reflection of its types, the texture resources and pixel blobs of the art the
harness asks for, the UI font resource and its fonts) into `$KILN_OUT/ui-harness/game/`, outside the tree; never commit
it. `fake_game.h` serves it through fake kiln.types / kiln.assets (`texture_rgba` decodes as kiln.assets does) /
kiln.audio and the sigdb constants of the game's canvas. Without the game, `placeholders.h` makes a synthetic
configuration with the same field paths, neutral grey procedural art with game-like nine-slice borders, and the system's
serif faces as the "game" fonts, so CI renders and checks the same scenes.

Limits: CPU rasterised (bilinear, straight alpha, no sRGB-linear blending), so close to the GPU result, not equal; the
backdrop is a stand-in (the backdrop lane's blur is not run); no input beyond what a scene sets.
