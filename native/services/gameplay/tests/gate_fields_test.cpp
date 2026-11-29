// SPDX-License-Identifier: MIT
// event:Gameplay's fields on the host (gate_fields.h, review of INT3a): every cancelable event kind of kiln.gameplay has its
// field, so a subscriber's cancel or allow is a Gate event write of its owner. 31.33's item transfers, container actions and
// Flame Altar actions (Kilnwarden's deck-out) had none: a mod's decision on them was counted for nobody. No game, no Wine.
#include "../gate_fields.h"

#include <cstdio>
#include <cstring>

namespace {
int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)

const char* name_of(uint32_t kind) {
    const int f = kg::gatefields::field_of(kind);
    return f >= 0 && static_cast<size_t>(f) < kg::gatefields::kCount ? kg::gatefields::kFields[f].name : nullptr;
}
bool is(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }

void test_every_cancelable_kind_has_its_field() {
    // G9's fields keep their places (field ids are their order: zone stays 9)
    CHECK(is(name_of(KILN_GAMEPLAY_CRAFT), "craft"));
    CHECK(is(name_of(KILN_GAMEPLAY_INTERACT), "interact"));
    CHECK(is(name_of(KILN_GAMEPLAY_LOOT), "loot"));
    CHECK(is(name_of(KILN_GAMEPLAY_PICKUP), "pickup"));
    CHECK(is(name_of(KILN_GAMEPLAY_BUILD), "build"));
    CHECK(is(name_of(KILN_GAMEPLAY_TELEPORT), "teleport"));
    CHECK(is(name_of(KILN_GAMEPLAY_SPAWN), "spawn"));
    CHECK(is(name_of(KILN_GAMEPLAY_ENTITY_JOINED), "entity"));
    CHECK(is(name_of(KILN_GAMEPLAY_DISCARD), "discard"));
    CHECK(kg::gatefields::kZone == 9 && is(kg::gatefields::kFields[kg::gatefields::kZone].name, "zone"));
    CHECK(kg::gatefields::kFields[kg::gatefields::kZone].type == KILN_REGISTRY_TYPE_INT);
    // 31.33's kinds (kiln.gameplay.protect): a cancel of an item transfer, a container action or a Flame Altar action
    CHECK(is(name_of(KILN_GAMEPLAY_TRANSFER), "transfer"));
    CHECK(is(name_of(KILN_GAMEPLAY_CONTAINER_OP), "containerOp"));
    CHECK(is(name_of(KILN_GAMEPLAY_ALTAR), "altar"));
    // the events that cannot be canceled have none
    CHECK(kg::gatefields::field_of(KILN_GAMEPLAY_TICK) < 0);
    CHECK(kg::gatefields::field_of(KILN_GAMEPLAY_CRAFTED) < 0);
    CHECK(kg::gatefields::field_of(KILN_GAMEPLAY_INTERACTED) < 0);
    CHECK(kg::gatefields::field_of(KILN_GAMEPLAY_TELEPORTED) < 0);
    CHECK(kg::gatefields::field_of(KILN_GAMEPLAY_ENTITY_LEFT) < 0);
    // every field but zone is a bool (a cancel or an allow); no field twice
    for (size_t i = 0; i < kg::gatefields::kCount; ++i) {
        if (i != kg::gatefields::kZone) CHECK(kg::gatefields::kFields[i].type == KILN_REGISTRY_TYPE_BOOL);
        for (size_t j = i + 1; j < kg::gatefields::kCount; ++j) CHECK(!is(kg::gatefields::kFields[i].name, kg::gatefields::kFields[j].name));
    }
}
}  // namespace

int main() {
    test_every_cancelable_kind_has_its_field();
    std::printf("gate_fields_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
