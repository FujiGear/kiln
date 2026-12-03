// SPDX-License-Identifier: MIT
// The game's enum values kiln.rules reads, per build, from the running game's reflection (kiln.types): the
// keen::ecs::PlayerInputType bits of PlayerInput's held digital input (jump, sprint, sneak: the glider's boost and
// character flight) and the keen::ecs::CursorFlag bits the build-cursor waivers clear. Server 27054986 renumbered both
// (PlayerInputType: BuildingModeFlyHorizonLock inserted at 40, Sprint 53 -> 54, Sneak 55 -> 56; CursorFlag: NoPermission
// split into NoPermissionItem 14 / NoPermissionMaterial 15, CursorInsideWater 17 -> 18), so no value is compiled in.
// Resolved once in on_ready (kiln.types loads after kiln.rules); until then, and for a name the build lacks, the value is
// "none": a held bit reads as not held, a waiver clears nothing. Each missing name is said once in kiln.log.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include "kiln_game_enum.hpp"

namespace kiln_rules_bits {

constexpr std::string_view kInputType = "keen::ecs::PlayerInputType";
constexpr std::string_view kCursorFlag = "keen::ecs::CursorFlag";

struct Input {
    int jump = -1, sprint = -1, sneak = -1;  // bit numbers in PlayerInput's digital input (Bitmask64), -1: none
};
// The CursorFlag bits each waiver clears (0: this build has none of its names).
struct Cursor {
    uint32_t outside_zone = 0, in_fog = 0, too_far = 0, lenient = 0, strict = 0, occupied = 0, enemies = 0,
             surface_normal = 0, voxel_material = 0, missing_materials = 0, no_permission = 0, in_water = 0,
             invalid = 0, disabled = 0, max_water_sources = 0, max_tame_animals = 0;
};

inline Input g_input;
inline Cursor g_cursor;

// A held input bit; false for "none".
inline bool held(uint64_t bits, int bit) { return bit >= 0 && bit < 64 && ((bits >> bit) & 1u) != 0; }

// Reads both tables from kiln.types (null: everything "none"). `missing` gets each name this build does not have.
inline void resolve(const KilnTypesApi* t, std::string* missing) {
    auto in = [&](std::string_view name) {
        const int64_t v = kiln::game_enum::value(t, kInputType, name);
        if ((v < 0 || v > 63) && missing) *missing += std::string(missing->empty() ? "" : ", ") + "PlayerInputType." + std::string(name);
        return v >= 0 && v <= 63 ? static_cast<int>(v) : -1;
    };
    auto flag = [&](std::string_view name, bool report = true) {
        const uint64_t b = kiln::game_enum::bit(t, kCursorFlag, name, 32);
        if (!b && report && missing) *missing += std::string(missing->empty() ? "" : ", ") + "CursorFlag." + std::string(name);
        return static_cast<uint32_t>(b);
    };
    Input i;
    i.jump = in("Jump");
    i.sprint = in("Sprint");
    i.sneak = in("Sneak");
    Cursor c;
    c.outside_zone = flag("CursorOutsideBuildingZone");
    c.in_fog = flag("CursorInsideFogZone");
    c.too_far = flag("CursorTooFarAway");
    c.lenient = flag("CursorInsideLenientBuildInhibitorZone");
    c.strict = flag("CursorInsideStrictBuildInhibitorZone");
    c.occupied = flag("AreaOccupied");
    c.enemies = flag("EnemiesNearby");
    c.surface_normal = flag("InvalidSurfaceNormal");
    c.voxel_material = flag("InvalidCursorVoxelMaterial");
    c.missing_materials = flag("MissingMaterials");
    c.in_water = flag("CursorInsideWater");
    c.invalid = flag("InvalidCursorTransform");
    c.disabled = flag("DisableCursor");
    c.max_water_sources = flag("MaxWaterSourceCountReached");
    c.max_tame_animals = flag("MaxTameAnimalCountReached");
    // "no permission": one flag up to 26430253 / 26430625, an item and a material one since 27054986; the waiver clears
    // whichever this build has
    c.no_permission = flag("NoPermission", false) | flag("NoPermissionItem", false) | flag("NoPermissionMaterial", false);
    if (!c.no_permission && missing) *missing += std::string(missing->empty() ? "" : ", ") + "CursorFlag.NoPermission";
    g_input = i;
    g_cursor = c;
}

}  // namespace kiln_rules_bits
