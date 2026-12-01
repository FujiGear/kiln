/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.basestock v1 (0.2.0-dev.32.3, cstock-live step 1): the live overlay of crafting stock per template,
 * published by kiln-items (basestock.cpp) for the storage registry's live back-end in kiln-content (step 2; resolved through
 * the KilnApi of kiln/services DLLs only: the core's kiln.internal. name rule).
 *
 * The game decides "this container is crafting stock" by the entity's archetype, fixed when the entity is created from its
 * template info, and the world builds the template infos once, at its first ECS step: a write to the template afterwards is
 * never seen (out/research/rcstock/ANSWER.md). It rebuilds each base's stock list (list A) every frame, and every reader takes
 * that list as it stands, so kiln-items applies a value set after boot by editing list A right after each rebuild, in every
 * world of this process (the server world, a hosting player's client world): the entities of a template whose value is false
 * and whose template holds InventoryCraftingStock leave it, the entities of a template whose value is true and whose template
 * does not hold it are appended through the game's own AddToBaseStock (no duplicates). Only a value that differs from the
 * world's own component makes an overlay entry; the rest change nothing. A container the overlay adds takes no area deposits:
 * the area deposit's view of list A is cut back to the game's own entries (the game reads InventoryCraftingStock of every
 * entry it sees without a null check). Nothing is written to a template, a component or the save.
 *
 * A consumer takes the table only with header.version == KILN_BASESTOCK_INTERNAL_VERSION and header.size covering what it
 * calls (kitems::basestock::table below).
 */
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"

#define KILN_BASESTOCK_INTERNAL_SERVICE "kiln.internal.basestock"
#define KILN_BASESTOCK_INTERNAL_VERSION 1u

/* status()'s answer */
#define KILN_BASESTOCK_READY 0u       /* values apply: the hooks go in when a world first has an overlay entry */
#define KILN_BASESTOCK_ACTIVE 1u      /* the hooks are in and a world has an overlay entry */
#define KILN_BASESTOCK_UNAVAILABLE 2u /* not on this build or side (sigdb feature stations.stock_overlay, its layout, kiln.hooks) */
#define KILN_BASESTOCK_STOOD_DOWN 3u  /* another module patched the code the pass needs (RebuildBaseStock, AddToBaseStock:
                                         Cross-Base Storage), its code ranges do not check out, its hook could not go in, or
                                         the overlay faulted: no value applies until a restart */
#define KILN_BASESTOCK_REMOVALS_ONLY 4u /* the area deposit's guard cannot go in (Unified Tweaks Live inside BaseStockForPlayer,
                                           another module at the deposit's call, or its sigdb feature stations.stock_overlay_guard
                                           is off): templates taken out apply, templates made crafting stock do not (the
                                           storage binder refuses such an entry per entry with status()'s reason) */

extern "C" {

typedef struct KilnBaseStockInternalApi {
    KilnServiceHeader header; /* { sizeof(KilnBaseStockInternalApi), KILN_BASESTOCK_INTERNAL_VERSION } */
    /* Any thread: the template's effective crafting stock (guid: the template's 16 bytes, the game's order): -1 drops its
     * value (the game's own again), 0 not crafting stock, 1 crafting stock. KILN_OK: taken (the worlds follow from their next
     * step); KILN_ERR_INVALID_ARGUMENT: a null or all-zero guid, a value outside -1..1; KILN_ERR_BUFFER_TOO_SMALL: 1024
     * templates hold a value; KILN_ERR_UNAVAILABLE: the overlay is off here (status() says why), nothing kept (-1 is always
     * taken). With KILN_BASESTOCK_REMOVALS_ONLY a 1 is kept but makes no entry where the template lacks the component: the
     * caller refuses such an entry itself (it knows the game's own value) */
    KilnResult(KILN_CALL* set)(const uint8_t* guid, int32_t value);
    /* Any thread: every value dropped (the server world stopped) */
    void(KILN_CALL* clear)(void);
    /* Any thread: KILN_BASESTOCK_*, and why in `why` (NUL-terminated, cut to capacity; may be NULL with capacity 0) */
    uint32_t(KILN_CALL* status)(char* why, uint32_t capacity);
} KilnBaseStockInternalApi;

}  // extern "C"

static_assert(sizeof(KilnBaseStockInternalApi) == 32 && offsetof(KilnBaseStockInternalApi, set) == 8 &&
                  offsetof(KilnBaseStockInternalApi, clear) == 16 && offsetof(KilnBaseStockInternalApi, status) == 24,
              "kiln.internal.basestock v1 (Kiln-internal; checked with the build stamp, not an ABI promise)");

namespace kitems::basestock {
// The consumer's side: kiln-items' table when it is this build's (version 1, its size covers every member), else nullptr.
inline const KilnBaseStockInternalApi* table(const KilnApi* api) {
    if (!api || !api->service) return nullptr;
    const auto* t = static_cast<const KilnBaseStockInternalApi*>(api->service(
        KilnStr{KILN_BASESTOCK_INTERNAL_SERVICE, sizeof(KILN_BASESTOCK_INTERNAL_SERVICE) - 1}, KILN_BASESTOCK_INTERNAL_VERSION));
    if (!t || t->header.version != KILN_BASESTOCK_INTERNAL_VERSION || t->header.size < sizeof(*t) || !t->set || !t->clear ||
        !t->status)
        return nullptr;
    return t;
}
}  // namespace kitems::basestock
