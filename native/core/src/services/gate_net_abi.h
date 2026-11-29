/* SPDX-License-Identifier: MIT
 * kiln.internal.gate.net v1: the Gate in multiplayer (G1b; DESIGN 2.6, 2.7, gate_net.h), the core's table for
 * Kiln.Network's channel kiln:gate. Kiln-internal: no ABI promise, checked with layout_size and the build stamp.
 *  - Who: Kiln.Network (managed). The managed host's KilnApi resolves no kiln.internal.* name (api.cpp), so kiln.net
 *    (kiln-saves.dll, a Kiln service of the same build, which can) hands it over through its gate_table member
 *    (kiln_saves.h), as it does kiln.internal.gate.records for Kiln.Saves. It holds no game address and no lock primitive.
 *  - A client: while the channel is open its Gate turns writes of server-owned fields into requests (the core's request
 *    sink), which Kiln.Network takes and sends (message 1); the server's answer completes the ticket; view updates
 *    (message 3) become the client Gate's views of the server's holds.
 *  - The server: a request a server-side mod accepted is queued under that mod's owner; each peer gets numbered view
 *    updates of the holds in its interest set, within a byte budget the caller keeps (4 KiB/s a peer).
 *  - Threads: the world's thread (the server's tick thread; a client's main thread). Calls are serialized. */
#ifndef KILN_GATE_NET_ABI_H
#define KILN_GATE_NET_ABI_H
#include "services/kiln_gate.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_GATE_NET_SERVICE "kiln.internal.gate.net"
#define KILN_GATE_NET_VERSION 1u

enum { KILN_GATE_NET_RESET = 1u }; /* view_next: start the peer over (a join, a reported loss) */

typedef struct KilnGateNetApi {
    KilnServiceHeader header; /* { sizeof(KilnGateNetApi), KILN_GATE_NET_VERSION } */
    uint32_t layout_size;     /* sizeof(KilnGateNetApi) of the build */
    uint32_t reserved;
    /* client: the channel to the server is open (1) or closed (0). Open, writes of server-owned fields become requests;
     * closed, they are refused gate:server_owned (and requests not sent yet are refused gate:no_channel) */
    KilnResult(KILN_CALL* client_channel)(uint32_t open);
    /* client: the requests waiting, as a JSON array of request texts (each a message 1 body), oldest first;
     * BUFFER_TOO_SMALL with *len = needed (nothing is taken) */
    KilnResult(KILN_CALL* take_requests)(char* buf, size_t cap, size_t* len);
    /* client: the server's answer to request `ticket` (message 2): KILN_GATE_APPLIED .. UNCERTAIN and its reason.
     * NOT_FOUND: not a request this game sent, or one answered already. A request sent and not answered when the channel
     * closes is completed UNCERTAIN (gate:uncertain): the server may have applied it */
    KilnResult(KILN_CALL* request_result)(uint64_t ticket, uint32_t outcome, KilnStr reason);
    /* client: a view update (message 3). INVALID_ARGUMENT with `why`: malformed or out of order (ask for a reset) */
    KilnResult(KILN_CALL* view_apply)(KilnStr update, char* why, size_t cap);
    /* client: the connection is gone: the server's views go */
    KilnResult(KILN_CALL* view_clear)(void);
    /* server: a request a server-side mod accepted, queued under that mod's owner with `source`
     * ("client:<steam id> via <mod>"): KILN_OK and *ticket; a refusal fills `why` (a stable token first) */
    KilnResult(KILN_CALL* accept)(KilnOwner accepting, KilnStr request, KilnStr source, uint64_t* ticket, char* why,
                                  size_t cap);
    /* server: a ticket's outcome now (KILN_GATE_QUEUED .. UNCERTAIN) and its reason */
    KilnResult(KILN_CALL* result)(uint64_t ticket, uint32_t* outcome, char* reason, size_t cap);
    /* server: the keys that have a hold ([[kind, a, b], ...]); *serial moves whenever the holds change */
    KilnResult(KILN_CALL* view_keys)(uint64_t* serial, char* buf, size_t cap, size_t* len);
    /* server: peer's next update for the keys in `interest` ([[kind, a, b], ...]), at most about `budget` bytes; *len 0:
     * nothing to send. BUFFER_TOO_SMALL with *len = needed: the update is kept and the next call returns it */
    KilnResult(KILN_CALL* view_next)(uint32_t peer, KilnStr interest, uint32_t budget, uint32_t flags, char* buf,
                                     size_t cap, size_t* len);
    /* server: the peer is gone */
    KilnResult(KILN_CALL* view_forget)(uint32_t peer);
    /* server: whether a client may ask the server for `ref` at all, before its mods see the request (review of G1b):
     * KILN_OK, or KILN_ERR_UNAVAILABLE with `why` (a stable token first): gate:client_owned for a field of a client-owned
     * kind (it lives in each client's own Gate: the client's mods write it there). A ref this Gate does not resolve is
     * not refused here: the mods' decision and the core's write say what happens to it */
    KilnResult(KILN_CALL* check)(KilnStr ref, char* why, size_t cap);
} KilnGateNetApi;

#ifdef __cplusplus
}
static_assert(sizeof(void*) != 8 || sizeof(KilnGateNetApi) == 104, "kiln.internal.gate.net v1: KilnGateNetApi");
#endif
#endif
