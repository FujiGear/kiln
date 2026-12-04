/* SPDX-License-Identifier: MIT */
/*
 * kiln.rules.base_count v1 (since 0.2.0-dev.32.16): Flame Altars left out of the game's own altar count. Published by
 * kiln-rules.dll (base_count.cpp) on servers and hosts. docs/kiln/services/rule-zones.md, "Altar classes"; the game's
 * side in docs/re/build.md section 14.
 *
 * The game counts the world's altars again in every server step: program home_base_count_reset zeroes
 * ServerProgressSystem's count, program home_base_count adds one per altar (BaseIdComponent) that is not abandoned.
 * The checks that refuse a new altar (the build cursor, the placement, a reclaim) compare that count with the game's
 * altar limit at the world's Flame level, and network_server_progress sends it to every player's game, whose build
 * cursor compares it again. Nothing of it is saved.
 *
 * set() names the altars to leave out. Kiln then runs a stage after home_base_count (a kiln.world wrap, made at the first
 * non-empty set) that takes each named altar the game counted back off the count, at most `room` of them per step:
 * room = the game's base structures (`hard`, the 16 reservation slots the placement check walks) - the altar limit now,
 * so a placement never lets the world's altars and pending placements pass those 16. With the limit at or above them
 * (a mod or kiln.content raised it) room is 0 and nothing is left out.
 *
 * The stage checks, at the first slice of each step, that the count was reset in this step (it reads 0 before the
 * game's update); a step where it was not is left alone (state() counts it in `skipped`).
 *
 * The limit may rise before the next recount (the Flame level, written by program server_progress; a mod's limit, on
 * the tick thread). A second stage, after server_progress, and the tick's Pre and Post put the altars past the new room
 * back on the count at once. Nothing is left out while that stage is not active (state() is PENDING or STOPPED).
 *
 * Threads: set() and state() on the tick thread (state() reads the server world's progress and calls the game's altar
 * limit). KILN_ERR_UNAVAILABLE: sigdb feature rules.base_count is off on this build, kiln.world has no program wraps, or
 * this process runs no server world kind (a joined client). KILN_ERR_INVALID_ARGUMENT: more than KILN_BASE_COUNT_MAX
 * entities, or a null list with a count.
 * Capability: rules.base_count (sigdb feature) and the managed row rules.altar_classes.uncounted.
 */
#ifndef KILN_BASE_COUNT_H
#define KILN_BASE_COUNT_H

#include "../kiln_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KILN_BASE_COUNT_SERVICE "kiln.rules.base_count"
#define KILN_BASE_COUNT_VERSION 1u
/* At most this many entities in a set() (kiln-game-value: not a game value: Kiln's own bound). */
#define KILN_BASE_COUNT_MAX 64u

/* KilnBaseCountState.state */
enum {
    KILN_BASE_COUNT_OFF = 0,     /* cannot work here (`detail` says why) */
    KILN_BASE_COUNT_IDLE = 1,    /* works; no altar is named, no stage is made */
    KILN_BASE_COUNT_PENDING = 2, /* named altars; the stage waits for kiln.world (the world's next Pre) */
    KILN_BASE_COUNT_ACTIVE = 3,  /* the stage runs after home_base_count */
    KILN_BASE_COUNT_STOPPED = 4, /* kiln.world stopped the stage (a fault or overruns) or a check failed; `detail` */
};

typedef struct KilnBaseCountState {
    uint32_t size;      /* set to sizeof(KilnBaseCountState) before calling */
    uint32_t state;     /* KILN_BASE_COUNT_* */
    int32_t limit;      /* the game's altar limit at the world's Flame level now; -1 when it cannot be read */
    int32_t hard;       /* the game's base structures (16 on every build so far); -1 when unknown */
    int32_t room;       /* altars that may be left out now: max(0, hard - limit); 0 when either is unknown */
    int32_t counted;    /* the game's own count at the stage's last step (before Kiln); -1 before one */
    int32_t left_out;   /* altars the stage took off the count in that step */
    uint32_t named;     /* entities in the set */
    uint64_t steps;     /* steps the stage took altars off the count in */
    uint64_t skipped;   /* steps it left alone (the count was not reset before home_base_count) */
    char detail[160];   /* in words, NUL-terminated; "" when all works */
} KilnBaseCountState;

typedef struct KilnBaseCountApi {
    KilnServiceHeader header; /* { sizeof(KilnBaseCountApi), KILN_BASE_COUNT_VERSION } */
    /* The altars to leave out (the whole set; 0 entities clears it). Takes effect from the next server step. */
    KilnResult(KILN_CALL* set)(const KilnEntity* entities, uint32_t count);
    /* What works now and what the last step did. */
    KilnResult(KILN_CALL* state)(KilnBaseCountState* out);
} KilnBaseCountApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnBaseCountState) == 208, "kiln_base_count.h: KilnBaseCountState v1 size");
static_assert(offsetof(KilnBaseCountApi, set) == 8, "kiln_base_count.h: v1 layout");
static_assert(sizeof(KilnBaseCountApi) == 8 + 2 * sizeof(void*), "kiln_base_count.h: v1 size");
#endif
#endif
