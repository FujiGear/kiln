/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.world.aitarget v1 (0.2.0-dev.32.2, ai.target step 4): Kiln's own writers of a creature's combat target
 * (kiln.combat's shelter, kiln.creatures' PreferTarget) go through kiln.world's frame ai.target binder (gate_ai_target.h) instead of writing
 * DynamicAggro / SelectedTargets themselves. A call submits a binder-internal operation: one coordinated tracked write
 * of both components (after the game's programs of the coming step, in the binder's share and per-creature order of the
 * Gate's frame writes) that re-evaluates the bytes it finds then, records what it actually changed under
 * frame[e:<creature>].ai.target (the field's effect journal), and tells the Gate (a ONCE note per claim owner, removal
 * KEEP: the writer's service ends its claims itself) only once it applied. The policy (who is sheltered, which creature
 * is an enemy) stays the caller's.
 * Published by kiln-world.dll; resolved through the KilnApi of kiln/services DLLs only (the core's kiln.internal. rule).
 * A consumer takes the table only with header.version == KILN_WORLD_AITARGET_INTERNAL_VERSION and header.size covering
 * what it calls; without it the caller's feature is off (its row says why), never a raw write.
 */
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"

#define KILN_WORLD_AITARGET_INTERNAL_SERVICE "kiln.internal.world.aitarget"
#define KILN_WORLD_AITARGET_INTERNAL_VERSION 1u

extern "C" {

/* One claim of a forget: a shelter hold (the calling service's handle) and its owner. Several holds on one player share
 * the one physical forget effect; none of them is its "first" owner. */
typedef struct KilnAiTargetClaim {
    uint64_t hold;
    KilnOwner owner;
} KilnAiTargetClaim;

/* An entity a creature forgets, with the claims that ask it (borrowed for the call). */
typedef struct KilnAiTargetSheltered {
    KilnEntity entity;
    uint32_t claim_count;
    const KilnAiTargetClaim* claims;
} KilnAiTargetSheltered;

/* What one forget did when it ran (status: KILN_WORLD_WRITE_*; DONE or UNCHANGED: it applied). */
typedef struct KilnAiTargetForgetResult {
    uint32_t size;        /* sizeof(KilnAiTargetForgetResult) (24) */
    uint32_t status;      /* KILN_WORLD_WRITE_* of the coordinated write */
    KilnEntity creature;
    uint32_t slots;       /* DynamicAggro slots reset (as the game resets one: the AggroTarget zeroed, its path query's next check 0) */
    KilnEntity dropped;   /* the selection it dropped (target none, counter + 1, flags 0, next change allowed now); 0: none */
    KilnEntity kept;      /* a forgotten entity it kept selected because the switch timer holds it ("never"); 0: none */
} KilnAiTargetForgetResult;
typedef void(KILN_CALL* KilnAiTargetForgetFn)(const KilnAiTargetForgetResult* result, void* user);

typedef struct KilnWorldAiTargetInternalApi {
    KilnServiceHeader header; /* { sizeof(KilnWorldAiTargetInternalApi), KILN_WORLD_AITARGET_INTERNAL_VERSION } */
    /* Any thread: can the binder apply an operation now? KILN_OK; else KILN_ERR_UNAVAILABLE and why (NUL-terminated, may
     * be cut at cap): no Gate, the early declaration of both components refused, or their tracked writes not READY */
    KilnResult(KILN_CALL* ready)(char* why, size_t cap);
    /* Tick thread (the server world's, outside an ECS program): `creature` forgets `entities`. When it runs, every
     * DynamicAggro slot that names one of them, by a claim still live then, is reset, and a selection that names one is
     * dropped unless the switch timer holds it ("never": a preference or a Gate pin keeps its target). Nothing is reset
     * for an entity whose claims all ended before it ran. One record per creature under frame[e:<creature>].ai.target
     * carries the shared claims; it is never rolled back (forgotten threat is not restored). `service`: the caller's owner
     * (its hold ids' namespace). `done` (optional) gets the result once, on the tick thread in a later Pre, unless the world
     * changed first. KILN_ERR_UNAVAILABLE: not ready (see ready); KILN_ERR_NOT_FOUND: no such creature;
     * KILN_ERR_WRONG_THREAD; KILN_ERR_BUFFER_TOO_SMALL: the binder's queue is full */
    KilnResult(KILN_CALL* forget)(KilnOwner service, KilnEntity creature, const KilnAiTargetSheltered* entities,
                                  uint32_t count, KilnStr source, KilnAiTargetForgetFn done, void* user);
    /* Tick thread: these claims (`service`'s hold ids) ended. A forget that has not run yet no longer forgets for them; the
     * records they share drop them, and a record whose last claim ended is closed ("released"). Writes nothing: an ended
     * shelter is not "target none", and forgotten threat is not restored. Unknown ids are ignored */
    KilnResult(KILN_CALL* forget_release)(KilnOwner service, const uint64_t* holds, uint32_t count);
    /* Tick thread: `owner` (the mod that called PreferTarget, not the calling service) prefers `target` for `creature`:
     * one claim per owner, the binder's from now on. When the bytes are not as it asks, a work selects `target` (the game's
     * transition: counter + 1, flags 0) unless a Gate pin of frame[e:<creature>].ai.target composes the selection, and arms
     * the switch timer ("never"), in the coming step; it runs only while the claim is still the owner's, for the same
     * destination entity. Call it again to reassert (cheap when nothing is to change). Its applied change is noted under
     * `owner` (KEEP). KILN_ERR_NOT_FOUND: no such creature or target; KILN_ERR_UNAVAILABLE: not ready */
    KilnResult(KILN_CALL* prefer)(KilnOwner owner, KilnEntity creature, KilnEntity target, KilnStr source);
    /* Tick thread: `owner`'s preference for `creature` ends (expiry, release, the owner's removal). The claim goes now;
     * the selection stays as it is (never "target none"). The last claim (no other preference, no Gate pin) releases the
     * switch timer ("now") in the coming step, while it is still the preferences' "never". Unknown claims: KILN_OK */
    KilnResult(KILN_CALL* prefer_release)(KilnOwner owner, KilnEntity creature, KilnStr source);
} KilnWorldAiTargetInternalApi;

}  // extern "C"

static_assert(sizeof(KilnAiTargetClaim) == 16 && sizeof(KilnAiTargetSheltered) == 16 &&
                  offsetof(KilnAiTargetSheltered, claims) == 8 && sizeof(KilnAiTargetForgetResult) == 24,
              "kiln.internal.world.aitarget v1 records (Kiln-internal)");
static_assert(sizeof(KilnWorldAiTargetInternalApi) == 48 && offsetof(KilnWorldAiTargetInternalApi, ready) == 8 &&
                  offsetof(KilnWorldAiTargetInternalApi, forget) == 16 &&
                  offsetof(KilnWorldAiTargetInternalApi, forget_release) == 24 &&
                  offsetof(KilnWorldAiTargetInternalApi, prefer) == 32 &&
                  offsetof(KilnWorldAiTargetInternalApi, prefer_release) == 40,
              "kiln.internal.world.aitarget v1 (Kiln-internal; checked with the build stamp, not an ABI promise)");
