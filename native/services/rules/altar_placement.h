// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "game_bits.h"
#include "services/kiln_rules.h"

namespace kiln_rules_cursor::altar {

// Build-zone coordinates are signed fixed point. An altar's lower boundary is inclusive and its upper boundary is
// exclusive. The full placement box must fit in one zone; the union of several zones cannot admit it.
struct Bounds {
    int64_t low[3], high[3];

    bool ordered() const {
        for (int axis = 0; axis < 3; ++axis)
            if (low[axis] > high[axis]) return false;
        return true;
    }

    bool contains(const Bounds& other) const {
        for (int axis = 0; axis < 3; ++axis)
            if (low[axis] > other.low[axis] || other.high[axis] >= high[axis]) return false;
        return true;
    }
};

enum class Coverage { Unknown, Outside, Inside };

inline uint32_t waived(uint32_t rules, const kiln_rules_bits::Cursor& b) {
    uint32_t mask = 0;
    if (rules & KILN_RULES_ALTAR_IGNORE_NO_BUILD_ZONES) mask |= b.lenient | b.strict;
    if (rules & KILN_RULES_ALTAR_BUILD_IN_SHROUD) mask |= b.in_fog;
    if (rules & KILN_RULES_ALTAR_IGNORE_ENEMIES) mask |= b.enemies;
    if (rules & KILN_RULES_ALTAR_IGNORE_TOO_FAR) mask |= b.too_far;
    if (rules & KILN_RULES_ALTAR_IGNORE_OCCUPIED) mask |= b.occupied;
    if (rules & KILN_RULES_ALTAR_IGNORE_SURFACE_ANGLE) mask |= b.surface_normal;
    if (rules & KILN_RULES_ALTAR_IGNORE_TERRAIN_MATERIAL) mask |= b.voxel_material;
    if (rules & KILN_RULES_ALTAR_BUILD_IN_WATER) mask |= b.in_water;
    if (rules & KILN_RULES_ALTAR_IGNORE_WATER_SOURCE_LIMIT) mask |= b.max_water_sources;
    if (rules & KILN_RULES_ALTAR_IGNORE_TAME_ANIMAL_LIMIT) mask |= b.max_tame_animals;
    return mask;
}

inline uint32_t apply(uint32_t flags, uint32_t rules, Coverage coverage, bool vanilla_outside,
                      const kiln_rules_bits::Cursor& b) {
    if (flags & (b.invalid | b.disabled)) return flags;
    if (coverage == Coverage::Outside && (rules & KILN_RULES_ALTAR_REQUIRE_FULL_COVERAGE))
        return flags | b.outside_zone;
    if (coverage == Coverage::Inside && !vanilla_outside && !(flags & b.outside_zone))
        return flags & ~waived(rules, b);
    return flags;
}

} // namespace kiln_rules_cursor::altar
