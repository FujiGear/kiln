/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.worldstate v1 (0.2.0-dev.32 round 3, lane G9): the parts of the Gate's worldState kind
 * (docs/kiln/services/worldstate.md). The Gate takes one binder kind per registry, and worldState's fields live in several
 * services (kiln.time: the clock and the weather; kiln.settings: the world settings; kiln.knowledge: the flame level;
 * actions of kiln.spawn, kiln.build, kiln.items, kiln.markers). kiln-time.dll registers the one kind with every field of
 * schema/registry/worldState.json (gate_schema.g.h) and publishes this table; each service attaches the part it serves.
 * A field no attached part serves answers gate:no_binder (its service is not loaded), never a guess.
 *
 *  - attach(service, part): the part serves every worldState field whose name starts with part->prefix ("settings.") or
 *    equals it ("flameLevel"); for each, bind(name) gives the part's own id, or KILN_ERR_NOT_FOUND (the field stays
 *    unserved). One part per field: a second part asking for a served field is refused (KILN_ERR_INVALID_ARGUMENT).
 *    detach (or the service's revoke) unserves its fields. Any thread.
 *  - read/write/action run where the Gate calls the kind: the server world's thread, at the Gate turn (Pre) or the hold
 *    point; write gets the Gate's KilnGateBindWrite with `field` replaced by the part's id, and answers as a binder does
 *    (APPLIED, REFUSED with a gate: token, PENDING then complete()). A part never calls the Gate's public write/hold while
 *    holding its own lock (gate_internal.h's rule).
 *  - note/foreign: a part's own writes (an old API's write for its caller: KILN_GATE_ONCE, KILN_GATE_ACTION) and another
 *    writer's change of a field (the game: who "game"), forwarded to kiln.internal.gate with the world's key. Any thread.
 *    note/noted with owner 0 (an old member's caller that names none) count under the service whose part serves the
 *    field (kiln-time's own when none does); a part passes its own service owner for such a caller.
 *  - complete: a PENDING write's answer (kiln.internal.gate complete). Any thread.
 *  - actions (worldState's spawn, destroy, build, terrain: KILN_GATE_F_ACTION fields, lane G10's framework): the hub keeps
 *    the kind's kiln::gate::actions::Table; a part that serves an action field answers action() with the arguments already
 *    checked against the schema (w->json; an optional one sent as null is left out), a receipt (a JSON object text) in
 *    `receipt`, and out->outcome APPLIED, REFUSED, DROPPED (out->reason, a gate: token first) or PENDING (later:
 *    action_done). noted(): an old API performed the action
 *    itself for its caller (Spawn.Spawn, Build.PlaceProp, ...): counted per (action, mod) in the Gate's records and
 *    Conflicts, nothing queued, nothing journaled (lane G10's freeze rule). */
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_content.h"
#include "services/kiln_gate.h"
#include "../../../core/src/gate_internal.h"

#define KILN_WORLDSTATE_INTERNAL_SERVICE "kiln.internal.worldstate"
#define KILN_WORLDSTATE_INTERNAL_VERSION 1u

extern "C" {

/* KilnWorldStatePart.flags */
enum { KILN_WORLDSTATE_PART_READ_ANY_THREAD = 1u << 0 /* read() may run on any thread */ };

typedef struct KilnWorldStatePart {
    uint32_t size;          /* sizeof(KilnWorldStatePart) (80) */
    uint32_t flags;         /* KILN_WORLDSTATE_PART_* */
    KilnStr prefix;         /* "settings." (a prefix ends with '.') or one field's name ("flameLevel") */
    KilnStr label;          /* the service, for refusals and kiln.log ("kiln.settings") */
    void* user;
    KilnResult(KILN_CALL* bind)(void* user, KilnStr field, uint32_t* out_id);
    KilnResult(KILN_CALL* read)(void* user, uint32_t id, KilnContentValue* out);
    KilnResult(KILN_CALL* write)(void* user, uint32_t id, const KilnGateBindWrite* w, KilnGateResult* out);
    /* actions only (NULL for a part without any) */
    KilnResult(KILN_CALL* action)(void* user, uint32_t id, const KilnGateBindWrite* w, char* receipt, size_t cap,
                                  KilnGateResult* out);
} KilnWorldStatePart;

typedef struct KilnWorldStateApi {
    KilnServiceHeader header; /* { sizeof(KilnWorldStateApi), KILN_WORLDSTATE_INTERNAL_VERSION } */
    uint32_t part_size;       /* sizeof(KilnWorldStatePart) of this build */
    uint32_t reserved;
    KilnResult(KILN_CALL* attach)(KilnOwner service, const KilnWorldStatePart* part, KilnHandle* out);
    KilnResult(KILN_CALL* detach)(KilnOwner service, KilnHandle part);
    /* a worldState field by name: its index + 1 in the kind (0: no such field) */
    uint32_t(KILN_CALL* field)(KilnStr name);
    /* kiln.internal.gate note / foreign / complete for a field of this kind (index + 1 as field() gives it) */
    KilnResult(KILN_CALL* note)(KilnOwner owner, uint32_t field, const KilnContentValue* before, const KilnContentValue* after,
                                uint32_t kind, KilnStr source);
    KilnResult(KILN_CALL* foreign)(uint32_t field, const KilnContentValue* now, KilnStr who);
    KilnResult(KILN_CALL* complete)(uint64_t ticket, const KilnGateResult* result);
    /* an action an old API performed itself (field: the action's index + 1 as field() gives it; arguments and receipt:
     * JSON object texts, may be empty). Any thread */
    KilnResult(KILN_CALL* noted)(KilnOwner owner, uint32_t field, KilnStr arguments, KilnStr receipt, KilnStr source);
    /* a PENDING action's answer (outcome KILN_GATE_APPLIED / REFUSED / DROPPED). Any thread */
    KilnResult(KILN_CALL* action_done)(uint64_t ticket, uint32_t field, KilnOwner owner, uint32_t outcome, KilnStr receipt,
                                       KilnStr reason);
} KilnWorldStateApi;

}  // extern "C"

// A game value stored as a float32 (a settings factor, the clock's speed) as the Gate reads it: the shortest decimal that
// gives the same float back (1.7f reads 1.7, not 1.70000004768). Without it a hold of 1.7 would read back as a change every
// step (a game change in the journal, a write per check). Pure.
#include <cstdio>
#include <cstdlib>
#include <cmath>
inline double kiln_worldstate_float_value(float f) {
    if (!std::isfinite(f)) return static_cast<double>(f);
    char buf[32];
    for (int p = 6; p <= 9; ++p) {
        std::snprintf(buf, sizeof buf, "%.*g", p, static_cast<double>(f));
        const double d = std::strtod(buf, nullptr);
        if (static_cast<float>(d) == f) return d;
    }
    return static_cast<double>(f);
}

static_assert(sizeof(KilnWorldStatePart) == 80 && offsetof(KilnWorldStatePart, prefix) == 8 &&
                  offsetof(KilnWorldStatePart, label) == 24 && offsetof(KilnWorldStatePart, user) == 40 &&
                  offsetof(KilnWorldStatePart, bind) == 48 && offsetof(KilnWorldStatePart, action) == 72,
              "KilnWorldStatePart v1 (Kiln-internal)");
static_assert(sizeof(KilnWorldStateApi) == 80 && offsetof(KilnWorldStateApi, part_size) == 8 &&
                  offsetof(KilnWorldStateApi, attach) == 16 && offsetof(KilnWorldStateApi, complete) == 56 &&
                  offsetof(KilnWorldStateApi, noted) == 64 && offsetof(KilnWorldStateApi, action_done) == 72,
              "kiln.internal.worldstate v1 (Kiln-internal)");
