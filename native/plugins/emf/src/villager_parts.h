// SPDX-License-Identifier: MIT
#pragma once
// Private, canonical views for the MIT EMF rules model. These are NOT game records, hashes or offsets.
#include <cstdint>
namespace kemf::villagers::parts {
struct float3 { float x=0,y=0,z=0; };
struct Id { uint32_t id=0; };
struct Key { uint32_t value=0; };
struct DynamicActiveNpcState { static constexpr uint32_t kHash=1; uint8_t state=0,previousState=0,decision=0; };
struct ActiveNpcState {
    static constexpr uint32_t kHash=2; Key npcId;
    struct { float maxRadiusFromSpawn=0; } roamingSetup;
    struct { float targetRadius=0,bedRadius=0; } searchTargetSetup;
};
struct ActiveNpcStateSaved { static constexpr uint32_t kHash=3; bool overrideRoamingRange=false; float roamingRange=0; float3 spawnPosition; };
struct NpcCommon { static constexpr uint32_t kHash=4; float closestPlayerDistance=0; uint8_t interactionStates=0; float3 currentTargetPosition; };
struct DynamicPathWalker {
    static constexpr uint32_t kHash=5; uint8_t state=0,lastPathfindingResult=0; uint32_t lastResultTick=0;
    float3 targetPosition,originalTargetPosition;
};
struct CurrentTransform { static constexpr uint32_t kHash=6; int64_t position[3]{}; };
struct PlayerState { static constexpr uint32_t kHash=7; };
struct Views {
    DynamicActiveNpcState state; ActiveNpcState type; ActiveNpcStateSaved saved; NpcCommon common;
    DynamicPathWalker walker; CurrentTransform transform;
};
}
