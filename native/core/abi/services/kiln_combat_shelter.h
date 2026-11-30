/* SPDX-License-Identifier: MIT
 * kiln.combat.shelter v1 (Kiln 0.2.0-dev.32 next patch): a player who is no one's target. Published by kiln-combat.dll.
 * Managed face: Kiln.Combat's Combat.Shelter / Combat.IsSheltered. Usage: docs/kiln/services/combat.md ("Shelter");
 * evidence: docs/re/npc-internals.md 3.7 (enemy_combat_targets' aggro slots), docs/re/villager-combat.md (the civilian path
 * this extends to players).
 *
 * While a player (entity 1..1023) has at least one hold:
 *  - hits: no hit of a creature that is not on the players' side lands on them (kiln.combat's applyHitToEntity hook, the
 *    villager guard's civilian path): the hit's root source (else its direct source) has a Faction that is not Player,
 *    AutomatedPlayer or PlayerAlly, and is not a player. Melee, projectiles and area hits alike; heals land; a player's,
 *    a pet's, an ally's or a villager's hit is unchanged (player against player is kiln.combat.hostility's), and so is
 *    a hit without a creature behind it: a source without a Faction, or a trap's or hazard's (Faction Environment,
 *    HitAll or HitOthers without an enemy's DynamicAggro: spike and wall traps, saw blades, mines, fog barrels). Fall,
 *    drowning and Shroud damage are no hits: not covered. Neither are the status effects (poison, fire, acid, frost) an
 *    enemy's attack applies beside its hit (its impact program's applyBuff, not a hit). Cost per hit while any player is
 *    sheltered: a bit test, and for a sheltered target one Faction read of the attacker (and for a trap's faction one
 *    DynamicAggro lookup);
 *  - aggro (status.aggro): kiln.npcai answers "not hostile" for the player in the game's Hostile(Faction*, Faction*)
 *    leaf, so enemies' target gather and alarm events skip them (the villager shield), and about every 5th Pre
 *    kiln.combat clears every aggro slot of an enemy (a creature with DynamicAggro, not on the players' side) that
 *    names a sheltered player, the game's own way (the 0x1b0-byte slot zeroed, its path query's next check reset), and
 *    lets go of a current target that is one (SelectedTargets' target cleared with its change counter, the next target
 *    change allowed now). A target a mod holds (kiln.creatures target_prefer: next change "never") is kept, its slots
 *    are still cleared. Without kiln.npcai, or when its faction hooks failed, or when the reflected layout is not found,
 *    aggro is 0 and nothing of it runs (status.detail says why; hits still drop).
 *
 * Holds: hold() returns a new id per call; any number of holds of one owner or several on one player count up, and
 * the player is sheltered while any is left. release(id) ends one; an id that already ended is KILN_OK and changes
 * nothing, so an old id never ends a newer hold. Holds end with release, release_owner (an owner unloading), the player
 * leaving (kiln.players' LEFT; or the entity gone at a scan), and the server world stopping.
 *
 * Capability row combat.shelter (kiln-combat.dll at its load): available when the hit hook is in (combat.hits);
 * its text reads "hits: true; aggro: true|false (why)", aggro decided at the server world's Pre (pending until then).
 *
 * Threads: hold on the tick thread (KILN_ERR_WRONG_THREAD otherwise); release, release_owner, sheltered, list and
 * status on any thread. The table only grows at the end; check header.size before using a member added later. */
#ifndef KILN_COMBAT_SHELTER_H
#define KILN_COMBAT_SHELTER_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_COMBAT_SHELTER_SERVICE "kiln.combat.shelter"
#define KILN_COMBAT_SHELTER_VERSION 1u
#define KILN_SHELTER_MAX_HOLDS 65536u /* holds at once, all owners */

typedef struct KilnShelterStatus {
    uint32_t size;            /* in: sizeof(KilnShelterStatus) */
    uint32_t hits;            /* 1: the hit hook is in (combat.hits): enemy hits on a sheltered player drop */
    uint32_t aggro;           /* 1: enemies don't target a sheltered player and drop one they have (kiln.npcai's shield and
                                 the aggro clear both work); 0: hits only, detail says why */
    uint32_t players;         /* sheltered players now */
    uint32_t holds;           /* holds now, all owners */
    uint32_t reserved;
    uint64_t dropped_hits;    /* hits on a sheltered player that did not land */
    uint64_t cleared_slots;   /* enemies' aggro slots naming a sheltered player cleared */
    uint64_t dropped_targets; /* enemies' current targets let go */
    uint64_t kept_targets;    /* scans that kept a current target a mod holds (kiln.creatures target_prefer) */
    uint64_t ended;           /* holds ended by a player leaving, the world stopping or release_owner */
    char detail[192];         /* why aggro is 0 ("" otherwise), NUL-terminated */
} KilnShelterStatus;

typedef struct KilnCombatShelterApi {
    KilnServiceHeader header; /* { sizeof(KilnCombatShelterApi), KILN_COMBAT_SHELTER_VERSION } */
    /* tick. A new hold of `owner` (0: the core or Kiln's own code) on `player`; *hold its id (never 0).
     * INVALID_ARGUMENT: not a player id (1..1023) or no `hold`; NOT_FOUND: no server world, or the player is not in it;
     * UNAVAILABLE: the hit hook is not in on this build; BUFFER_TOO_SMALL: KILN_SHELTER_MAX_HOLDS holds already. */
    KilnResult(KILN_CALL* hold)(KilnOwner owner, KilnEntity player, uint64_t* hold);
    /* any thread. Ends one hold (KILN_OK when it already ended: nothing happens). */
    KilnResult(KILN_CALL* release)(uint64_t hold);
    /* any thread. Ends every hold of `owner`; returns how many it ended. */
    uint32_t(KILN_CALL* release_owner)(KilnOwner owner);
    /* any thread. 1: `entity` is a sheltered player now. */
    uint32_t(KILN_CALL* sheltered)(KilnEntity entity);
    /* any thread. The sheltered players now in ascending order, at most `capacity` (out may be NULL with 0); returns
     * how many there are. */
    uint32_t(KILN_CALL* list)(KilnEntity* out, uint32_t capacity);
    /* any thread. */
    KilnResult(KILN_CALL* status)(KilnShelterStatus* out);
} KilnCombatShelterApi;

#ifdef __cplusplus
static_assert(sizeof(KilnShelterStatus) == 256, "KilnShelterStatus layout (managed mirror: Kiln.Combat/Shelter.cs)");
}
#endif

#endif /* KILN_COMBAT_SHELTER_H */
