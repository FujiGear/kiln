// SPDX-License-Identifier: MIT
// gate: binder inventoryState (only GiveRecipeResult's synthesized station argument)
#pragma once
#include "transaction_layout.h"
#include <cstddef>
#include <cstring>

namespace kitems {
// Since 0.2.0-dev.32.15: these captures belong to items.recipe, never the shared inventory transaction.
struct RecipeLayout {
    int64_t workshop = 0, levels = 0, npcs = 0, station_npcs = 0, station_has_npcs = 0;
    bool ok = false;
};
template <class Constant>
bool resolve_recipe_layout(bool feature, Constant c, RecipeLayout* r) {
    return r->ok = feature && c("items/recipe.workshop", &r->workshop) && c("items/recipe.levels", &r->levels) &&
                   c("items/recipe.npcs", &r->npcs) && c("items/recipe.station_npcs", &r->station_npcs) &&
                   c("items/recipe.station_has_npcs", &r->station_has_npcs) &&
                   layout_field_fits(r->workshop, sizeof(uint32_t), PTRDIFF_MAX) &&
                   layout_field_fits(r->levels, sizeof(uint32_t[3]), PTRDIFF_MAX) &&
                   layout_field_fits(r->npcs, sizeof(uint32_t), PTRDIFF_MAX) &&
                   r->station_npcs >= 0 && r->station_has_npcs >= 0;
}
inline bool recipe_station(const RecipeLayout& r, const uint8_t* recipe, uint8_t* out, size_t size) {
    struct Level { uint32_t value, has; } levels[3]{};
    if (!r.ok || !recipe || !out || size < sizeof levels || size > PTRDIFF_MAX ||
        !layout_field_fits(r.station_npcs, sizeof(uint16_t), static_cast<int64_t>(size)) ||
        !layout_field_fits(r.station_has_npcs, sizeof(uint8_t), static_cast<int64_t>(size)) ||
        r.station_npcs < static_cast<int64_t>(sizeof levels) || r.station_has_npcs < static_cast<int64_t>(sizeof levels) ||
        (r.station_has_npcs >= r.station_npcs && r.station_has_npcs - r.station_npcs < static_cast<int64_t>(sizeof(uint16_t))))
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        std::memcpy(&levels[i].value, recipe + r.levels + sizeof(uint32_t) * i, sizeof(uint32_t));
        levels[i].has = 1;
    }
    std::memset(out, 0, size);
    std::memcpy(out, levels, sizeof levels);
    uint32_t count = 0;
    std::memcpy(&count, recipe + r.npcs, sizeof count);
    const auto npcs = static_cast<uint16_t>(count);  // same u32 -> u16 conversion as before this migration
    std::memcpy(out + r.station_npcs, &npcs, sizeof npcs);
    out[r.station_has_npcs] = 1;
    return true;
}
}  // namespace kitems
