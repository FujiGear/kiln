/* SPDX-License-Identifier: MIT
 * kiln.loot v1: synchronous edits to a newly generated opened-container/body random-loot context.
 * Published by kiln-content.dll. Server world only, including a host's server world; never client/prediction worlds.
 * Runs on a game JOB thread inside the interaction program, only when NEW random loot is generated, not when an
 * already-generated inventory is reopened, and not for destruction loot or autonomous pickup-spawner loot.
 * Kiln's randomLoot registry has already applied before the game builds this final context. The item's own level
 * range still clamps the result later. Handlers must be fast: no blocking, awaiting, tick-thread APIs or retained
 * call pointers. Source is the actual rolling container/body, not necessarily its original dead enemy.
 * Opener is the actual guest entity: it can be a villager or 0 (unknown), not necessarily a player.
 *
 * Only the four floats are writable. Each listener sees the previous accepted values in registration order. A
 * non-finite answer is ignored as a whole and counts in refused. A fault preserves all values from before that
 * listener, counts a fault and continues. Negative values and reversed ranges are allowed; gameplay policy belongs
 * to the mod. To set an exact roll level L, set base_level=L and the other three floats to zero. Raising base alone
 * is not a floor when offset/range is negative. No listeners means passthrough with no game-memory reads or writes.
 *
 * listen/unlisten/status: any thread. An owner's listeners go when it is revoked. Removal stops future admissions,
 * not a callback already in flight: keep its user data alive until that callback has returned.
 */
#ifndef KILN_LOOT_H
#define KILN_LOOT_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_LOOT_SERVICE "kiln.loot"
#define KILN_LOOT_VERSION 1u

enum { KILN_LOOT_CONTAINER = 1 };

typedef struct KilnLootRoll {
    uint32_t size;       /* sizeof(KilnLootRoll) */
    KilnEntity source;  /* read-only: rolling container/body */
    KilnEntity opener;  /* read-only: actual guest, 0 = unknown */
    uint32_t scene_node; /* read-only: generation-input node, not a registry world-table ID */
    uint32_t kind;       /* read-only: KILN_LOOT_CONTAINER */
    float base_level;    /* writable */
    float level_offset;  /* writable */
    float range_min;     /* writable */
    float range_max;     /* writable */
} KilnLootRoll;

typedef void(KILN_CALL* KilnLootFn)(KilnLootRoll* roll, void* user);

typedef struct KilnLootStatus {
    uint32_t size;       /* caller sets sizeof(KilnLootStatus) */
    uint8_t available;   /* signature, layout, world-context helper and owner cleanup resolved */
    uint8_t installed;   /* context-built mid-hook installed */
    uint16_t reserved;
    uint32_t listeners;  /* currently registered */
    uint64_t calls;      /* server contexts dispatched with a nonempty listener snapshot */
    uint64_t changed;    /* contexts whose final floats differed and were written back */
    uint64_t refused;    /* listener answers containing any non-finite float */
    uint64_t faults;     /* listener faults or unreadable/unwritable hook context */
    char reason[128];    /* NUL-terminated; empty when installed, otherwise why it is off */
} KilnLootStatus;

typedef struct KilnLootApi {
    KilnServiceHeader header; /* { sizeof(KilnLootApi), KILN_LOOT_VERSION } */
    /* fn and out required. UNAVAILABLE: no installed hook/safe owner cleanup; REVOKED: owner is gone. */
    KilnResult(KILN_CALL* listen)(KilnOwner owner, KilnLootFn fn, void* user, KilnHandle* out);
    KilnResult(KILN_CALL* unlisten)(KilnHandle handle); /* NOT_FOUND for a removed/unknown handle */
    KilnResult(KILN_CALL* status)(KilnLootStatus* out);
} KilnLootApi;

#ifdef __cplusplus
}
#endif
#endif /* KILN_LOOT_H */
