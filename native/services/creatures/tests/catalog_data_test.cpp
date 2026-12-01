// SPDX-License-Identifier: MIT
// The shipped creature catalog (catalog_data.inc, made by gen_catalog.py from an offline template survey) knows the game's
// newest creatures. The engine walk (catalog.cpp catalog_check_engine) adds only enemy-AI and villager templates the shipped
// data lacks, so a new wildlife or farm animal (a new pet) exists for kiln.creatures, Kiln.Pets and Kiln.Taming only when
// the shipped catalog has it. Patch #2 (Enshrouded 1.0.2.0, data 1314962, client 27063612 / server 27054986) is the check:
// the DLC piglet "Pipsqueak", its placement helper and the four new Scavengers (two of them mini-bosses). Also the rows'
// shape: GUIDs unique, kinds 1 to 4, names in the generator's order. No game or Wine.
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

namespace {

struct Raw {
    const char* guid;
    const char* name;
    const char* display;
    uint32_t kind, flags, faction, level, level_max, enemy_class;
    const char* arsenal;
    const char* loot;
    uint32_t slots_min, slots_max;
    float xp, scale;
    const char* model;
    const char* graph;
};
const Raw kRaw[] = {
#include "../catalog_data.inc"
};
constexpr uint32_t kEnemy = 1, kWildlife = 2;
constexpr uint32_t kBoss = 1, kBossBar = 64;

int failures = 0, passes = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    ok ? ++passes : ++failures;
}

const Raw* by_guid(const char* g) {
    for (const auto& r : kRaw)
        if (std::strcmp(r.guid, g) == 0) return &r;
    return nullptr;
}

std::string lower(const char* s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

void expect(const char* guid, const char* name, uint32_t kind, bool boss) {
    const Raw* r = by_guid(guid);
    check(r != nullptr, std::string(name) + " (" + guid + ") is in the shipped catalog");
    if (!r) return;
    check(std::strcmp(r->name, name) == 0, std::string(guid) + " is named " + name + " (catalog: " + r->name + ")");
    check(r->kind == kind, std::string(name) + " has kind " + std::to_string(kind) + " (catalog: " + std::to_string(r->kind) + ")");
    check(((r->flags & kBoss) != 0) == boss, std::string(name) + (boss ? " is a boss" : " is no boss"));
}

}  // namespace

int main() {
    const size_t n = sizeof kRaw / sizeof kRaw[0];
    // Patch #2: the Winter Hearth pet (wildlife + animal components, like the game's other pets) and its placement helper
    expect("9cbf15bd-0948-42db-9988-d0ee8de944d8", "Animal_Wildlife_Piglet_01_CozyWinterDLC_AG2", kWildlife, false);
    expect("01dd7e25-a317-494c-9d7b-0a90194b241c", "PLACEMENT_HELPER_Animal_Pet_Piglet01_CozyWinterDLC", kWildlife, false);
    // Patch #2: the new Scavengers; the two Heavies are the mini-bosses (Boss component), each with a boss-bar variant
    expect("344670cd-c4dc-4c01-a649-f72ad30fd3f9", "Enemy_Scavenger_ColdHeights_Melee_Bully", kEnemy, false);
    expect("ab565d00-6db8-46ee-8f94-fc7713492722", "Enemy_Scavenger_Coldheights_Melee_Weakling_Shielded", kEnemy, false);
    expect("8c142c41-2e93-4725-ae2a-65f8b4d4da8d", "Enemy_Scavenger_DeepForest_Heavy", kEnemy, true);
    expect("2bb1cfb2-da5a-4769-b8ff-88c3b9083b28", "Enemy_Scavenger_Desert_Heavy", kEnemy, true);
    const Raw* bar = by_guid("160c28c5-9aef-4408-a58b-efe01657f8b7");
    check(bar && (bar->flags & kBossBar), "Enemy_Scavenger_Desert_Heavy_BossHealthBar shows a boss bar");

    std::set<std::string> guids;
    bool unique = true, kinds = true, ordered = true;
    for (size_t i = 0; i < n; ++i) {
        unique &= guids.insert(kRaw[i].guid).second;
        kinds &= kRaw[i].kind >= 1 && kRaw[i].kind <= 4;
        if (i) {
            const std::string a = lower(kRaw[i - 1].name), b = lower(kRaw[i].name);
            ordered &= a < b || (a == b && std::strcmp(kRaw[i - 1].guid, kRaw[i].guid) < 0);
        }
    }
    check(unique, "every GUID once (" + std::to_string(n) + " rows)");
    check(kinds, "every kind is 1 (enemy AI) to 4 (villager)");
    check(ordered, "rows in the generator's order (name in lower case, then GUID)");
    std::printf("%d passed, %d failed\n", passes, failures);
    return failures ? 1 : 0;
}
