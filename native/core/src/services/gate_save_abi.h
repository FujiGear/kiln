/* SPDX-License-Identifier: MIT
 * kiln.internal.gate.records v1: the Gate's instance records saved with the world (G1b; DESIGN 2.5, gate_save.h), the core's
 * table for Kiln.Saves. Kiln-internal: no ABI promise, checked with layout_size and the build stamp.
 *  - Who: Kiln.Saves (managed). The managed host's KilnApi resolves no kiln.internal.* name (api.cpp), so kiln.saves
 *    (kiln-saves.dll, a Kiln service of the same build, which can) hands it over through its gate_records_table member
 *    (kiln_saves.h). It holds no game address and no lock primitive: save records in JSON and three callbacks.
 *  - Threads: the server's tick thread (Kiln.Saves' staging, load and pump). Calls are serialized; a host callback runs
 *    inside the call that made it (stage: persist; load and pump: match, owner_state).
 *  - Bundles travel as one JSON array of [scope, text] pairs: scope is what follows "gate/" in the kiln.saves scope
 *    ("creatureState", "worldState~1"), text the bundle exactly as stored (a bundle this build cannot read is passed back
 *    unchanged). */
#ifndef KILN_GATE_RECORDS_ABI_H
#define KILN_GATE_RECORDS_ABI_H
#include "services/kiln_gate.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_GATE_RECORDS_SERVICE "kiln.internal.gate.records"
#define KILN_GATE_RECORDS_VERSION 1u

/* KilnGateRecordsHost.match answers */
enum {
    KILN_GATE_RECORDS_MATCHED = 1,    /* *live names it now */
    KILN_GATE_RECORDS_WAITING = 2,    /* not found yet (entities stream in): asked again at the next pump */
    KILN_GATE_RECORDS_AWAY = 3,       /* known and not here now (a character not in game): not a miss */
    KILN_GATE_RECORDS_AMBIGUOUS = 4,  /* several candidates: never a guess */
    KILN_GATE_RECORDS_UNMATCHED = 5,  /* nothing of it here */
    KILN_GATE_RECORDS_NO_MATCHER = 6, /* this build cannot match this kind of key */
};
/* KilnGateRecordsHost.owner_state answers */
enum {
    KILN_GATE_RECORDS_OWNER_UNKNOWN = 0,   /* not a managed mod */
    KILN_GATE_RECORDS_OWNER_LOADED = 1,    /* running */
    KILN_GATE_RECORDS_OWNER_INSTALLED = 2, /* in the order but not running (failed, pending, faulted, unloaded) */
    KILN_GATE_RECORDS_OWNER_ABSENT = 3,    /* switched off with a .disabled file */
};
/* stage() flags */
enum { KILN_GATE_RECORDS_STAGE_AGAIN = 1u }; /* the text of the last stage, not a new one (a retry with a larger buffer) */

/* Kiln.Saves' side. Every pointer may be null (then: no persistent identity / NO_MATCHER / UNKNOWN). */
typedef struct KilnGateRecordsHost {
    uint32_t size, reserved; /* sizeof(KilnGateRecordsHost) */
    void* user;
    /* the persistent key text of a live key (KILN_OK); NOT_FOUND: it has no saved identity (session only);
     * BUFFER_TOO_SMALL with *len = needed */
    KilnResult(KILN_CALL* persist)(void* user, KilnStr registry, const KilnGateKey* live, char* buf, size_t cap,
                                   size_t* len);
    /* KILN_GATE_RECORDS_MATCHED (with *live) .. NO_MATCHER */
    uint32_t(KILN_CALL* match)(void* user, KilnStr registry, KilnStr key, KilnGateKey* live);
    /* KILN_GATE_RECORDS_OWNER_* of a managed mod id */
    uint32_t(KILN_CALL* owner_state)(void* user, KilnStr mod);
    /* review of G8p (appended; a host of 40 bytes has none): a live item key whose binder says it names nothing now
     * (KILN_GATE_KEY_GONE): KILN_GATE_KEY_AWAY while Kiln.Saves keeps the item's record waiting for it (its player left
     * with it), else KILN_GATE_KEY_GONE. Asked by the Gate core inside its own calls (a turn, a staging, a pump), on the
     * world's thread: it calls nothing of this table or the Gate */
    int32_t(KILN_CALL* key_away)(void* user, KilnStr registry, const KilnGateKey* key);
} KilnGateRecordsHost;

typedef struct KilnGateRecordsApi {
    KilnServiceHeader header; /* { sizeof(KilnGateRecordsApi), KILN_GATE_RECORDS_VERSION } */
    uint32_t layout_size;     /* sizeof(KilnGateRecordsApi) of the build */
    uint32_t reserved;
    /* Kiln.Saves' callbacks (copied); null removes them. */
    KilnResult(KILN_CALL* set_host)(const KilnGateRecordsHost* host);
    /* a world's generation was loaded: its gate/ bundles ([[scope, text], ...]; "[]" for none) and its revision */
    KilnResult(KILN_CALL* load)(KilnStr bundles, uint32_t revision);
    /* a staging: this generation's bundles ([[scope, text], ...]); BUFFER_TOO_SMALL with *len = needed (call again
     * with KILN_GATE_RECORDS_STAGE_AGAIN and a larger buffer) */
    KilnResult(KILN_CALL* stage)(uint32_t revision, uint32_t flags, char* buf, size_t cap, size_t* len);
    /* about once a second: waiting keys asked again, parked owners looked at again, the match window counted */
    KilnResult(KILN_CALL* pump)(void);
    /* the world closed (a hosted world): what was loaded goes */
    KilnResult(KILN_CALL* close)(void);
    /* what happened to the saved records of the load (adopted, parked, removed[], bundles kept) */
    KilnResult(KILN_CALL* report_json)(char* buf, size_t cap, size_t* len);
    /* the server's session ends (a stop: Kiln.Saves' ServerStopping handler, before the mods unload; the final save comes
     * after the unload): the Gate takes the mods' revokes from now as the session's end, not their removal, and the final
     * save stages their records as live (review of G1b) */
    KilnResult(KILN_CALL* session_end)(void);
    /* review of G8p: an item its player carried away is back as another entity (Kiln.Saves matched its record): the Gate's
     * cells of `from` (holds, journal rows) move to `to` at the server world's next turn. Any thread */
    KilnResult(KILN_CALL* rekey)(const KilnGateKey* from, const KilnGateKey* to);
} KilnGateRecordsApi;

#ifdef __cplusplus
}
static_assert(sizeof(void*) != 8 || sizeof(KilnGateRecordsHost) == 48, "kiln.internal.gate.records v1: KilnGateRecordsHost");
static_assert(sizeof(void*) != 8 || sizeof(KilnGateRecordsApi) == 80, "kiln.internal.gate.records v1: KilnGateRecordsApi");
#endif
#endif
