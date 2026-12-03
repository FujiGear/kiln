/* SPDX-License-Identifier: MIT
 * kiln.ui.screenrows v1, client only, since 0.2.0-dev.32.14 (EMBER #14b). A mod's rows on the game's own screens, drawn
 * with the game's own widgets: label/value rows in a screen's stat list (with an optional "next" value, drawn with the
 * game's upgrade arrow) and clickable action rows among a screen's menu entries. Managed mods use Kiln.Ui's
 * Ui.GameScreenRows; native plugins use this table. docs/kiln/services/game-screen-rows.md.
 *
 * A screen is sigdb DATA, never compiled in: the feature ui.screen_rows.<name> (name = a keen::HudScreenType name,
 * whose value kiln.types gives) and the sites under ui/screen_rows.<name>. (values.before, values.after, actions.before,
 * actions.after; sigdb/symbols/client.d/ui-screen-rows.json). A site that is not defined is a place the screen does not
 * offer; a screen whose feature did not resolve, whose row is held or whose hook was refused is not ready and says why.
 * Kiln draws a screen's rows only while the game shows that screen (read at the draw), at most
 * KILN_UI_SCREENROWS_ROWS_MAX of each kind on a screen, all owners together (the first owner to set rows first).
 *
 * Any thread for the table; the game's UI thread draws. An owner's rows and presses go when the owner is retired.
 */
#ifndef KILN_UI_SCREENROWS_H
#define KILN_UI_SCREENROWS_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KILN_UI_SCREENROWS_SERVICE "kiln.ui.screenrows"
#define KILN_UI_SCREENROWS_VERSION 1u

#define KILN_UI_SCREENROWS_SCREENS_MAX 16u  /* screens Kiln knows at most */
#define KILN_UI_SCREENROWS_ROWS_MAX 8u      /* rows of one kind on one screen, all owners together */
#define KILN_UI_SCREENROWS_TEXT 128u        /* bytes of one label, value or next text */
#define KILN_UI_SCREENROWS_NAME 48u         /* bytes of a screen's name with its NUL */
#define KILN_UI_SCREENROWS_REASON 160u      /* bytes of a reason with its NUL */
#define KILN_UI_SCREENROWS_PRESSES_MAX 32u  /* presses kept for an owner until take_presses */

/* What a screen's rows can be (KilnUiScreenRowsScreen.kinds) and a row's kind (KilnUiScreenRow.kind). */
#define KILN_UI_SCREENROW_VALUE 1u    /* a label/value block in the screen's stat list */
#define KILN_UI_SCREENROW_NEXT 2u     /* a value row's next value (drawn with the game's upgrade arrow) */
#define KILN_UI_SCREENROW_ACTION 4u   /* a clickable entry among the screen's menu entries */
#define KILN_UI_SCREENROW_TOOLTIP 8u  /* the screen's rows carry a tooltip (no screen's do yet) */

/* prepare's flags. */
#define KILN_UI_SCREENROWS_INSTALL 1u /* also install the hooks of every screen that resolved (tick or UI thread only) */

/* Where a row goes, relative to the game's own rows of its kind. */
#define KILN_UI_SCREENROW_BEFORE 1u
#define KILN_UI_SCREENROW_AFTER 2u

typedef struct KilnUiScreenRowsScreen {
    char name[KILN_UI_SCREENROWS_NAME];      /* the keen::HudScreenType name, NUL-terminated */
    int32_t hud;                             /* its keen::HudScreenType value (kiln.types); -1 = not known (yet) */
    uint32_t ready;                          /* 1: hooks in; rows set now are drawn while the screen shows */
    uint32_t kinds;                          /* KILN_UI_SCREENROW_* the screen offers (0: it cannot be, see reason) */
    uint32_t value_places;                   /* KILN_UI_SCREENROW_BEFORE | AFTER a value row may take */
    uint32_t action_places;                  /* the same for an action row */
    uint32_t max_rows;                       /* KILN_UI_SCREENROWS_ROWS_MAX */
    uint64_t drawn;                          /* rows drawn on this screen since the process started */
    char reason[KILN_UI_SCREENROWS_REASON];  /* why it cannot be, NUL-terminated ("": it can, ready or not yet) */
} KilnUiScreenRowsScreen;

/* One row. key: the owner's id for it (an action row's press reports it). label: UTF-8, 1..TEXT bytes, no NUL. value
 * (value rows): 0..TEXT bytes, drawn as the game draws its own values. next (value rows on a screen with NEXT):
 * 0..TEXT bytes, drawn only when not empty. An action row has no value and no next. tooltip (a screen with TOOLTIP
 * only): 0..TEXT bytes. Texts are UTF-8 without a NUL; bytes past a length are not read. */
typedef struct KilnUiScreenRow {
    uint64_t key;
    uint32_t kind;       /* KILN_UI_SCREENROW_VALUE or KILN_UI_SCREENROW_ACTION */
    uint32_t place;      /* KILN_UI_SCREENROW_BEFORE or KILN_UI_SCREENROW_AFTER */
    uint32_t label_len;
    uint32_t value_len;
    uint32_t next_len;
    uint32_t tooltip_len;
    char label[KILN_UI_SCREENROWS_TEXT];
    char value[KILN_UI_SCREENROWS_TEXT];
    char next[KILN_UI_SCREENROWS_TEXT];
    char tooltip[KILN_UI_SCREENROWS_TEXT];
} KilnUiScreenRow;

/* An action row pressed (the game's entry reported its activation while it drew the row). The game knows an entry by
 * its place among the entries, so a press counts only when the row, and the rows before it at its site, stood in the
 * same places in the UI frame before: a press in the frame a row comes or moves is not reported. */
typedef struct KilnUiScreenRowPress {
    uint64_t key;    /* the row's key */
    int32_t hud;     /* the screen it was on */
    uint32_t reserved;
    uint64_t frame;  /* kiln.ui's UI frame of the press (0 = unknown) */
} KilnUiScreenRowPress;

typedef struct KilnUiScreenRowsApi {
    KilnServiceHeader header; /* { sizeof(KilnUiScreenRowsApi), KILN_UI_SCREENROWS_VERSION } */
    /* Resolves every screen not looked at yet (any thread: sigdb and kiln.types only) and, with
     * KILN_UI_SCREENROWS_INSTALL, installs the hooks of every screen that resolved (call that on the tick or the UI
     * thread: the first hook briefly stops the game's other threads); reports up to `capacity` screens in screens[]
     * (sigdb's order), *count = all the screens Kiln knows (screens may be NULL with capacity 0). A screen that cannot be
     * has kinds 0 and its reason (kiln.log says it once). OK. UNAVAILABLE: a dedicated server. INVALID_ARGUMENT: count
     * NULL, screens NULL with a capacity, or an unknown flag. */
    KilnResult(KILN_CALL* prepare)(uint32_t flags, KilnUiScreenRowsScreen* screens, uint32_t capacity, uint32_t* count);
    /* The owner's rows on the screen whose keen::HudScreenType value is `hud`, from the next frame on, in order,
     * replacing the owner's last set there (count 0: none, OK whatever the screen's state). kiln-core keeps its own
     * copy. OK. REVOKED: the owner is retired. UNAVAILABLE (count > 0): no such screen, it is not ready, or a row's
     * kind, place, next value or tooltip is one the screen does not offer. BUFFER_TOO_SMALL: more than KILN_UI_SCREENROWS_ROWS_MAX rows of a kind. INVALID_ARGUMENT:
     * rows NULL with a count, a kind or place that is none of the above, a label that is empty, too long or not UTF-8
     * (or holds a NUL), a value, next or tooltip that is too long or not UTF-8, an action row with a value or next. */
    KilnResult(KILN_CALL* set_rows)(KilnOwner owner, int32_t hud, const KilnUiScreenRow* rows, uint32_t count);
    /* The owner's action rows pressed since its last call, oldest first: up to `capacity` into out[], *count how many
     * (the rest wait for the next call; past KILN_UI_SCREENROWS_PRESSES_MAX waiting, the oldest go). OK.
     * INVALID_ARGUMENT: count NULL, or out NULL with a capacity. */
    KilnResult(KILN_CALL* take_presses)(KilnOwner owner, KilnUiScreenRowPress* out, uint32_t capacity, uint32_t* count);
} KilnUiScreenRowsApi;
#ifdef __cplusplus
}
static_assert(sizeof(KilnUiScreenRowsScreen) == 240);
static_assert(offsetof(KilnUiScreenRowsScreen, hud) == 48);
static_assert(offsetof(KilnUiScreenRowsScreen, drawn) == 72);
static_assert(offsetof(KilnUiScreenRowsScreen, reason) == 80);
static_assert(sizeof(KilnUiScreenRow) == 544);
static_assert(offsetof(KilnUiScreenRow, label) == 32);
static_assert(offsetof(KilnUiScreenRow, value) == 160);
static_assert(offsetof(KilnUiScreenRow, next) == 288);
static_assert(offsetof(KilnUiScreenRow, tooltip) == 416);
static_assert(sizeof(KilnUiScreenRowPress) == 24);
static_assert(sizeof(KilnUiScreenRowsApi) == 32);
static_assert(offsetof(KilnUiScreenRowsApi, prepare) == 8);
static_assert(offsetof(KilnUiScreenRowsApi, set_rows) == 16);
static_assert(offsetof(KilnUiScreenRowsApi, take_presses) == 24);
#endif
#endif
