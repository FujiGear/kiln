# kiln.screen / ScreenEffects: full-screen effects

Colour grading, a tint, a vignette, fades and flashes, drawn over each frame the game presents. Forge: post chains (`PostChain`). Blocks:
[modding/screen-effects.md](../modding/screen-effects.md). Since 0.2.0-dev.32.2 also **the backdrop**: the world behind Kiln's menu and
windows, blurred and dimmed like behind the game's own menus ([The backdrop](#the-backdrop-since-020-dev322)).

| Layer | Where |
|---|---|
| C table | `native/core/abi/services/kiln_screen.h` (`kiln.screen` v1) |
| Native | `native/services/screen/` → `kiln/services/kiln-screen.dll`. Client only |
| Shaders | `native/services/screen/shaders/screen.hlsl` and `backdrop.hlsl`, compiled to `shaders/build/*.spv` by `shaders/build.sh` (local `glslc`); the `.spv` are committed and embedded, so building Kiln needs no shader compiler |
| Hook | kiln.ui's pre-overlay callback (`kiln_ui.h`: `subscribe_pre_overlay`, `set_pre_overlay_demand`, `add_swapchain_usage`) |
| Managed | `managed/services/Kiln.Vfx/` (`ScreenEffects`, `ScreenEffect`, `ScreenColor`, `ScreenVignette`, `ScreenHandle`); the block is `ScreenEffectBlock` in Kiln.Blocks |
| Network | Kiln channel `kiln:screen` v1, `required: false` |
| Tests | `native/services/screen/tests/run.sh` (the effect list, the backdrop's requests), `tests/test_gpu.py` (the pass and the backdrop on a GPU), `mods/tests/screen-test` (blocks, programs, relay) |

## C#
```csharp
var h = ScreenEffects.Play(new ScreenEffect { Fill = "#000000", FadeIn = 1.5f });                 // fade to black, until stopped
ScreenEffects.Stop(h);                                                                            // fades out by its FadeOut; Stop(h, immediate: true)
ScreenEffects.Play(new ScreenEffect { Fill = "#ffffff", Seconds = 0, FadeOut = 0.4f });          // a flash
var cold = ScreenEffects.Play(new ScreenEffect { Temperature = -0.6f, Saturation = 0.7f, Vignette = 0.5f });
ScreenEffects.SetStrength(cold, 0.3f);                                                            // follow a value while it plays
ScreenEffects.PlayFor(player, effect);                                                            // server: that player's client
ScreenEffects.PlayNear(position, 20, effect);                                                     // server: players within 20 m
```
| Field | Range, default | What |
|---|---|---|
| `Exposure` | -8..8 stops, 0 | 1 is twice as bright |
| `Temperature` | -1..1, 0 | cold to warm, brightness kept |
| `Contrast` | 0.05..4, 1 | around mid grey |
| `Saturation` | 0..4, 1 | 0 is grey |
| `Gamma` | 0.1..5, 1 | above 1 lifts the mid tones |
| `Tint` | `"#rrggbb"` or `new ScreenColor(c, amount)` | multiplies the picture |
| `Vignette` | amount, or `{ Amount, Color, Radius, Softness }` | darker or coloured edges; radius 0 centre .. 1 corners |
| `Fill` | as `Tint` | the whole picture goes to this colour: fades, flashes |
| `Strength` | 0..1, 1 | how much of the whole effect shows |
| `FadeIn`, `Seconds`, `FadeOut` | 0..60, 0..3600 or left out, 0..60 | `Seconds` left out: until stopped |
| `Order` | int, 0 | several playing: lower first, then the older first |

The picture is decoded to linear light (Rec.709), graded in that order, and encoded back, whatever the swapchain holds: 8-bit sRGB, 10-bit HDR10
(PQ, white at 203 cd/m²) or scRGB. A value out of range throws `ArgumentException` naming the field. Up to 8 effects play at once; one more is
refused (`ScreenHandle.None`, one log line).

- **Client:** any thread. Effects of a mod stop when it unloads.
- **Server** (a dedicated server, or a hosting client's server-world tick thread): the effect goes over `kiln:screen` to Kiln clients, the whole effect in
  each message, so a client needs Kiln and not the mod. A hosting client plays its own player's, once. A joiner doesn't see what started before; a client stops
  what a server started when it leaves that server. Vanilla clients see nothing.
- **Blocks:** a status's screen effect plays on its player while it is applied, and an effect's on its target (or the players near the place): the
  program calls `kiln.Signal`, and the server relays. See [modding/screen-effects.md](../modding/screen-effects.md).

## How it draws
At each present of the game window, while an effect plays: copy the swapchain image, run one full-screen triangle over the copy with every playing
effect in one loop, write the result back into the image, and chain the work into the present by a semaphore. kiln.ui's overlay draws after it.
This is after the game's UI is in the image, so **it covers the game's UI** (HUD, menus). Passes inside the game's frame, under its UI, are later
work under the same API.

## Safety
- A present never waits for this. The pipeline, the copy and the rest are built on a thread of their own; until they exist the frames are the game's.
  A frame whose image the GPU is still using from Kiln's last pass is left alone after at most 2 ms.
- Any failure (a pipeline or memory that can't be made, a lost device, a submit that fails, 600 frames in a row with the GPU not done, a swapchain format
  it can't read) turns it off with one line, `screen: off, the game carries on: <why>`, and the frame goes on as the game asked. Nothing retries.
- A swapchain that changes (resize, minimise, SDR to HDR) or goes: the pass stands down, and builds again for the new one when something plays.
- **Off switch:** `kiln/config/screen.json` `{"enabled": false}`. The service is then not registered, and the game's swapchain is created as the game
  asks. `KILN_UI_DISABLE=1` turns it off with the overlay.

## Cost
- **Nothing playing:** no call at all. kiln.ui's present reads one counter. Three seconds after the last effect ends, the copy of the frame is freed;
  the pipeline stays.
- **Playing:** one image copy and one full-screen draw per present, about 0.2 ms of CPU per frame, and the GPU time below (local harness, headless).
- The swapchain is created with `TRANSFER_SRC` usage (as far as the surface allows it) when kiln.screen is on, from the first swapchain.

| GPU | 1920x1080 | 2560x1440 | 3840x2160 |
|---|---|---|---|
| NVIDIA RTX 3080 Ti | 0.06 ms | 0.10 ms | 0.20 ms |
| AMD Raphael iGPU (RADV) | 1.9 ms | 3.1 ms | 6.8 ms |

## The backdrop (since 0.2.0-dev.32.2)
The world behind Kiln's menu and windows, calmed like behind the game's own tabbed menus (backpack, crafting, map). Kiln.Ui asks for it
while Kiln's menu is open over the game (the pause menu's **Mods**, the menu key in a world), a Kiln screen that dims its background
(`UiScreenOptions.DimBackground`, on by default) or a Kiln window that takes input (`UiWindowOptions.Interactive`, on by default) is open.
The Kiln page inside the game's main menu has none (the game draws its own background there), nor do HUD lines, toasts and windows that
take no input. Kiln.Ui: `UiBackdrop.cs`; [ui.md](../ui.md#the-world-behind-since-020-dev322).

- **Blurred** (the player's setting `On`, the default): the game's frosted glass, from its own data (`RenderSystemResource.frostedGlass`):
  highlights soft-clipped from 0.6 with a 0.4 shoulder (on the largest channel, so a colour keeps its hue: the sky or a fire behind the
  menu does not bloom), three halvings to an eighth of the size, a Gaussian of sigma 1.2 texels there, then less colour (saturation 0.72),
  the game's grey tint `#c0c0c0` and its menu darkener `#909090` at 112/255 multiplying (together about 0.36 in linear light), and darker
  edges (`#10141e`, 0.53 at the corners); back up to full size through two bilinear steps. All in linear light.
- **Dimmed only** (`DimOnly`): the same look without the blur: the world stays sharp.
- **Off**: no backdrop; Kiln's menu and screens darken the world with their own plain layer, as before 0.2.0-dev.32.2.
- It fades in over 0.22 s from the first frame it can be drawn and out over 0.15 s (the approved design's open and close); a change of the
  setting shows at the next frame, also with the menu open.
- It is drawn after the screen effects (they are calmed with the picture, the game's HUD and menus too) and under Kiln's overlay.
- Every swapchain format kiln.screen reads: 8-bit sRGB (UNORM or SRGB), 10-bit HDR10 (PQ, white at 203 cd/m²) and scRGB. The blur and
  the look run in linear light and are encoded back, so HDR is right: a 10000 cd/m² highlight behind a menu stays under SDR white.

**The setting** `blurBehindMenus` (`On`, `DimOnly`, `Off`): Kiln's config `kiln/config/backdrop-client.json`, on the Mods page under
**Kiln settings**.

**Where it steps down by itself**
- The blur's images cannot be made: dimmed only (`screen: the blur cannot run (<why>): the backdrop is dimmed only`).
- Low end: kiln.screen times its own frames with a backdrop (GPU timestamps; frames with screen effects are not timed). When the fastest
  of 31 blurred frames took longer than **3 ms**, it is dimmed only; when the fastest of 31 dimmed frames did too, it steps aside and
  Kiln's menus dim the world themselves (`screen: the blur takes 4.11 ms a frame on this GPU at 3840x2160 (budget 3.0 ms): dimmed only`).
  The fastest frame, not the usual one: a GPU that idles at low clocks while the menu is open is not taken for a slow one. A new
  swapchain (another size) is measured again.
- kiln.screen is off (`kiln/config/screen.json`, `KILN_UI_DISABLE=1`), failed, or cannot read the swapchain, or the backdrop could not
  be built (`screen: the backdrop is off, Kiln's menus dim the game themselves: <why>`; the effects go on): Kiln's plain dim.
- With frame generation (OptiScaler, Streamline) Kiln's overlay does not draw, so there is neither menu nor backdrop (as before).

**Cost.** Nothing asked: nothing, as with no effect playing. Asked: one copy of the frame (as for an effect) and either the blur's steps (a
full-size read at half size, five small steps at a half, a quarter and an eighth, one full-size write of a filtered read) or one
full-size step for the dim. The blur's levels are RGBA16F, 23 MB at 3840x2160 (56 MB with the copy), freed 3 s after the last backdrop
or effect; its pipelines are built once, on a thread of their own, the first time a backdrop is asked for (frames pass through meanwhile).
GPU time per frame (`tests/test_gpu.py --bench`: frames back to back, the pass's own timestamps, median; the copy included):

| GPU | | 1920x1080 | 2560x1440 | 3840x2160 |
|---|---|---|---|---|
| NVIDIA RTX 3080 Ti | blurred | 0.13 ms | 0.23 ms | 0.47 ms |
| | dimmed | 0.09 ms | 0.15 ms | 0.37 ms |
| | one screen effect, for scale | 0.10 ms | 0.17 ms | 0.37 ms |
| AMD Raphael iGPU (RADV, 2 CUs) | blurred | 1.2 ms | 2.2 ms | 4.7 ms |
| | dimmed | 1.2 ms | 2.1 ms | 4.7 ms |
| | one screen effect | 1.7 ms | 3.1 ms | 7.0 ms |

The CPU, in the present: in the runner under the validation layer about 0.4 ms a frame blurred (eight steps recorded) and 0.25 ms
dimmed, against 0.2 ms for an effect. The effect rows are the pass of the table above,
timed the same way as the backdrop's (a desktop GPU sharing its clocks with the desktop): compare the rows, not the two tables.

On an integrated GPU the cost is the frame's memory traffic and the full-size colour maths, not the blur: the blur does its sums at half
size and less, and its full-size step is a filtered read, so it costs less than one screen effect and no more than the dim. At 4K the
weakest iGPU (AMD Raphael, 2 CUs) is over the 3 ms budget, so there the backdrop steps aside to Kiln's plain dim; at 1920x1080 and
2560x1440 it blurs. A stronger iGPU (a Steam Deck's 8 CUs at 1280x800, a Radeon 780M's 12) is far under it.

C, for a native plugin with a full-screen UI of its own:
```c
if (s->header.size >= offsetof(KilnScreenApi, backdrop_status) + sizeof(void*)) {
    KilnScreenBackdrop b = kiln_screen_backdrop_defaults();  // BLUR, the game's frosted glass; b.mode = KILN_SCREEN_BACKDROP_DIM: dimmed only
    s->backdrop(owner, &b);                                  // while it is open (KILN_ERR_UNAVAILABLE: dim it yourself)
    s->backdrop(owner, NULL);                                // when it closes: it fades out
    KilnScreenBackdropStatus st = {sizeof st};
    s->backdrop_status(&st);                                 // st.available 0: dim it yourself; st.shown, st.gpu_ms, st.reason
}
```
One backdrop shows while any owner asks, with the latest call's parameters; `stop_owner` lets go of an owner's too.

## C (native plugins)
```c
const KilnScreenApi* s = api->service((KilnStr){KILN_SCREEN_SERVICE, 11}, KILN_SCREEN_VERSION);
KilnScreenEffect e = kiln_screen_effect_defaults();
e.fill[0] = e.fill[1] = e.fill[2] = 1.0f; e.fill[3] = 0.8f; e.seconds = 0; e.fade_out = 0.5f;
uint32_t h = s->play(owner, &e);
```
`status`, `play`, `stop`, `set_strength`, `is_playing`, `stop_owner` (call it when an owner goes away); `backdrop`, `backdrop_status`
([The backdrop](#the-backdrop-since-020-dev322)). `kiln_screen.h` has the ranges.

kiln.ui's pre-overlay callback is open to other native services: `subscribe_pre_overlay(owner, fn, gone, user, &handle)`. `fn` gets the frame
(`KilnUiPreOverlay`: device, queue, swapchain, image, the game's semaphores, format, colour space, usage) and either submits its own work, waiting on
those semaphores and signalling its own, or returns false having touched nothing.

## Tests
```sh
native/services/screen/tests/run.sh                        # the effect list: ranges, fades, order, limits, threads (ASan, UBSan, TSan)
native/services/screen/tests/build.sh
python3 native/services/screen/tests/test_gpu.py --device NVIDIA --validate
python3 native/services/screen/tests/test_gpu.py --device RADV --validate
```
`test_gpu.py` runs the same `pass.cpp`, `core.cpp`, `chain.cpp` and `backdrop.cpp` as the DLL, headless, under the Khronos validation layer with
synchronization validation: every effect and combination against a reference written in Python on five swapchain formats, the fades reaching the pixels, a
real swapchain on `VK_EXT_headless_surface` where the driver offers one (with a resize), failures made by a wrapped `vkGetDeviceProcAddr` (each turns it off
and every later frame is the game's, byte for byte), and the cost. The backdrop: blurred and dimmed against the Python reference of every step on the five
formats (also at an odd size), an HDR highlight, the strength and the fades blended in the swapchain's own values, an effect under it, the build waiting
and the frames after it the game's byte for byte, its levels freed and built again, the low-end rule (a tiny budget: blurred, dimmed, stepped aside, a new
swapchain measured again), no memory for the blur (dimmed only), a backdrop that cannot be built (off, the effects go on). `--bench` times effect, blur and
dim back to back. `mods/tests/screen-test` on a dedicated server checks the blocks and the relay; with
`fixtures/screen_client.py` connected, `/screentest relay` checks every byte the relay sends.

### Manual test
`mods/tests/screen-test` on a client; lines `screen-test:` and `screen:` in `kiln.log`.

| Key | You should see | `kiln.log` |
|---|---|---|
| Ctrl+8 | A white flash with darker corners, gone in half a second. The game's picture exactly as before after it | `screen: #N plays`, the first time `screen: building the pass for swapchain …` and `screen: first frame drawn over the game's picture` |
| Ctrl+Shift+8 | The picture turns cold and paler with blue-dark corners over a second; again: it fades back over a second | `INFO cold: #N`, `INFO cold: stopping` |
| Ctrl+Alt+8 | Fade to black over 2 s, black for 1 s, back over 2 s. The HUD goes black too | `INFO fade: #N` |
| Ctrl+Alt+9 | Slightly brighter, tinted; again: it stops at once | `PASS eight play at once`, `PASS a ninth is refused` |
| Ctrl+Alt+0, hosting | Cold for 3 s, with a flash as it starts | `INFO frozen: applied to you for 3 s` |

The backdrop, in a world (no test mod needed):

| Do | You should see | `kiln.log` |
|---|---|---|
| Open Kiln's menu (pause menu **Mods**, or the menu key) | The world and the HUD behind it blur and darken over a fifth of a second, a little darker at the edges; Kiln's menu sharp on top. Closing it, the world comes back sharp | the first time `screen: backdrop built for WxH ...` and `screen: first backdrop drawn (blurred and dimmed, ...)` |
| Kiln settings, `blurBehindMenus` `DimOnly` | At once the world behind is sharp again, still darkened | `screen: first backdrop drawn (dimmed, ...)` |
| `blurBehindMenus` `Off` | Kiln's plain dark layer, as before | |
| HDR on (format 64) | As in SDR: no glowing sky or fire behind the menu, the same darkness | |
| A mod window that takes input (a Ledger) | The world blurs behind it while it is open | |
