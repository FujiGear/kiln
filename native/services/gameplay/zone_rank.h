// SPDX-License-Identifier: MIT
// Protection zones' shapes and the "smallest wins" order (KILN_GAMEPLAY_ZONE_SMALLEST_WINS, since 0.2.0-dev.32.16). Pure:
// zones.cpp checks positions with these on the game's worker threads, and the host test (tests/zone_rank_test.cpp) checks
// them without a game. The sphere check (zone_check_sphere: kiln.rules' tool radius) asks holds_sphere for the flagged
// zone that may lift a deny across the whole sphere. Kiln.Rules' rule zones (managed RuleZoneMath) apply the same order to
// the rules it enforces itself (no glider, no respawn), so a position is decided by one zone on both sides.
#pragma once
#include <cmath>
#include <cstdint>

#include "services/kiln_gameplay.h"

namespace kg::zone_rank {

constexpr double kPi = 3.14159265358979323846;

// Whether (x, y, z) is inside the shape (edges included).
inline bool contains(uint32_t shape, const KilnVec3& center, double radius, const KilnVec3& min, const KilnVec3& max,
                     double x, double y, double z) {
    switch (shape) {
    case KILN_GAMEPLAY_ZONE_SPHERE: {
        const double dx = x - center.x, dy = y - center.y, dz = z - center.z;
        return dx * dx + dy * dy + dz * dz <= radius * radius;
    }
    case KILN_GAMEPLAY_ZONE_CYLINDER: {
        const double dx = x - center.x, dz = z - center.z;
        return dx * dx + dz * dz <= radius * radius && y >= min.y && y <= max.y;
    }
    case KILN_GAMEPLAY_ZONE_BOX:
        return x >= min.x && x <= max.x && y >= min.y && y <= max.y && z >= min.z && z <= max.z;
    default:
        return false;
    }
}

// Whether the whole sphere (c, r) is inside the shape (edges included): every point of it is `contains`ed. Exact per
// axis for the box, per horizontal disc and height for the (vertical) cylinder. NaN anywhere: false.
inline bool holds_sphere(uint32_t shape, const KilnVec3& center, double radius, const KilnVec3& min, const KilnVec3& max,
                         const KilnVec3& c, double r) {
    switch (shape) {
    case KILN_GAMEPLAY_ZONE_SPHERE: {
        const double dx = c.x - center.x, dy = c.y - center.y, dz = c.z - center.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz) + r <= radius;
    }
    case KILN_GAMEPLAY_ZONE_CYLINDER: {
        const double dx = c.x - center.x, dz = c.z - center.z;
        return std::sqrt(dx * dx + dz * dz) + r <= radius && c.y - r >= min.y && c.y + r <= max.y;
    }
    case KILN_GAMEPLAY_ZONE_BOX:
        return c.x - r >= min.x && c.x + r <= max.x && c.y - r >= min.y && c.y + r <= max.y && c.z - r >= min.z &&
               c.z + r <= max.z;
    default:
        return false;
    }
}

// The shape's volume in cubic metres: what "smallest" compares.
inline double volume(uint32_t shape, double radius, const KilnVec3& min, const KilnVec3& max) {
    switch (shape) {
    case KILN_GAMEPLAY_ZONE_SPHERE: return 4.0 / 3.0 * kPi * radius * radius * radius;
    case KILN_GAMEPLAY_ZONE_CYLINDER: return kPi * radius * radius * (max.y - min.y);
    case KILN_GAMEPLAY_ZONE_BOX: return (max.x - min.x) * (max.y - min.y) * (max.z - min.z);
    default: return 0;
    }
}

// True when zone a (volume, id) decides before zone b where both hold: the smaller one, and of two the same size the
// newer one (ids only grow).
inline bool before(double volume_a, uint32_t id_a, double volume_b, uint32_t id_b) {
    return volume_a < volume_b || (volume_a == volume_b && id_a > id_b);
}

}  // namespace kg::zone_rank
