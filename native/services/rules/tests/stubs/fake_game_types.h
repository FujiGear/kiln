// SPDX-License-Identifier: MIT
// A fake kiln.types for host tests: keen::ecs::PlayerInputType and keen::ecs::CursorFlag as the reflection of server
// 26430253 (= client 26430625) and of server 27054986 (= client 27054636) has them (read from the exes' type tables;
// enumdump, the game-update lanes gu-27054986 and gc-sigdb), and the size of keen::ecs::ClientPlayerInput (the client's:
// 1536 on 26430625, 1544 on 27054636; kiln.client's input producers check their offsets against it).
// fake_types::use(fake_types::kOld | kNew) picks the build; types() is the KilnTypesApi.
#pragma once
#include <cstring>
#include <string_view>
#include <vector>

#include "services/kiln_types.h"

namespace fake_types {
struct Value { const char* name; int64_t value; };
struct Enum { const char* qname; std::vector<Value> values; uint32_t size = 0; uint8_t kind = KILN_TYPE_ENUM; };

// server 26430253 / client 26430625
inline const std::vector<Enum> kOld = {
    {"keen::ecs::ClientPlayerInput", {}, 1536, KILN_TYPE_STRUCT},
    {"keen::ecs::PlayerInputType", {{"MainhandAction", 0}, {"MainhandAction_Tap", 1}, {"MainhandAction_Hold", 2}, {"MainhandAction_Release", 3}, {"SecondaryBuildingAction", 4}, {"ContextualAction", 5}, {"ContextualAction_Tap", 6}, {"ContextualAction_Hold", 7}, {"AreaLoot", 8}, {"SpecialAbility", 9}, {"SpecialAbility_Tap", 10}, {"SpecialAbility_Hold", 11}, {"DropItem", 12}, {"CancelAction", 13}, {"QuickUse0", 14}, {"QuickUse1", 15}, {"QuickUse2", 16}, {"QuickUse3", 17}, {"QuickUse4", 18}, {"QuickUse5", 19}, {"QuickUse6", 20}, {"QuickUse7", 21}, {"QuickUse0_Release", 22}, {"QuickUse1_Release", 23}, {"QuickUse2_Release", 24}, {"QuickUse3_Release", 25}, {"QuickUse4_Release", 26}, {"QuickUse5_Release", 27}, {"QuickUse6_Release", 28}, {"QuickUse7_Release", 29}, {"Block", 30}, {"Evade", 31}, {"Jump", 32}, {"HeadDive", 33}, {"SwimStartDiving", 34}, {"DiveAscend", 35}, {"DiveDescend", 36}, {"Glider", 37}, {"Respawn", 38}, {"BuildingModeFly", 39}, {"BuildingUndo", 40}, {"BuildingBlueprintSnapping", 41}, {"BuildingVoxelGridSnapping", 42}, {"LockCombatTarget", 43}, {"CombatTargetSelect1dLeft", 44}, {"CombatTargetSelect1dRight", 45}, {"CombatTargetSelect2dLeft", 46}, {"CombatTargetSelect2dRight", 47}, {"CombatTargetSelect2dUp", 48}, {"CombatTargetSelect2dDown", 49}, {"RangedCombatArm", 50}, {"RangedCombatShoot", 51}, {"RangedCombatShoot_Tap", 52}, {"Sprint", 53}, {"Walk", 54}, {"Sneak", 55}, {"Count", 56}}},
    {"keen::ecs::CursorFlag", {{"InvalidCursorTransform", 0}, {"CursorOutsideBuildingZone", 1}, {"CursorInsideFogZone", 2}, {"CursorTooFarAway", 3}, {"CursorInsideLenientBuildInhibitorZone", 4}, {"CursorInsideStrictBuildInhibitorZone", 5}, {"MaxAltarCountReached", 6}, {"MaxWaterSourceCountReached", 7}, {"AreaOccupied", 8}, {"EnemiesNearby", 9}, {"InvalidSurfaceNormal", 10}, {"InvalidCursorVoxelMaterial", 11}, {"MissingMaterials", 12}, {"ItemNotUnlocked", 13}, {"NoPermission", 14}, {"DisableCursor", 15}, {"MaxTameAnimalCountReached", 16}, {"CursorInsideWater", 17}, {"SaveMemoryBudgetExhausted", 18}, {"FactoriesBudgetExhausted", 19}}},
};
// server 27054986 / client 27054636
inline const std::vector<Enum> kNew = {
    {"keen::ecs::ClientPlayerInput", {}, 1544, KILN_TYPE_STRUCT},
    {"keen::ecs::PlayerInputType", {{"MainhandAction", 0}, {"MainhandAction_Tap", 1}, {"MainhandAction_Hold", 2}, {"MainhandAction_Release", 3}, {"SecondaryBuildingAction", 4}, {"ContextualAction", 5}, {"ContextualAction_Tap", 6}, {"ContextualAction_Hold", 7}, {"AreaLoot", 8}, {"SpecialAbility", 9}, {"SpecialAbility_Tap", 10}, {"SpecialAbility_Hold", 11}, {"DropItem", 12}, {"CancelAction", 13}, {"QuickUse0", 14}, {"QuickUse1", 15}, {"QuickUse2", 16}, {"QuickUse3", 17}, {"QuickUse4", 18}, {"QuickUse5", 19}, {"QuickUse6", 20}, {"QuickUse7", 21}, {"QuickUse0_Release", 22}, {"QuickUse1_Release", 23}, {"QuickUse2_Release", 24}, {"QuickUse3_Release", 25}, {"QuickUse4_Release", 26}, {"QuickUse5_Release", 27}, {"QuickUse6_Release", 28}, {"QuickUse7_Release", 29}, {"Block", 30}, {"Evade", 31}, {"Jump", 32}, {"HeadDive", 33}, {"SwimStartDiving", 34}, {"DiveAscend", 35}, {"DiveDescend", 36}, {"Glider", 37}, {"Respawn", 38}, {"BuildingModeFly", 39}, {"BuildingModeFlyHorizonLock", 40}, {"BuildingUndo", 41}, {"BuildingBlueprintSnapping", 42}, {"BuildingVoxelGridSnapping", 43}, {"LockCombatTarget", 44}, {"CombatTargetSelect1dLeft", 45}, {"CombatTargetSelect1dRight", 46}, {"CombatTargetSelect2dLeft", 47}, {"CombatTargetSelect2dRight", 48}, {"CombatTargetSelect2dUp", 49}, {"CombatTargetSelect2dDown", 50}, {"RangedCombatArm", 51}, {"RangedCombatShoot", 52}, {"RangedCombatShoot_Tap", 53}, {"Sprint", 54}, {"Walk", 55}, {"Sneak", 56}, {"Count", 57}}},
    {"keen::ecs::CursorFlag", {{"InvalidCursorTransform", 0}, {"CursorOutsideBuildingZone", 1}, {"CursorInsideFogZone", 2}, {"CursorTooFarAway", 3}, {"CursorInsideLenientBuildInhibitorZone", 4}, {"CursorInsideStrictBuildInhibitorZone", 5}, {"MaxAltarCountReached", 6}, {"MaxWaterSourceCountReached", 7}, {"AreaOccupied", 8}, {"EnemiesNearby", 9}, {"InvalidSurfaceNormal", 10}, {"InvalidCursorVoxelMaterial", 11}, {"MissingMaterials", 12}, {"ItemNotUnlocked", 13}, {"NoPermissionItem", 14}, {"NoPermissionMaterial", 15}, {"DisableCursor", 16}, {"MaxTameAnimalCountReached", 17}, {"CursorInsideWater", 18}, {"SaveMemoryBudgetExhausted", 19}, {"FactoriesBudgetExhausted", 20}}},
};

inline const std::vector<Enum>* g_build = &kOld;
inline void use(const std::vector<Enum>& build) { g_build = &build; }
// a KilnType* is the Enum's address
inline const KilnType* KILN_CALL by_name(KilnStr name) {
    for (const Enum& e : *g_build)
        if (std::string_view(name.ptr, name.len) == e.qname) return reinterpret_cast<const KilnType*>(&e);
    return nullptr;
}
inline KilnResult KILN_CALL info(const KilnType* t, KilnTypeInfo* out) {
    const auto* e = reinterpret_cast<const Enum*>(t);
    out->kind = e->kind;
    out->type_size = e->size;
    out->field_count = static_cast<uint32_t>(e->values.size());
    out->qualified_name = KilnStr{e->qname, std::strlen(e->qname)};
    return KILN_OK;
}
inline KilnResult KILN_CALL value(const KilnType* t, uint32_t i, KilnStr* name, int64_t* v) {
    const auto* e = reinterpret_cast<const Enum*>(t);
    if (i >= e->values.size()) return KILN_ERR_NOT_FOUND;
    *name = KilnStr{e->values[i].name, std::strlen(e->values[i].name)};
    *v = e->values[i].value;
    return KILN_OK;
}
inline const KilnTypesApi* types() {
    static KilnTypesApi api = [] {
        KilnTypesApi a{};
        a.header.size = sizeof a;
        a.header.version = KILN_TYPES_VERSION;
        a.type_by_name = &by_name;
        a.type_info = &info;
        a.type_enum = &value;
        return a;
    }();
    return &api;
}
// KilnApi.service for "kiln.types" (null when `present` is false: kiln.types not loaded)
inline bool present = true;
inline const void* KILN_CALL service(KilnStr name, uint32_t) {
    return present && std::string_view(name.ptr, name.len) == KILN_TYPES_SERVICE ? static_cast<const void*>(types()) : nullptr;
}
}  // namespace fake_types
