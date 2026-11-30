// SPDX-License-Identifier: MIT
// Kiln-internal only (build-stamp checked), NOT core/abi, kiln-abi or the SDK.
#pragma once
#include <cstddef>
#include <string_view>
#include "kiln_api.h"

#define KILN_PROGRESSION_INTERNAL_SERVICE "kiln.internal.progression"
#define KILN_PROGRESSION_INTERNAL_VERSION 1u

struct KilnProgressionInternalApi {
    KilnServiceHeader header;
    // Tick thread, after effective resident balance writes. Re-read the world's own getters; never rebuild its skill tree.
    void(KILN_CALL* balance_changed)();
};
static_assert(sizeof(KilnProgressionInternalApi) == 16 && offsetof(KilnProgressionInternalApi, balance_changed) == 8);

namespace kiln::progression {
inline bool balance_cache_field(std::string_view path) {
    return path == "playerLevelCap" || path == "skillPointsPerLevel";
}
inline bool notify_balance_changed(const KilnApi* api) {
    if (!api || !api->service) return false;
    const auto* t = static_cast<const KilnProgressionInternalApi*>(api->service(
        KilnStr{KILN_PROGRESSION_INTERNAL_SERVICE, sizeof(KILN_PROGRESSION_INTERNAL_SERVICE) - 1}, KILN_PROGRESSION_INTERNAL_VERSION));
    if (!t || t->header.version != KILN_PROGRESSION_INTERNAL_VERSION || t->header.size < sizeof(*t) || !t->balance_changed) return false;
    t->balance_changed();
    return true;
}
}  // namespace kiln::progression
