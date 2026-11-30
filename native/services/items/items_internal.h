/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with the build stamp, never an ABI promise.
 *
 * kiln.internal.items v1 (0.2.0-dev.32.2, live-balance 4c): kiln-content tells kiln-items that the resident balance table's
 * durability rows changed, so the loaded item entities' cached maximum durability follows (gear.cpp, durability_refresh.h).
 * The game computes an item's maximum once (item_durability_init, while ItemState lacks DurabilityInitialized) from
 * durabilityStart, durabilityGrowth and rarityDurabilityMod.<rarity> (out/research/rbal4/ANSWER.md section 3).
 * Published by kiln-items (gear_publish_internal), called by kiln-content's store once after a complete batch in which one of
 * those seven leaves changed in memory (restoration and sync included; identical values never call it). A consumer takes the
 * table only with header.version == KILN_ITEMS_INTERNAL_VERSION and header.size covering what it calls; an absent table is a
 * no-op for the caller.
 */
#pragma once
#include <cstddef>
#include <string_view>

#include "kiln_api.h"

#define KILN_ITEMS_INTERNAL_SERVICE "kiln.internal.items"
#define KILN_ITEMS_INTERNAL_VERSION 1u

extern "C" {

typedef struct KilnItemsInternalApi {
    KilnServiceHeader header; /* { sizeof(KilnItemsInternalApi), KILN_ITEMS_INTERNAL_VERSION } */
    /* Any thread (kiln-content's store flush, its lock held): an effective change of a durability balance row landed. Only
     * counts a revision; the refresh itself runs in kiln-items' next Pre on the tick thread, server world only. */
    void(KILN_CALL* balance_changed)(void);
} KilnItemsInternalApi;

}  // extern "C"

static_assert(sizeof(KilnItemsInternalApi) == 16 && offsetof(KilnItemsInternalApi, balance_changed) == 8,
              "kiln.internal.items v1 (Kiln-internal; checked with the build stamp, not an ABI promise)");

namespace kitems::internal {
// The resident table's members (game member paths, as kiln.gamedata names its slots) whose effective change notifies: the
// seven the game's maximum-durability getter reads (server 0x933160: +0x220..+0x230 and +0x234/+0x238), i.e. the registry rows
// durability.start, durability.growth and rarityDurability.common/uncommon/rare/epic/legendary. durabilityLossCap is not one.
inline bool balance_durability_field(std::string_view path) {
    if (path == "durabilityStart" || path == "durabilityGrowth") return true;
    constexpr std::string_view mod = "rarityDurabilityMod.";
    if (path.size() <= mod.size() || path.substr(0, mod.size()) != mod) return false;
    const std::string_view rarity = path.substr(mod.size());
    return rarity == "common" || rarity == "uncommon" || rarity == "rare" || rarity == "epic" || rarity == "legendary";
}
// kiln-content's side: false when kiln-items' table is absent or not this build's (nothing is called then).
inline bool notify_balance_changed(const KilnApi* api) {
    if (!api || !api->service) return false;
    const auto* t = static_cast<const KilnItemsInternalApi*>(
        api->service(KilnStr{KILN_ITEMS_INTERNAL_SERVICE, sizeof(KILN_ITEMS_INTERNAL_SERVICE) - 1}, KILN_ITEMS_INTERNAL_VERSION));
    if (!t || t->header.version != KILN_ITEMS_INTERNAL_VERSION || t->header.size < sizeof(*t) || !t->balance_changed) return false;
    t->balance_changed();
    return true;
}
}  // namespace kitems::internal
