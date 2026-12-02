// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include "../registry/knowledge_rewards.h"
int main() {
    using namespace kc::registry::knowledge_rewards;
    Names names;
    add_name(names, 11, "additional_skillpoint_06");
    add_name(names, 22, "well_03");
    add_name(names, 33, "plant_1");
    add_name(names, 33, "well_15.1");
    assert(kind(names, 11) == "shroudRoot");
    assert(kind(names, 22) == "elixirWell");
    assert(kind(names, 33) == "shroudRoot");
    assert(kind(names, 44) == "shroudRoot"); // unnamed legacy SkillPointUnlock entry, not classified by its amount
    assert(family("skillPoints.shroudRoot") == "shroudRoot");
    assert(family("skillPoints.elixirWell") == "elixirWell");
    assert(family("skillPointsPerLevel").empty());
    std::puts("knowledge_rewards_test: 7 PASS, 0 FAIL");
}
