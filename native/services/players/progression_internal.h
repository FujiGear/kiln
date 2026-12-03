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
    // Since 0.2.0-dev.32.13 (kf-quest-xp; check header.size): kiln.knowledge saw trigger_quest_rewards reward a quest for a
    // player, inside the game's step (a job thread): the quest's entry id and each experience amount and source of its
    // rewards (count up to KILN_PROGRESSION_QUEST_AMOUNTS). withheld 0: the game pays and announces them, and the
    // matching XP events carry the entry id; 1: kiln.knowledge's experience guard kept them from being paid, nothing was
    // announced, and kiln.progression posts KILN_PROG_EVENT_EXPERIENCE_WITHHELD events for them.
    void(KILN_CALL* quest_reward)(KilnEntity player, uint32_t entry, const uint32_t* amounts, const uint8_t* sources,
                                  uint32_t count, uint8_t withheld);
};
static_assert(sizeof(KilnProgressionInternalApi) == 32 && offsetof(KilnProgressionInternalApi, balance_changed) == 8 &&
              offsetof(KilnProgressionInternalApi, quest_reward) == 24);
#define KILN_PROGRESSION_QUEST_AMOUNTS 8u /* Kiln's bound for one quest's amounts (the game resolves at most three) */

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
    return t && t->header.version == KILN_PROGRESSION_INTERNAL_VERSION &&
           t->header.size >= offsetof(KilnProgressionInternalApi, knowledge_points_wide) + sizeof(void*) &&
           t->knowledge_points_wide && t->knowledge_points_wide();
}
// kiln.knowledge -> kiln.progression: a quest's reward (see quest_reward above). False when kiln.progression is missing
// or older than 0.2.0-dev.32.13.
inline bool quest_reward(const KilnApi* api, KilnEntity player, uint32_t entry, const uint32_t* amounts,
                         const uint8_t* sources, uint32_t count, bool withheld) {
    if (!api || !api->service) return false;
    const auto* t = static_cast<const KilnProgressionInternalApi*>(api->service(
        KilnStr{KILN_PROGRESSION_INTERNAL_SERVICE, sizeof(KILN_PROGRESSION_INTERNAL_SERVICE) - 1}, KILN_PROGRESSION_INTERNAL_VERSION));
    if (!t || t->header.version != KILN_PROGRESSION_INTERNAL_VERSION ||
        t->header.size < offsetof(KilnProgressionInternalApi, quest_reward) + sizeof(void*) || !t->quest_reward)
        return false;
    t->quest_reward(player, entry, amounts, sources, count, withheld ? 1 : 0);
    return true;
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
