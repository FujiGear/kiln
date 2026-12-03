/* SPDX-License-Identifier: MIT
 * kiln.ui.gamehud v1, client only, since 0.2.0-dev.32.13. Kiln's entries in the game's own HUD pieces, for Kiln.Ui's
 * GameHints and GameCompass. Internal to Kiln: not a mod API (mods use Kiln.Ui.GameHints and Kiln.Ui.GameCompass).
 * After Greeneye's MIT mods (GreeneyeDS / Greeneye0: Quick Deposit, The Worst Map Mod, Find); docs/kiln/services/game-hud.md.
 *
 * Hints (sigdb feature ui.game_hints): entries in the game's key-hint bar, the row of key caps and controller glyphs
 * at the bottom of a menu screen. kiln-core puts the entries set with set_hints first in the bar of the screen with the
 * most game entries (a screen may draw a second, smaller bar: an item card's), each a copy of a shown game entry with
 * Kiln's label and Kiln's binding. The game draws the key cap or the controller glyph from the binding, as for its own
 * entries (its own device choice). Kiln writes the binding into the hint function's stack copy of the action's binding
 * record: the game's own bindings are never written. A bar with no shown game entry (nothing to copy) gets no entries.
 * At most KILN_UI_GAMEHUD_HINTS_MAX entries; a bar holds at most KILN_UI_GAMEHUD_BAR_MAX in all (game entries first
 * counted: Kiln's are left out where they do not fit).
 *
 * Compass (ui.game_compass): no hook. prepare reports the game compass's layout (Find's measurement, sigdb ui/compass.*)
 * on a build whose compass function resolved; Kiln.Ui draws its marks over the game's compass from it.
 *
 * Any thread for prepare and set_hints; the game's UI thread draws.
 */
#ifndef KILN_UI_GAMEHUD_H
#define KILN_UI_GAMEHUD_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KILN_UI_GAMEHUD_SERVICE "kiln.ui.gamehud"
#define KILN_UI_GAMEHUD_VERSION 1u

#define KILN_UI_GAMEHUD_HINTS 1u    /* entries in the game's key-hint bar (ui.game_hints) */
#define KILN_UI_GAMEHUD_COMPASS 2u  /* the game compass's layout (ui.game_compass) */

#define KILN_UI_GAMEHUD_HINTS_MAX 8u  /* Kiln's entries in a bar */
#define KILN_UI_GAMEHUD_BAR_MAX 24u   /* entries in a bar in all */
#define KILN_UI_GAMEHUD_LABEL 128u    /* bytes of one label */

/* One entry. key: a Windows virtual-key code (kiln_ui.h's key codes; the mouse's middle and side buttons 0x04..0x06),
 * 0 = none; key_mods: KILN_UI_MOD_CTRL | SHIFT | ALT. pad: KILN_UI_VK_PAD_*, 0 = none; pad_mods: KILN_UI_MOD_PAD_*.
 * At least one of key and pad. A half the game cannot draw (a key it has no key cap for, the wheel, the left or right
 * mouse button, a controller button with more than three held) stays empty: the entry shows without a glyph on that
 * device. label: UTF-8, 1..KILN_UI_GAMEHUD_LABEL bytes (label_len), no NUL. */
typedef struct KilnUiGameHint {
    uint32_t key;
    uint32_t key_mods;
    uint32_t pad;
    uint32_t pad_mods;
    uint32_t label_len;
    uint32_t reserved;  /* 0 */
    char label[KILN_UI_GAMEHUD_LABEL];
} KilnUiGameHint;

typedef struct KilnUiGameHudState {
    uint32_t size;      /* sizeof(KilnUiGameHudState): set by the caller */
    uint32_t ready;     /* KILN_UI_GAMEHUD_* on now: installed, not faulted */
    uint32_t hints;     /* entries set now */
    uint32_t reserved;
    uint64_t bars;      /* bars Kiln's entries were drawn in since the process started */
    /* KILN_UI_GAMEHUD_COMPASS: the game compass's icon centre (UI units from the top of the screen, horizontally at the
     * screen's centre), its scale (UI units per radian of bearing) and its ends (radians either side of the view's
     * heading); 0 while not ready. A UI unit is a pixel of a 1920x1080 screen. */
    float compass_y;
    float compass_units_per_radian;
    float compass_half_span;
    uint32_t reserved2;
} KilnUiGameHudState;

typedef struct KilnUiGameHudApi {
    KilnServiceHeader header; /* { sizeof(KilnUiGameHudApi), KILN_UI_GAMEHUD_VERSION } */
    /* Installs what `kinds` (KILN_UI_GAMEHUD_*) need that is not in yet, once each (call it on the tick or UI thread: the
     * first hook briefly stops the game's other threads), and fills *out (out->size set first). A kind whose sigdb
     * feature did not resolve, whose row is held, or whose hook failed is not in out->ready (kiln.log says why, once).
     * UNAVAILABLE: a dedicated server. INVALID_ARGUMENT: out NULL or too small. */
    KilnResult(KILN_CALL* prepare)(uint32_t kinds, KilnUiGameHudState* out);
    /* The entries the bar shows from the next frame on, in order (count 0: none), replacing the last set. kiln-core keeps
     * its own copy. OK. UNAVAILABLE: hints are not ready. BUFFER_TOO_SMALL: more than KILN_UI_GAMEHUD_HINTS_MAX.
     * INVALID_ARGUMENT: hints NULL with a count, a label, a reserved field, no key and no pad, or modifiers without
     * their key or button. */
    KilnResult(KILN_CALL* set_hints)(const KilnUiGameHint* hints, uint32_t count);
} KilnUiGameHudApi;
#ifdef __cplusplus
}
static_assert(sizeof(KilnUiGameHint) == 152);
static_assert(offsetof(KilnUiGameHint, label) == 24);
static_assert(sizeof(KilnUiGameHudState) == 40);
static_assert(offsetof(KilnUiGameHudState, bars) == 16);
static_assert(offsetof(KilnUiGameHudState, compass_y) == 24);
static_assert(sizeof(KilnUiGameHudApi) == 24);
static_assert(offsetof(KilnUiGameHudApi, prepare) == 8);
static_assert(offsetof(KilnUiGameHudApi, set_hints) == 16);
#endif
#endif
