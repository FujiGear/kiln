/* SPDX-License-Identifier: MIT
 * kiln.gameplay.protect v1 (Kiln 0.2.0-dev.31.33, mod API 0.2.30): what an interaction's host is, zone kinds, and
 * protected objects. Published by kiln.gameplay next to its own table; the events it adds (TRANSFER, CONTAINER_OP,
 * ALTAR) and the event fields host_kind / object are in kiln_gameplay.h. Evidence: docs/re/admin-protect.md sections 2
 * and 3. Usage: docs/kiln/services/gameplay.md ("Protected objects", "What is interacted with").
 *
 * Kinds: KILN_GAMEPLAY_KIND_* by Kiln's own rules over the host's components (kiln_gameplay.h lists each rule). A zone's
 * kinds limit its INTERACT, LOOT and TRANSFER denies to hosts of those kinds (default all; zone_kinds).
 *
 * Protected objects: one entity (a chest, door, station, altar, bed, switch...) whose denied actions are refused,
 * natively, to every player not allowed (its owners by SteamID64, and admins unless the object says otherwise), before
 * any zone or subscriber: the event arrives with F_CANCELED | F_DENIED and object = the protection's id (a subscriber
 * may ALLOW it, as for zones). Order: objects, then zones, then subscribers.
 *  - DENY_INTERACT: interaction offers of the entity; DENY_LOOT: loot interactions of it; DENY_CRAFT (and INTERACT on a
 *    station): crafts at it; DENY_TRANSFER: item moves into or out of it (both directions, quick stack and move all
 *    included; with slots, only moves that touch those slots of it, and a move into it where the game picks the slot),
 *    a Destroy of its stacks, sorting it, switching its area deposit, its upgrade, and the game's area deposit into it
 *    (kiln.items' quick-stack hook, while anything denies Transfer); DENY_ALTAR: Flame Altar actions on it; DENY_BREAK: picking the prop up (the building core's PickUpProp,
 *    which needs the build hooks as a zone's BREAK does); DENY_STATION (since 0.2.0-dev.32.17): the station's buttons
 *    (select / resume, use-all, stop, fill from chests, water), refused by the managed Kiln.Blocks (host_denies). Moves
 *    between a player's own inventories are never refused.
 *  - A protected entity that is destroyed, or whose id comes back with another template, makes the object inactive
 *    (checked every 25 steps); the server world stopping makes every object inactive. An interaction with a
 *    sub-entity of a protected entity (a bed's lie point) counts as one with the entity. Inactive objects deny nothing and stay until
 *    removed. A prop comes back with a new entity id after a restart: find it again and protect it again.
 * Threads: tick thread, except status and kind_of's cache-free answer (any thread for status only). The building hook
 * reads an immutable snapshot. The table only grows at the end; check header.size. */
#ifndef KILN_GAMEPLAY_PROTECT_H
#define KILN_GAMEPLAY_PROTECT_H
#include "kiln_gameplay.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_GAMEPLAY_PROTECT_SERVICE "kiln.gameplay.protect"
#define KILN_GAMEPLAY_PROTECT_VERSION 1u
#define KILN_GAMEPLAY_PROTECT_MAX_OBJECTS 4096u

/* KilnGameplayObject.flags */
enum {
    KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS = 0x01u, /* players with the game's admin bit are allowed */
};

typedef struct KilnGameplayObject {
    uint32_t size;                     /* sizeof(KilnGameplayObject) */
    KilnEntity entity;                 /* not a player (1..1023 are refused) */
    uint32_t deny;                     /* KILN_GAMEPLAY_DENY_INTERACT | LOOT | TRANSFER | BREAK | ALTAR | CRAFT | STATION */
    uint32_t flags;                    /* KILN_GAMEPLAY_OBJECT_* */
    const uint64_t* allowed_steam_ids; /* the owners (copied) */
    uint32_t allowed_count;
    uint32_t slot_count;               /* TRANSFER only: the protected slots (0-based over the entity's inventories); */
    const uint32_t* slots;             /* slot_count 0 = every slot (copied) */
    KilnStr name;                      /* copied, at most 128 bytes */
} KilnGameplayObject;

typedef struct KilnGameplayProtectStatus {
    uint32_t size;          /* set to sizeof(KilnGameplayProtectStatus) before calling */
    uint8_t transfer;       /* 1: item moves are read (sigdb gameplay.transfer) */
    uint8_t container_ops;  /* 1: sort / area deposit / upgrade are read (gameplay.container_ops) */
    uint8_t altar_actions;  /* 1: Flame Altar actions are read (gameplay.altar_actions) */
    uint8_t kinds;          /* 1: host kinds are computed (gameplay.kinds) */
    uint8_t objects;        /* 1: object protections work (components readable) */
    uint8_t objects_client; /* 0 in v1: a Kiln client does not show a protected object's prompt as locked yet */
    uint8_t ranked_zones;   /* 1: zone flag KILN_GAMEPLAY_ZONE_SMALLEST_WINS is honoured (since 0.2.0-dev.32.16; 0 before) */
    uint8_t reserved[1];
    uint32_t object_count;  /* protections registered */
    uint32_t object_active; /* of those, active */
    uint64_t transfers_seen, transfers_canceled;
    uint64_t ops_seen, ops_canceled;
    uint64_t altar_seen, altar_canceled;
    uint64_t object_denied; /* actions an object refused */
    char reason[256];       /* why a part is 0, "" when none, NUL-terminated */
} KilnGameplayProtectStatus;

typedef struct KilnGameplayProtectApi {
    KilnServiceHeader header; /* { sizeof(KilnGameplayProtectApi), KILN_GAMEPLAY_PROTECT_VERSION } */

    /* Limits zone `zone_id`'s INTERACT, LOOT and TRANSFER denies to hosts of `kinds` (KILN_GAMEPLAY_KIND_*; ALL =
     * every host, the default). Tick thread. NOT_FOUND: no such zone. */
    KilnResult(KILN_CALL* zone_kinds)(uint32_t zone_id, uint32_t kinds);
    /* Protects one object, owned by `owner`. *out_id never 0. INVALID_ARGUMENT: a player, entity 0, an unknown deny bit
     * or none, too many owners (4096) or slots (512). NOT_FOUND: no such entity now. BUFFER_TOO_SMALL: 4096 objects.
     * UNAVAILABLE: DENY_BREAK and the build hooks are not in (as zone_add; the reason is in gameplay's build status),
     * or object protection is off on this build. Tick thread. */
    KilnResult(KILN_CALL* object_add)(KilnOwner owner, const KilnGameplayObject* object, uint32_t* out_id);
    /* Replaces a protection (same entity rules). The object becomes active again if its entity exists. */
    KilnResult(KILN_CALL* object_update)(uint32_t id, const KilnGameplayObject* object);
    KilnResult(KILN_CALL* object_remove)(uint32_t id);
    /* Would `action` (one KILN_GAMEPLAY_DENY_* bit) by `player` on `entity` be refused by an object? `slot` = the slot
     * a TRANSFER touches (0xFFFFFFFF = unknown). *out_id = the object. Uses the player list of the last Pre. Tick. */
    bool(KILN_CALL* object_denies)(KilnEntity player, KilnEntity entity, uint32_t action, uint32_t slot, uint32_t* out_id);
    /* 1: the protection is active; 0: inactive (its entity is gone) or no such id. Tick thread. */
    uint32_t(KILN_CALL* object_active)(uint32_t id);
    /* KILN_GAMEPLAY_KIND_* of an entity (NONE for a player or an entity with no offer that fits no kind). Tick thread. */
    uint32_t(KILN_CALL* kind_of)(KilnEntity entity);
    /* Any thread. */
    KilnResult(KILN_CALL* status)(KilnGameplayProtectStatus* out);

    /* --- since 0.2.0-dev.32.17: check header.size --- */
    /* Would `action` (one KILN_GAMEPLAY_DENY_* bit) by `player` on the host entity `host` be refused, the way kiln.gameplay
     * refuses an interaction with it: a protected object first (the host, or the entity it is part of: a bed's lie
     * point), then the zones at the host's position (limited to the host's kind where a zone's zone_kinds says so). True
     * with *out_object (the protection's id) or *out_zone (the zone's id) set, the other 0. A host with no position is
     * checked against objects only. Uses the player list of the last Pre. Tick thread (false off it). kiln.ui.entitycheck
     * asks it with INTERACT before a Kiln entity screen opens; Kiln.Blocks with STATION for a station button. */
    bool(KILN_CALL* host_denies)(KilnEntity player, KilnEntity host, uint32_t action, uint32_t* out_object,
                                 uint32_t* out_zone);
    /* The bits of `actions` (KILN_GAMEPLAY_DENY_*) that some zone or some protected object denies now (to anyone): a
     * producer that must hold an input to refuse it asks whether anything could refuse it. Tick thread (0 off it). */
    uint32_t(KILN_CALL* denies_any)(uint32_t actions);
} KilnGameplayProtectApi;

#ifdef __cplusplus
static_assert(sizeof(KilnGameplayObject) == 56, "KilnGameplayObject layout");
static_assert(sizeof(KilnGameplayProtectStatus) == 336, "KilnGameplayProtectStatus layout");
static_assert(sizeof(KilnGameplayProtectApi) == 8 + 10 * sizeof(void*), "KilnGameplayProtectApi layout");
}
#endif
#endif
