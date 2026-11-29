/* SPDX-License-Identifier: MIT */
/*
 * kiln.combat.villagers v1 (since Kiln 0.2.0-dev.31.33): the death guard of villagers with a combat body. Published by
 * kiln-combat.dll. Managed face: Kiln.Creatures' villager combat (VillagerCombat) through Kiln.Combat's internal
 * VillagerGuard. docs/kiln/services/villager-bodies.md; evidence docs/re/villager-combat.md.
 *
 * A villager is an entity with the game's DynamicActiveNpcState; he has a combat body when his template got one in this
 * start (kiln.content's villagerCombat blocks: then he has Health, which no vanilla villager has). The game deletes such
 * a villager once he dies, so kiln.combat guards every one of them, from his first step, in the server world:
 *  - a lethal hit leaves him at 1 health and he is Downed: no hit lands on him while he is downed; the downing is
 *    reported (read_downed) for the owning mod's choice (VillagerDowningEvent, VillagerDownedPolicy);
 *  - while he is a civilian (no record: the default) or fights without KILN_VILLAGER_TARGETABLE, no hit lands on him;
 *  - his own hits never land on a player or on the players' side (Player, AutomatedPlayer and PlayerAlly factions), and
 *    none at all while he is downed;
 *  - Kiln's own health writes (kiln.combat set_health, heal, the attribute set of Health) never take him below 1, and in
 *    each Pre every villager with a body who has less than 1 (a recorded one, or any the scan of about once a second
 *    found: a game write that is no hit, such as a burn's attribute change, reaches a civilian too) is put back to 1,
 *    before the game's death program runs again;
 *  - the death boundary's backstop: kiln.decisions' native guard skips his death visit there (status.backstop). It is
 *    the only stop for a game write just before the death program (enemy_scaling re-scales his health right before it),
 *    so without it no villager fights: no hit lands on one and set_mode refuses FIGHTING. kiln.decisions takes one native
 *    guard per owner from any number of owners (since 0.2.0-dev.32; in 0.2.0-dev.31.33 one at a time): in a start with
 *    villager bodies kiln.combat sets its guard at the server world's first Pre, beside the others (dev.32's pets); when
 *    it is not taken or a fault lowers it, no villager fights, with the reason in status.detail and villagers.combat.
 * The guard is armed only in a start where kiln.content made combat bodies (row villagers.combat.body): in any other
 * start nothing of this runs. Row combat.villager_guard is on when the hit hook and the health functions are in; without
 * it kiln.content makes no combat body (fail closed). Kiln never makes a villager fight by itself: a record is a mod's
 * order, through set_mode.
 *
 * Threads: set_mode and read_downed on the server tick thread (KILN_ERR_WRONG_THREAD otherwise); mode and status
 * on any thread. Records and downings end with the server world.
 */
#ifndef KILN_VILLAGER_GUARD_H
#define KILN_VILLAGER_GUARD_H

#include "../kiln_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KILN_VILLAGER_GUARD_SERVICE "kiln.combat.villagers"
#define KILN_VILLAGER_GUARD_VERSION 1u

/* A villager's mode (append only). */
enum {
    KILN_VILLAGER_CIVILIAN = 0, /* no record: no hit lands on him, he is no one's target */
    KILN_VILLAGER_FIGHTING = 1, /* a mod's order: hits land when TARGETABLE, a lethal one downs him */
    KILN_VILLAGER_DOWNED = 2,   /* downed by a lethal hit (the guard sets it): no hit lands on him */
};
/* set_mode flags */
#define KILN_VILLAGER_TARGETABLE 1u /* while fighting, enemies' hits land on him */

/* A lethal hit the guard turned into a downing. */
typedef struct KilnVillagerDowned {
    uint32_t entity;        /* the villager */
    uint32_t attacker;      /* the hit's root source (0: none) */
    int32_t health_before;  /* his health before the hit */
    int32_t damage;         /* what the hit took (his health less 1, or 0 when he had 1) */
    int32_t health_after;   /* 1 */
    uint32_t reserved;
    uint64_t step;          /* the server step of the hit */
} KilnVillagerDowned;

typedef struct KilnVillagerGuardStatus {
    uint32_t size;      /* in: sizeof(KilnVillagerGuardStatus) */
    uint32_t on;        /* the hit hook and the health functions are in (row combat.villager_guard) */
    uint32_t armed;     /* this start made combat bodies (row villagers.combat.body): the guard runs */
    uint32_t backstop;  /* kiln.decisions' death guard is Kiln's villager guard and its rows say it works: villagers fight only then */
    uint32_t records;   /* villagers with a record (fighting or downed) */
    uint32_t reserved;
    uint64_t dropped_on;   /* hits on a civilian, downed or untargetable villager that did not land */
    uint64_t dropped_by;   /* hits of a villager on the players' side that did not land */
    uint64_t clamped;      /* lethal hits left at 1 health (downings) */
    uint64_t floors;       /* health put back to 1 in Pre (and by set_health) */
    uint64_t backstops;    /* deaths the death boundary's backstop skipped */
    uint64_t downed_lost;  /* downings past the 1024 kept between two reads */
    char detail[192];      /* why off / not armed / no backstop, for a log line */
} KilnVillagerGuardStatus;

typedef struct KilnVillagerGuardApi {
    KilnServiceHeader header; /* { sizeof(KilnVillagerGuardApi), KILN_VILLAGER_GUARD_VERSION } */
    /* tick. A villager's mode and flags (KILN_VILLAGER_*). CIVILIAN with flags 0 drops his record. INVALID_ARGUMENT: no
     * entity, a mode past DOWNED; NOT_FOUND: not a villager with a combat body; UNAVAILABLE: the guard is off or not armed,
     * or FIGHTING without the death backstop (status.backstop 0); BUFFER_TOO_SMALL: 4096 records already (a civilian needs
     * none). */
    KilnResult(KILN_CALL* set_mode)(KilnEntity entity, uint32_t mode, uint32_t flags);
    /* any thread. His mode now (CIVILIAN without a record); *flags (optional) his flags. */
    uint32_t(KILN_CALL* mode)(KilnEntity entity, uint32_t* flags);
    /* tick. The downings since the last read, oldest first, at most `capacity`; returns how many were written. */
    uint32_t(KILN_CALL* read_downed)(KilnVillagerDowned* out, uint32_t capacity);
    /* any thread. */
    KilnResult(KILN_CALL* status)(KilnVillagerGuardStatus* out);
} KilnVillagerGuardApi;

#ifdef __cplusplus
static_assert(sizeof(KilnVillagerDowned) == 32, "KilnVillagerDowned layout (managed mirror: Kiln.Combat/VillagerGuard.cs)");
static_assert(sizeof(KilnVillagerGuardStatus) == 264, "KilnVillagerGuardStatus layout (managed mirror: Kiln.Combat/VillagerGuard.cs)");
}
#endif

#endif /* KILN_VILLAGER_GUARD_H */
