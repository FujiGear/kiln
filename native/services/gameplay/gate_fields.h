// SPDX-License-Identifier: MIT
// kiln.gameplay: the fields of event:Gameplay, the Gate's event kind of kiln.gameplay's decisions (lane G9, owner decision D4;
// gameplay.cpp registers it): a subscriber's cancel or allow of a cancelable event is a write of that event kind's field under
// the subscriber's owner, a zone's denial a write of `zone` under the zone's owner. A field's id is its place in kFields.
// No game data here; tests/gate_fields_test.cpp runs it.
#pragma once
#include <cstddef>
#include <cstdint>

#include "services/kiln_gameplay.h"
#include "services/kiln_registry.h"

namespace kg::gatefields {

struct Field {
    const char* name;
    uint32_t type;  // KILN_REGISTRY_TYPE_*
};

inline constexpr Field kFields[] = {
    {"craft", KILN_REGISTRY_TYPE_BOOL}, {"interact", KILN_REGISTRY_TYPE_BOOL}, {"loot", KILN_REGISTRY_TYPE_BOOL},
    {"pickup", KILN_REGISTRY_TYPE_BOOL}, {"build", KILN_REGISTRY_TYPE_BOOL}, {"teleport", KILN_REGISTRY_TYPE_BOOL},
    {"spawn", KILN_REGISTRY_TYPE_BOOL}, {"entity", KILN_REGISTRY_TYPE_BOOL}, {"discard", KILN_REGISTRY_TYPE_BOOL},
    {"zone", KILN_REGISTRY_TYPE_INT},
    // 0.2.0-dev.31.33's kiln.gameplay.protect kinds (review of INT3a: their cancels were counted for nobody), after zone
    {"transfer", KILN_REGISTRY_TYPE_BOOL}, {"containerOp", KILN_REGISTRY_TYPE_BOOL}, {"altar", KILN_REGISTRY_TYPE_BOOL},
};
inline constexpr size_t kCount = sizeof kFields / sizeof kFields[0];
inline constexpr uint32_t kZone = 9;  // a zone's denials (counted on the game's threads, flushed at the next Pre)

// The field of a cancelable event kind, or -1 (an event no subscriber can cancel)
constexpr int field_of(uint32_t kind) {
    switch (kind) {
        case KILN_GAMEPLAY_CRAFT: return 0;
        case KILN_GAMEPLAY_INTERACT: return 1;
        case KILN_GAMEPLAY_LOOT: return 2;
        case KILN_GAMEPLAY_PICKUP: return 3;
        case KILN_GAMEPLAY_BUILD: return 4;
        case KILN_GAMEPLAY_TELEPORT: return 5;
        case KILN_GAMEPLAY_SPAWN: return 6;
        case KILN_GAMEPLAY_ENTITY_JOINED: return 7;
        case KILN_GAMEPLAY_DISCARD: return 8;
        case KILN_GAMEPLAY_TRANSFER: return 10;
        case KILN_GAMEPLAY_CONTAINER_OP: return 11;
        case KILN_GAMEPLAY_ALTAR: return 12;
        default: return -1;
    }
}

}  // namespace kg::gatefields
