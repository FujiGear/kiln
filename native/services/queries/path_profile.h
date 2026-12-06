// SPDX-License-Identifier: MIT
#pragma once
#include "../movement_fields.h"
#include <cmath>
namespace kq {
struct CreatureProfile {
    bool present = false, finder = false;
    uint32_t required = 0, forbidden = 0, start[2] = {2,4}, room[2] = {};
    float heights[3] = {};
    float costs[20] = {};
};
inline bool path_profile(kiln::movement::Fields& f, const KilnQueryPathRequestEx& in, CreatureProfile& p,
                         KilnQueryPathPlan& plan) {
    plan = {}; plan.size = sizeof plan; plan.entity = in.as_entity; plan.state = in.as_state;
    plan.moves = in.moves | KILN_PATH_WALK; plan.jump_up = in.jump_up; plan.jump_down = in.jump_down;
    std::snprintf(plan.display_name, sizeof plan.display_name, "Default walker");
    if (in.as_state > KILN_PATH_PROFILE_GUARD || (in.as_state && !in.as_entity)) return f.why = "Guard needs a creature profile", false;
    if (in.as_entity) {
        const auto e = in.as_entity;
        if (!f.has(e, "DynamicPathFinder") || !f.has(e, "PathWalker", true)) return f.why = "creature has no path finder/walker", false;
        p.present = true;
        float radius = 0, height = 0;
        if (!f.read(e, "PathWalker", "horizontalRadius", radius, true) || !f.read(e, "PathWalker", "height", height, true) ||
            !std::isfinite(radius) || !std::isfinite(height) || radius < 0 || height < 0 ||
            radius * 2.0 >= UINT32_MAX || height * 2.0 >= UINT32_MAX ||
            !f.read(e, "PathWalker", "pathNodeRequirements.requiredTypes", p.required, true) ||
            !f.read(e, "PathWalker", "pathNodeRequirements.forbiddenTypes", p.forbidden, true)) return false;
        p.room[0] = static_cast<uint32_t>(radius * 2); p.room[1] = static_cast<uint32_t>(height * 2);
        const char* behaviour = nullptr;
        for (const char* name : {"Enemy01BehaviorState", "Wildlife", "ActiveNpcState", "Animal"})
            if (f.has(e, name, true)) { behaviour = name; break; }
        const bool enemy = behaviour && std::strcmp(behaviour, "Enemy01BehaviorState") == 0;
        if (in.as_state == KILN_PATH_PROFILE_GUARD && !enemy) return f.why = "Guard needs an enemy profile", false;
        if (behaviour) {
            if (enemy || std::strcmp(behaviour, "Wildlife") == 0) {
                uint16_t moves = 0;
                if (!f.read(e, behaviour, "movementSetup.defaultMoveTypes", moves, true)) return false;
                plan.moves |= moves;
            }
            if (enemy) {
                bool doors = false;
                if (!f.read(e, behaviour, "openDoorSetup.canOpenDoors", doors, true)) return false;
                if (doors) plan.moves |= KILN_PATH_DOOR;
                if (in.as_state == KILN_PATH_PROFILE_GUARD) {
                    uint16_t moves = 0;
                    if (!f.read(e, behaviour, "movementSetup.extendedMoveTypes", moves, true)) return false;
                    plan.moves |= moves;
                }
            }
            const char* names[] = {"none","building","collider","walkablePlatform","tar","mud","road","roadCenter","fog",
                "deadlyFog","lava","noNpcMovement","npcAvoid","closedDoor","waterSurface","underWater","waterGround"};
            const int mapping[20] = {0,0,4,5,6,7,8,9,10,1,2,3,11,11,11,12,14,15,16,13};
            float factors[17]{};
            const std::string prefix = in.as_state == KILN_PATH_PROFILE_GUARD ? "pathNodeSetup.roamingCostFactors." : "pathNodeSetup.defaultCostFactors.";
            for (int i=0; i<17; ++i) {
                if (!f.read(e, behaviour, (prefix + names[i]).c_str(), factors[i], true)) return false;
            }
            for (int i=0; i<20; ++i) p.costs[i] = factors[mapping[i]];
        } else for (float& cost : p.costs) cost = 1;
        if (f.has(e, "PathFinder", true)) {
            p.finder = true;
            uint32_t h = 0, v = 0;
            if (!f.read(e, "PathFinder", "horizontalStartSearchRadius.halfMeters", h, true) ||
                !f.read(e, "PathFinder", "verticalStartSearchRadius.halfMeters", v, true)) return false;
            p.start[0] = std::max(2u,h); p.start[1] = std::max(4u,v);
            const char* names[] = {"terrain","building","collider"};
            for (int i=0; i<3; ++i) if (!f.read(e, "PathFinder", (std::string("settings.maxHeightDifferenceSettings.") + names[i]).c_str(), p.heights[i], true)) return false;
        }
        f.name(e, plan.display_name, sizeof plan.display_name, "Creature");
    }
    auto room = [&](double metres, uint32_t fallback) {
        return metres > 0 ? std::ceil(metres * 2.0) * .5 : fallback * .5;
    };
    plan.horizontal_space = room(in.path.horizontal_space, (plan.moves & KILN_PATH_DOOR) ? 0 : p.room[0]);
    plan.vertical_space = room(in.path.vertical_space, p.room[1]);
    return true;
}
} // namespace kq
