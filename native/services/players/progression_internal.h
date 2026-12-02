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
    // Since live-balance 4b it also asks for the loaded characters' copied Level maximum and XP requirement (same table).
    void(KILN_CALL* balance_changed)();
    // True only after this process successfully installed its detour, including widening-only builds.
    uint8_t(KILN_CALL* knowledge_points_wide)();
};
static_assert(sizeof(KilnProgressionInternalApi) == 24 && offsetof(KilnProgressionInternalApi, balance_changed) == 8);

namespace kiln::progression {
// The resident table's members whose effective change notifies (game member paths, as kiln.gamedata names its slots): the
// cap and per-level points (Kiln's cache pair, 4a), and every member the game's XP requirement getter reads (4b).
inline bool balance_cache_field(std::string_view path) {
    if (path == "playerLevelCap" || path == "skillPointsPerLevel") return true;
    if (path == "killToLevelUPStart" || path == "killToLevelUPEnd" || path == "playerLevelMax" || path == "xpSeedEnemy" ||
        path == "xpNeededFromKnowledge")
        return true;
    constexpr std::string_view per = "experienceNeedPerLevel[";
    // the getter reads the first five entries only (experienceNeedPerLevel[0..4])
    return path.size() == per.size() + 2 && path.substr(0, per.size()) == per && path[per.size()] >= '0' &&
           path[per.size()] <= '4' && path.back() == ']';
}
inline bool knowledge_points_wide(const KilnApi* api) {
    if (!api || !api->service) return false;
    const auto* t = static_cast<const KilnProgressionInternalApi*>(api->service(
        KilnStr{KILN_PROGRESSION_INTERNAL_SERVICE, sizeof(KILN_PROGRESSION_INTERNAL_SERVICE) - 1}, KILN_PROGRESSION_INTERNAL_VERSION));
    return t && t->header.version == KILN_PROGRESSION_INTERNAL_VERSION && t->header.size >= sizeof(*t) &&
           t->knowledge_points_wide && t->knowledge_points_wide();
}
inline bool notify_balance_changed(const KilnApi* api) {
    if (!api || !api->service) return false;
    const auto* t = static_cast<const KilnProgressionInternalApi*>(api->service(
        KilnStr{KILN_PROGRESSION_INTERNAL_SERVICE, sizeof(KILN_PROGRESSION_INTERNAL_SERVICE) - 1}, KILN_PROGRESSION_INTERNAL_VERSION));
    if (!t || t->header.version != KILN_PROGRESSION_INTERNAL_VERSION || t->header.size < offsetof(KilnProgressionInternalApi, knowledge_points_wide) || !t->balance_changed) return false;
    t->balance_changed();
    return true;
}
}  // namespace kiln::progression
