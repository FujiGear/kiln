/* SPDX-License-Identifier: MIT
 * kiln.map.actions v1 (kiln-core): owner-scoped server map actions. No registration-count limit.
 * No game memory is read. Managed Kiln.Map propagates declarations and serves authenticated requests.
 * Register/remove/visit: any thread. Dispatch: current server world's tick thread only.
 * Strings are UTF-8; borrowed only for the duration of a call. Every declaration has a non-null display_name
 * (the supplied label, else its readable id). Owner retirement removes its declarations; a fault disables the action.
 * Capability: kiln.map.actions (both sides). Actual gestures require kiln.map and kiln.ui.input on the client.
 */
#ifndef KILN_MAP_ACTIONS_H
#define KILN_MAP_ACTIONS_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KILN_MAP_ACTIONS_SERVICE "kiln.map.actions"
#define KILN_MAP_ACTIONS_VERSION 1u

typedef struct KilnMapActionSpec {
    uint32_t size, hold_ms; /* 0: no hold; the caller chooses gesture policy */
    KilnStr id, display_name; /* id: 1..48 ASCII letters/digits/_ . - : (kiln:map's wire field) */
} KilnMapActionSpec;
typedef struct KilnMapActionDeclaration {
    uint32_t size, hold_ms;
    KilnOwner owner;
    KilnStr owner_id, id, display_name;
} KilnMapActionDeclaration;
typedef struct KilnMapActionRequest {
    uint32_t size, player;
    uint64_t account;
    double x, z; /* finite world metres; server policy remains the handler's */
} KilnMapActionRequest;
typedef void(KILN_CALL* KilnMapActionFn)(const KilnMapActionRequest* request, void* user);
typedef void(KILN_CALL* KilnMapActionVisitFn)(const KilnMapActionDeclaration* declaration, void* user);
typedef struct KilnMapActionsApi {
    KilnServiceHeader header;
    /* Add or replace only this owner's id. INVALID_ARGUMENT: null/short spec, bad id/callback/owner.
     * REVOKED: retired owner; INTERNAL: allocation failure. Strings copied before returning. */
    KilnResult(KILN_CALL* set)(KilnOwner owner, const KilnMapActionSpec* spec, KilnMapActionFn fn, void* user);
    /* NOT_FOUND: no such action owned by this owner. */
    KilnResult(KILN_CALL* remove)(KilnOwner owner, KilnStr id);
    /* Immutable declaration snapshot in registration order, callbacks outside registry lock, with its revision.
     * revision must be non-null; visit may be null to read revision alone. Faulted visitor: INTERNAL. */
    KilnResult(KILN_CALL* visit)(KilnMapActionVisitFn fn, void* user, uint64_t* revision);
    /* Trusted host bridge, not a network endpoint. Identity MUST come from the authenticated connection, never
     * the request payload. Checks live owner/id, current server thread/world, nonzero player and finite position.
     * NOT_FOUND: removed/disabled action; WRONG_THREAD / UNAVAILABLE: no server thread/world. Callback guarded;
     * a fault returns INTERNAL and removes only that registration. No deferred callback. */
    KilnResult(KILN_CALL* dispatch)(KilnOwner owner, KilnStr id, const KilnMapActionRequest* request);
} KilnMapActionsApi;
#ifdef __cplusplus
}
static_assert(sizeof(KilnMapActionSpec) == 40 && sizeof(KilnMapActionDeclaration) == 64);
static_assert(sizeof(KilnMapActionRequest) == 32 && sizeof(KilnMapActionsApi) == 40);
#endif
#endif
