/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.assets v1 (0.2.0-dev.32 round 3, review of G12): what kiln.content asks kiln.assets beside the public table
 * (kiln_assets.h registry_json). registry_generation(): the asset registry's generation, which moves with every change of a
 * layer (a registration, a removal, a binding, a revoke); kiln.content reads it from its tick, at most every 2 s, and writes
 * registry.json's "assets" member again when the file has an older one (registry/assets_section.h). Any thread, lock-free.
 * Resolved only through the KilnApi of kiln/services DLLs of this build (the core's kiln.internal. name rule, api.cpp).
 *
 * carry_now(data, offset, length) (appended in 0.2.0-dev.32.14; check header.size): when `data` is the start of a served
 * copy kiln.assets keeps in step with the game's own (kiln_assets.h KILN_ASSET_PUT_GAME_LAYOUT), carries the game copy's
 * changes in [offset, offset + length) into it now, as its 250 ms pass would (Kiln's words keep Kiln's value), and answers
 * 1; else 0 and nothing happens. For a reader about to use a range of a resource that another writer may have just changed
 * (kiln.players' 32-bit KnowledgePoints sum asks for the reward table before it adds, so the game's join check sees a value
 * written just before it). Any thread; one short lock and a call of the game's resource lookup; a range of at most
 * 4 KiB is read on the stack, a longer one on the heap; never throws.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "kiln_api.h"

#define KILN_ASSETS_INTERNAL_SERVICE "kiln.internal.assets"
#define KILN_ASSETS_INTERNAL_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KilnAssetsInternalApi {
    KilnServiceHeader header;                       /* { sizeof(KilnAssetsInternalApi), KILN_ASSETS_INTERNAL_VERSION } */
    uint64_t(KILN_CALL* registry_generation)(void); /* 0: no registry */
    uint32_t(KILN_CALL* carry_now)(const void* data, size_t offset, size_t length); /* 0.2.0-dev.32.14 */
} KilnAssetsInternalApi;

#ifdef __cplusplus
}
#endif
