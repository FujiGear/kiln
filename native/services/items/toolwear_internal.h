/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.toolwear v1 (0.2.0-dev.32 round 3, lane G10, for G11's items.toolWear): the per-use back-end of the tool
 * wear registry row, published by kiln-items next to kiln.toolwear, for the items registry's live back-end in kiln-content
 * (resolved through the KilnApi of kiln/services DLLs only: the core's kiln.internal. name rule).
 *
 * The per-use point (a weapon hit's durability debit, a projectile spawn's) applies, per item, the registry band's value
 * when the item has one, else the old rules' (kiln_toolwear.h: gen-0 owned layers of one owner per item, unchanged).
 * The Gate counts each applied debit for the owner of the value it applied (event:ToolWear[event].debit).
 * A consumer takes the table only with header.version == KILN_TOOLWEAR_INTERNAL_VERSION and header.size covering what
 * it calls.
 */
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"

#define KILN_TOOLWEAR_INTERNAL_SERVICE "kiln.internal.toolwear"
#define KILN_TOOLWEAR_INTERNAL_VERSION 1u

extern "C" {

typedef struct KilnToolWearInternalApi {
    KilnServiceHeader header; /* { sizeof(KilnToolWearInternalApi), KILN_TOOLWEAR_INTERNAL_VERSION } */
    /* Tick thread: the item's resolved registry value, the cost of one debit (0..32767; -1 removes it and the old rules
     * apply again), and whose write it is (the Gate counts that item's uses under it). KILN_ERR_BUFFER_TOO_SMALL: the
     * table is full (256 items have had a value in this process); KILN_ERR_INVALID_ARGUMENT: item 0 or a cost out of
     * range; KILN_ERR_WRONG_THREAD: not the tick thread */
    KilnResult(KILN_CALL* set_registry_cost)(uint32_t item, int32_t cost, KilnOwner owner);
    /* Any thread: what the per-use point applies for the item now (-1: the game's own debit) and whose value it is
     * (owner may be NULL) */
    int32_t(KILN_CALL* effective_cost)(uint32_t item, KilnOwner* owner);
    /* Any thread: what the old rules give for the item (-1: none) and whose rule it is: the registry row's base */
    int32_t(KILN_CALL* rules_cost)(uint32_t item, KilnOwner* owner);
} KilnToolWearInternalApi;

}  // extern "C"

static_assert(sizeof(KilnToolWearInternalApi) == 32 && offsetof(KilnToolWearInternalApi, set_registry_cost) == 8 &&
                  offsetof(KilnToolWearInternalApi, effective_cost) == 16 && offsetof(KilnToolWearInternalApi, rules_cost) == 24,
              "kiln.internal.toolwear v1 (Kiln-internal; checked with the build stamp, not an ABI promise)");
