/* SPDX-License-Identifier: MIT
 * kiln.jump v1: synchronous selection of a candidate keen::actor::JumpType (uint8, values 0..19).
 * Published by kiln-players.dll. Runs on the game's job thread, in the server world AND the client's prediction
 * world (a host has both). Handlers must be fast, deterministic and replay-safe: no blocking, awaiting, tick-thread-only
 * APIs, retained call pointers or unconditional persistent side effects. A prediction replay may select again.
 * A mod changing jumps needs the same mod/version/configuration on server and clients.
 *
 * Only chosen is writable. Each listener sees the previous accepted choice in registration order. A value outside
 * 0..19 is ignored and counted in refused; a fault preserves the value from before that listener, counts a fault and
 * continues with the next listener. This changes a candidate type, not jump permission: the game's costs, validation
 * and fallback still apply. The game's result status is never changed. No listeners means passthrough.
 *
 * Entity comes from world/CurrentEntityId on the ProgramContext stored in the chooser context's first pointer;
 * 0 means the engine reports no current entity. World comes from that context's job storage kind, NOT the process
 * side: 0 authority, 1 prediction. An unreadable context or another storage kind is left alone (never guessed).
 *
 * listen/unlisten/status: any thread. An owner's listeners go when its owner is revoked. Removal stops future
 * admissions, not a callback already in flight: keep its user data alive until that callback has returned.
 */
#ifndef KILN_JUMP_H
#define KILN_JUMP_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_JUMP_SERVICE "kiln.jump"
#define KILN_JUMP_VERSION 1u

enum { KILN_JUMP_WORLD_SERVER = 0, KILN_JUMP_WORLD_PREDICTION = 1 };

typedef struct KilnJumpChoice {
    uint32_t size;       /* sizeof(KilnJumpChoice) */
    KilnEntity entity;   /* read-only: the current entity, 0 if none */
    uint8_t world;       /* read-only: KILN_JUMP_WORLD_* */
    uint8_t original;    /* read-only: the game's candidate, unchanged across listeners */
    uint8_t chosen;      /* writable: 0..19 (raw JumpType, NOT a PlayerStateId) */
    uint8_t reserved;
} KilnJumpChoice;

typedef void(KILN_CALL* KilnJumpFn)(KilnJumpChoice* choice, void* user);

typedef struct KilnJumpStatus {
    uint32_t size;       /* caller sets sizeof(KilnJumpStatus) */
    uint8_t available;   /* signature, context helpers and owner cleanup resolved */
    uint8_t installed;   /* the return-site mid-hook was installed */
    uint16_t reserved;
    uint32_t listeners;  /* currently registered */
    uint64_t calls;      /* choices dispatched with a nonempty listener snapshot */
    uint64_t changed;    /* choices whose final type differed and was written back */
    uint64_t refused;    /* listener answers outside 0..19 */
    uint64_t faults;     /* listener faults or unreadable hook context/result */
    char reason[128];    /* NUL-terminated; empty when installed, otherwise why it is off */
} KilnJumpStatus;

typedef struct KilnJumpApi {
    KilnServiceHeader header; /* { sizeof(KilnJumpApi), KILN_JUMP_VERSION } */
    /* fn and out are required. UNAVAILABLE: no installed hook/safe owner cleanup; REVOKED: owner is gone. */
    KilnResult(KILN_CALL* listen)(KilnOwner owner, KilnJumpFn fn, void* user, KilnHandle* out);
    KilnResult(KILN_CALL* unlisten)(KilnHandle handle); /* NOT_FOUND for a removed/unknown handle */
    KilnResult(KILN_CALL* status)(KilnJumpStatus* out);
} KilnJumpApi;

#ifdef __cplusplus
}
#endif
#endif /* KILN_JUMP_H */
