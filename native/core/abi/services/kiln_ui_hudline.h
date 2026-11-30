/* SPDX-License-Identifier: MIT
 * kiln.ui.hudline v1, client only, since 0.2.0-dev.31.35 (Living Legends #41). Kiln's text in the game's own HUD, for
 * Kiln.Blocks' notices (NoticePlace.GameLine and NoticePlace.Banner). Internal to Kiln: not a mod API (mods use
 * Notices.ShowAt).
 *
 * Lines (sigdb feature ui.hud.lines): Kiln's own text lines in the column of the game's "+XP" line (the HUD's window
 * "LootLog"), under the game's line when it shows, drawn the way the game draws that line's label. kiln-core hooks the
 * window's two calls of the game's line (no function entry is touched) and never writes the game's line state. A line
 * waits until the HUD draws again (the window is not built on menu screens: an NPC's dialogue, the inventory, the map),
 * and its time starts when it is first drawn, so a line posted under a menu shows when the menu closes. At most
 * KILN_UI_HUDLINE_ROWS rows show at once (a line's '\n' starts a row); later lines wait for room, at most
 * KILN_UI_HUDLINE_WAITING of them.
 * Banner (ui.hud.banner): a message in the game's centre ring, the one its LEVEL UP! banner goes through, drawn as the
 * game draws its door-unlocked message (type 9: the main text in the celebration style, the same sound). The ring
 * holds 16; Kiln pushes one of its banners a frame while the ring has room and keeps the rest, at most
 * KILN_UI_HUDLINE_WAITING. A banner waits for the HUD like a line. While any centre message shows, the game holds its
 * item-pickup rows (as for its own banners).
 *
 * Text: UTF-8, 1..KILN_UI_HUDLINE_TEXT bytes, no NUL. kiln-core keeps its own copy while a line or banner uses it (the
 * game keeps the pointer, not the bytes: a banner's until the game has popped it from its ring) and a moment after, at
 * most 256 texts; nothing goes into kiln.ui.values' process-lifetime store. Any thread; the game's UI thread draws.
 */
#ifndef KILN_UI_HUDLINE_H
#define KILN_UI_HUDLINE_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KILN_UI_HUDLINE_SERVICE "kiln.ui.hudline"
#define KILN_UI_HUDLINE_VERSION 1u

#define KILN_UI_HUDLINE_LINES 1u   /* lines in the +XP column (ui.hud.lines) */
#define KILN_UI_HUDLINE_BANNER 2u  /* the centre banner (ui.hud.banner) */

#define KILN_UI_HUDLINE_TEXT 512u   /* bytes of one text */
#define KILN_UI_HUDLINE_ROWS 6u     /* rows on screen at once */
#define KILN_UI_HUDLINE_WAITING 8u  /* lines (and banners) waiting for room or for the HUD */

typedef struct KilnUiHudLineState {
    uint32_t size;     /* sizeof(KilnUiHudLineState): set by the caller */
    uint32_t ready;    /* KILN_UI_HUDLINE_* this game draws now: installed, not faulted */
    uint32_t waiting;  /* lines posted and not yet drawn */
    uint32_t shown;    /* lines on screen */
    uint32_t banners;  /* banners waiting for the ring */
    uint32_t reserved;
    uint64_t drawn;    /* lines drawn for the first time since the process started */
    uint64_t pushed;   /* banners pushed into the game's ring since the process started */
} KilnUiHudLineState;

typedef struct KilnUiHudLineApi {
    KilnServiceHeader header; /* { sizeof(KilnUiHudLineApi), KILN_UI_HUDLINE_VERSION } */
    /* Installs the hooks of `kinds` (KILN_UI_HUDLINE_*) that are not in yet, once each (call it on the tick or UI thread:
     * the first hook on a site briefly stops the game's other threads), and fills *out (out->size set first). A kind
     * whose sigdb feature did not resolve, whose row is held, or whose hook failed is not in out->ready (kiln.log says
     * why, once). UNAVAILABLE: a dedicated server. INVALID_ARGUMENT: out NULL or too small. */
    KilnResult(KILN_CALL* prepare)(uint32_t kinds, KilnUiHudLineState* out);
    /* A line shown `tenths` tenths of a second (10..300) from its first draw. OK: queued. UNAVAILABLE: lines are not
     * ready. BUFFER_TOO_SMALL: KILN_UI_HUDLINE_WAITING lines wait already, or kiln-core keeps 256 texts already.
     * INVALID_ARGUMENT: the text or the time. */
    KilnResult(KILN_CALL* post_line)(KilnStr text, uint32_t tenths);
    /* A banner (one line: a '\n' becomes a space). The same answers as post_line. */
    KilnResult(KILN_CALL* post_banner)(KilnStr text);
} KilnUiHudLineApi;
#ifdef __cplusplus
}
static_assert(sizeof(KilnUiHudLineState) == 40);
static_assert(sizeof(KilnUiHudLineApi) == 32);
static_assert(offsetof(KilnUiHudLineApi, prepare) == 8);
static_assert(offsetof(KilnUiHudLineApi, post_line) == 16);
static_assert(offsetof(KilnUiHudLineApi, post_banner) == 24);
#endif
#endif
