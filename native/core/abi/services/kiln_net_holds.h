/* SPDX-License-Identifier: MIT */
/*
 * kiln.net.holds v1 (since 0.2.0-dev.32.16): one entity held back from chosen players' games. Published by kiln-net.dll
 * (net.cpp, holds.h) in a process that serves a world (a dedicated server, a host). docs/kiln/services/network.md,
 * "Entity holds"; the game's side in docs/re/network.md, "Withholding" and "Entity holds".
 *
 * A held entity, and every entity whose parent chain reaches it (up to 8 parents: an altar's level visuals and map
 * marker are its children), stays out of the replication queue of every player's game except the local machine's
 * (a host's own game) and the games of the players in `seen_by`. Mechanism: the same hook of the game's only queue
 * push (sigdb net/ReplicationEnqueue, feature net.withhold) that keeps Kiln-only templates from games without Kiln; an
 * entity is checked when the game queues it for a player (it becomes relevant, or it changes). What the hook kept back is
 * remembered per player and queued again, from that player's own replication job, once nothing keeps it any more (the
 * hold let go, the player added to `seen_by`). Players who join later are held from it too.
 * Limits: a game that already has the entity when the hold begins keeps its copy until the entity leaves that player's
 * relevance (or the player joins again): the hold stops updates, it sends no destroy. The ids are the world's; when the
 * entity is destroyed its id can name a later entity, so release the hold when it goes.
 *
 * Threads: hold(), release() and status() on the tick thread. KILN_ERR_UNAVAILABLE: the queue hook is not in (feature
 * net.withhold off on this build, or this process serves no world); KILN_ERR_BUFFER_TOO_SMALL: KILN_NET_HOLDS_MAX entities
 * are held already; KILN_ERR_INVALID_ARGUMENT: entity 0, more than KILN_NET_HOLDS_SEEN_MAX players or a null list with a
 * count; KILN_ERR_NOT_FOUND (release): the entity is not held.
 * Capability: net.entity_hold (Kiln.Network's row; managed API NetEntityHolds).
 */
#ifndef KILN_NET_HOLDS_H
#define KILN_NET_HOLDS_H

#include "../kiln_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KILN_NET_HOLDS_SERVICE "kiln.net.holds"
#define KILN_NET_HOLDS_VERSION 1u
#define KILN_NET_HOLDS_MAX 1024u    /* entities held at once (kiln-game-value: not a game value: Kiln's own bound) */
#define KILN_NET_HOLDS_SEEN_MAX 64u /* players in one hold's seen_by (kiln-game-value: not a game value: Kiln's own bound) */

typedef struct KilnNetHoldsStatus {
    uint32_t size;        /* set to sizeof(KilnNetHoldsStatus) before calling */
    uint32_t available;   /* 1: holds keep entities out of players' games here */
    uint32_t entities;    /* entities held now */
    uint32_t held_slots;  /* player slots a hold keeps something from now (bit = slot) */
    uint64_t kept;        /* queue pushes a hold kept back so far */
    uint64_t sent_later;  /* kept-back entities queued again once nothing kept them */
    char detail[160];     /* why not available, in words, NUL-terminated; "" when available */
} KilnNetHoldsStatus;

typedef struct KilnNetHoldsApi {
    KilnServiceHeader header; /* { sizeof(KilnNetHoldsApi), KILN_NET_HOLDS_VERSION } */
    KilnResult(KILN_CALL* status)(KilnNetHoldsStatus* out);
    /* Holds `entity` back from every player's game but the local machine's and those of `seen_by` (player entities;
     * count 0: from every other game). Replaces an earlier hold of the same entity. */
    KilnResult(KILN_CALL* hold)(KilnEntity entity, const KilnEntity* seen_by, uint32_t count);
    /* Lets `entity` go: the games it was kept from get it queued again (when it is still relevant to them). */
    KilnResult(KILN_CALL* release)(KilnEntity entity);
} KilnNetHoldsApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnNetHoldsStatus) == 192, "kiln_net_holds.h: KilnNetHoldsStatus v1 size");
static_assert(offsetof(KilnNetHoldsApi, status) == 8, "kiln_net_holds.h: v1 layout");
static_assert(sizeof(KilnNetHoldsApi) == 8 + 3 * sizeof(void*), "kiln_net_holds.h: v1 size");
#endif
#endif
