/* SPDX-License-Identifier: MIT
 * kiln.ui.confirm v1, client only, since 0.2.0-dev.32.2 (EMBER #14c). A mod's yes/no question in the game's own
 * two-button confirmation dialog (the window the game opens for its destructive questions), drawn by the game's own
 * renderer: its look, input, focus and controller navigation are the game's. Kiln's texts are literal UTF-8 (not
 * localization keys). No game pointer, function or address reaches the caller.
 *
 * Availability (sigdb feature and capability row ui.confirm): a game client build whose verified build record qualifies
 * the dialog (measured: clients 26430625, 27054636 and 27063612 as of 0.2.0-dev.32.8, 27093864 as of 32.13), every ui.confirm signature resolved, kiln.ui's UI tick, and the two hooks kiln-core puts in at the
 * next post-frame UI tick after the first status() or request(): the renderer's entry (counts the game's own
 * confirmations) and one point inside the game's UI frame (draws Kiln's). Available includes requests waiting for that
 * installation; a refused install completes those requests UNAVAILABLE. Otherwise status() says available 0 and why,
 * request() answers UNAVAILABLE. The first observed frame yields because previous vanilla calls were not observed.
 *
 * One question shows at a time (the game's window is one window): the others wait in order, at most
 * KILN_UI_CONFIRM_WAITING process-wide. A question waits while the game shows a confirmation of its own (that UI frame
 * or the one before). The player's answer, a cancel(), or a fault of the game's renderer finishes it: done() is
 * called once, on the game's UI thread after a UI frame (never inside the game's drawing). The game's back or close
 * answers NO. A fault inside the game's renderer turns the dialog off for the session: every question finishes
 * FAILED. When the owner is revoked its questions go without a call. A question stays across a world change (the main
 * menu draws it too): cancel it when it no longer applies.
 *
 * Texts: UTF-8 without NUL, at most KILN_UI_CONFIRM_TEXT bytes each; title and body may be empty, yes and no may
 * not. They go into kiln.ui.values' process-lifetime text store, charged to the owner's mod (the game may keep a
 * text's bytes; nothing measured says until when): a refused text is BUFFER_TOO_SMALL. Any thread.
 */
#ifndef KILN_UI_CONFIRM_H
#define KILN_UI_CONFIRM_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KILN_UI_CONFIRM_SERVICE "kiln.ui.confirm"
#define KILN_UI_CONFIRM_VERSION 1u

#define KILN_UI_CONFIRM_WAITING 64u  /* questions waiting for their turn, process-wide (the one shown not counted) */
#define KILN_UI_CONFIRM_TEXT 4096u   /* bytes of one text */
#define KILN_UI_CONFIRM_REASON 192u  /* bytes of a reason, with its NUL */

/* KilnUiConfirmResult.status */
#define KILN_UI_CONFIRM_YES 1u          /* the player chose the first button (yes) */
#define KILN_UI_CONFIRM_NO 2u           /* the second button, or the game's back/close */
#define KILN_UI_CONFIRM_CANCELLED 3u    /* cancel() */
#define KILN_UI_CONFIRM_UNAVAILABLE 4u  /* the dialog went unavailable before an answer */
#define KILN_UI_CONFIRM_FAILED 5u       /* the game's renderer faulted: the dialog is off for the session */

typedef struct KilnUiConfirmStatus {
    uint32_t size;       /* sizeof(KilnUiConfirmStatus): set by the caller */
    uint32_t available;  /* 1: request() asks the player; 0: reason says why not */
    uint32_t waiting;    /* questions waiting for their turn */
    uint32_t showing;    /* 1 while a question is on screen (drawn, not finished) */
    char reason[KILN_UI_CONFIRM_REASON]; /* why available is 0; "" otherwise. UTF-8, NUL-terminated */
} KilnUiConfirmStatus;

typedef struct KilnUiConfirmResult {
    uint32_t size;    /* sizeof(KilnUiConfirmResult) */
    uint32_t status;  /* KILN_UI_CONFIRM_* */
    uint64_t id;      /* the question's id (request's *id) */
    char reason[KILN_UI_CONFIRM_REASON]; /* CANCELLED, UNAVAILABLE, FAILED: why; "" for YES and NO. NUL-terminated */
} KilnUiConfirmResult;

/* The end of a question: once, on the game's UI thread after a UI frame. `result` is borrowed for the call. */
typedef void(KILN_CALL* KilnUiConfirmDoneFn)(const KilnUiConfirmResult* result, void* user);

typedef struct KilnUiConfirmApi {
    KilnServiceHeader header; /* { sizeof(KilnUiConfirmApi), KILN_UI_CONFIRM_VERSION } */
    /* Schedules the hooks once for the next post-frame UI tick, never patches on the calling thread, and fills *out
     * (out->size set first). INVALID_ARGUMENT: out NULL or too small. Available includes a queued installation. */
    KilnResult(KILN_CALL* status)(KilnUiConfirmStatus* out);
    /* Queues a question for the player. OK: *id is its id (never 0) and done(user) is called once with its end.
     * UNAVAILABLE: the dialog is not available here (status() says why). BUFFER_TOO_SMALL: KILN_UI_CONFIRM_WAITING
     * questions wait already, or the text store refused a text (the mod's budget or rate). INVALID_ARGUMENT: owner 0,
     * done or id NULL, a text that is not UTF-8, holds a NUL or is too long, an empty yes or no. REVOKED: a retired
     * owner. Every answer but OK leaves *id 0 (when id is not NULL) and never calls done. */
    KilnResult(KILN_CALL* request)(KilnOwner owner, KilnStr title, KilnStr body, KilnStr yes, KilnStr no,
                                   KilnUiConfirmDoneFn done, void* user, uint64_t* id);
    /* OK: the owner's question `id` was waiting or showing; it is not drawn again and done() gets CANCELLED after the
     * next UI frame. NOT_FOUND: no such question of this owner, or it has ended already (its done() is coming or
     * came). INVALID_ARGUMENT: owner or id 0. */
    KilnResult(KILN_CALL* cancel)(KilnOwner owner, uint64_t id);
} KilnUiConfirmApi;
#ifdef __cplusplus
}
static_assert(sizeof(KilnUiConfirmStatus) == 208);
static_assert(offsetof(KilnUiConfirmStatus, reason) == 16);
static_assert(sizeof(KilnUiConfirmResult) == 208);
static_assert(offsetof(KilnUiConfirmResult, id) == 8);
static_assert(offsetof(KilnUiConfirmResult, reason) == 16);
static_assert(sizeof(KilnUiConfirmApi) == 32);
static_assert(offsetof(KilnUiConfirmApi, status) == 8);
static_assert(offsetof(KilnUiConfirmApi, request) == 16);
static_assert(offsetof(KilnUiConfirmApi, cancel) == 24);
#endif
#endif
