/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.assets v1 (0.2.0-dev.32 round 3, review of G12): what kiln.content asks kiln.assets beside the public table
 * (kiln_assets.h registry_json). registry_generation(): the asset registry's generation, which moves with every change of a
 * layer (a registration, a removal, a binding, a revoke); kiln.content reads it from its tick, at most every 2 s, and writes
 * registry.json's "assets" member again when the file has an older one (registry/assets_section.h). Any thread, lock-free.
 * Resolved only through the KilnApi of kiln/services DLLs of this build (the core's kiln.internal. name rule, api.cpp).
 */
#pragma once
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
} KilnAssetsInternalApi;

#ifdef __cplusplus
}
#endif
