/* SPDX-License-Identifier: MIT
 * kiln.gameplay.hammer v1 (since 0.2.0-dev.32.16; registered by kiln-gameplay): a per-player voxel material for the
 * game's own hammer placements. While a player has one, every shape that player's hammer places (the building core's
 * PlaceBlueprint) is made of that material instead of the one the selected material item gives. The game takes the
 * cost as always (the selected material item's), runs every check as always, and writes the shape's cells with the
 * chosen material: the result is the server's own voxel edit, replicated to every client like any placement.
 * docs/kiln/services/gameplay-hammer.md; the game side: docs/re/building.md, "The hammer's material".
 *
 *  - Authoritative: only a process that runs the server world (a dedicated server, or a host) places; set answers
 *    KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD anywhere else (a joined client, a menu).
 *  - One material per player, of the server world it was set in: a newer set replaces it, whichever mod set it (get
 *    says which owner did). Entries go when the server world stops, when their owner is revoked, and by clear.
 *  - Kiln checks only that the material is a voxel material id (1..255). Which ids the game defines (terrain 1..127,
 *    building 128..255) is the content catalog's (Kiln.Content's voxel materials); Kiln's managed layer refuses an id it
 *    does not list. Policy (who may use which material) is the mod's.
 *  - The material is replaced by a kiln.hooks mid link that goes in at the first set of the process (a server without a
 *    mod that uses it never has the hook). An install refused because some thread could not be checked answers that
 *    set KILN_ERR_UNAVAILABLE and lets a later set try again, three attempts in all; any other failure is final for the
 *    process (the row turns faulted).
 *  - The capability row gameplay.hammer_material says whether it works here: kiln-gameplay loaded, the sigdb feature
 *    gameplay.blueprint_material resolved on this build, the hook not failed.
 * Threads: any thread for every member. The link runs on the game's worker thread that places the shape and only
 * reads one word of a table.
 */
#ifndef KILN_GAMEPLAY_HAMMER_H
#define KILN_GAMEPLAY_HAMMER_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_GAMEPLAY_HAMMER_SERVICE "kiln.gameplay.hammer"
#define KILN_GAMEPLAY_HAMMER_VERSION 1u

#define KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD 200 /* set: no server world runs in this process */
#define KILN_GAMEPLAY_HAMMER_MAX_PLAYERS 64u  /* players with a material at a time (set: KILN_ERR_BUFFER_TOO_SMALL) */

typedef struct KilnGameplayHammerStatus {
    uint32_t size;      /* set by the caller: sizeof(KilnGameplayHammerStatus) */
    uint32_t players;   /* players with a material now */
    uint32_t installed; /* 1: the link is in */
    uint32_t reserved;
    uint64_t applied;   /* placements that took a mod's material since boot */
} KilnGameplayHammerStatus;

typedef struct KilnGameplayHammerApi {
    KilnServiceHeader header; /* { sizeof(KilnGameplayHammerApi), KILN_GAMEPLAY_HAMMER_VERSION } */
    /* Sets `player`'s material (a voxel material id, 1..255) for the hammer's placements in the live server world.
     * KILN_ERR_INVALID_ARGUMENT (owner 0, player 0, material 0 or above 255), KILN_ERR_REVOKED, KILN_ERR_UNAVAILABLE
     * (the row is off, or the first install was refused: try again later), KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD,
     * KILN_ERR_BUFFER_TOO_SMALL (KILN_GAMEPLAY_HAMMER_MAX_PLAYERS other players have one). */
    KilnResult(KILN_CALL* set)(KilnOwner owner, KilnEntity player, uint32_t material);
    /* Takes away `player`'s material if `owner` set it (player 0: every one `owner` set). KILN_ERR_INVALID_ARGUMENT
     * (owner 0), KILN_ERR_NOT_FOUND (owner set none for that player). */
    KilnResult(KILN_CALL* clear)(KilnOwner owner, KilnEntity player);
    /* `player`'s material and the owner that set it (either out may be NULL). KILN_ERR_INVALID_ARGUMENT (player 0),
     * KILN_ERR_NOT_FOUND (none). */
    KilnResult(KILN_CALL* get)(KilnEntity player, uint32_t* out_material, KilnOwner* out_owner);
    /* A copy of the counters. KILN_ERR_INVALID_ARGUMENT (out NULL or short). */
    KilnResult(KILN_CALL* status)(KilnGameplayHammerStatus* out);
} KilnGameplayHammerApi;

#ifdef __cplusplus
}
#endif
#ifdef __cplusplus
static_assert(sizeof(KilnGameplayHammerStatus) == 24, "KilnGameplayHammerStatus is 24 bytes");
static_assert(sizeof(KilnGameplayHammerApi) == 40, "KilnGameplayHammerApi is 40 bytes");
#else
_Static_assert(sizeof(KilnGameplayHammerStatus) == 24, "KilnGameplayHammerStatus is 24 bytes");
_Static_assert(sizeof(KilnGameplayHammerApi) == 40, "KilnGameplayHammerApi is 40 bytes");
#endif
#endif
