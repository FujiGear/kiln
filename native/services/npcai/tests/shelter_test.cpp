// SPDX-License-Identifier: MIT
// kiln.npcai's shield of sheltered players (dev.32 next patch, kiln.combat.shelter): a player kiln.combat shelters is no
// enemy's hostile target from the next Pre, and the game's again once unsheltered; between the players' side nothing
// changes; the hooks come and go with the shelter; a player's slot dies with their entity; the world stop forgets them.
// Real service, fake game leaves and a fake kiln.combat.shelter table.
#include <cassert>
#include <iostream>
#include <set>
#include "../npcai.cpp"

namespace {
thread_local bool test_tick = true;
// entities: 1 Alice and 2 Bob (players), 3 a Vukah, 4 Alice's wolf (PlayerAlly), 5 a skeleton (Skeleton)
uint8_t factions[6] = {0, 7, 7, 3, 11, 5};
bool exists[6] = {false, true, true, true, true, true};
constexpr uint32_t kFaction = 1, kNpc = 2, kHealth = 3;
std::set<KilnEntity> sheltered;  // what kiln.combat.shelter says
// the game's Hostile: never between the players' side, otherwise between different factions
bool side(uint8_t f) { return f == 7 || f == 8 || f == 11; }
bool game_hostile(const uint8_t* a, const uint8_t* b) { return a && b && *a != *b && !(side(*a) && side(*b)); }
bool game_val(uint8_t a, uint8_t b) { return a != b && !(side(a) && side(b)); }
bool game_friend(const uint8_t* a, const uint8_t* b) { return a && b && (*a == *b || (side(*a) && side(*b))); }
bool game_opt(const uint8_t* a, const uint8_t* b, const void*) { return game_friend(a, b); }
bool game_friend_val(uint8_t a, uint8_t b) { return a == b || (side(a) && side(b)); }
void tick() { on_pre(nullptr, nullptr); }
const uint8_t* F(int e) { return &factions[e]; }
}  // namespace

int main() {
    KilnApi api{};
    api.on_tick_thread = [] { return test_tick; };
    api.server_world = [] { return uintptr_t{0x1000}; };
    api.log = [](KilnOwner, int32_t, KilnStr) {};
    static KilnCapsApi caps{};
    caps.find = [](KilnStr, KilnCapRow*) -> KilnResult { return KILN_ERR_NOT_FOUND; };  // no villager bodies in this start
    static KilnCombatShelterApi shelter{};
    shelter.header.size = sizeof shelter;
    shelter.list = [](KilnEntity* out, uint32_t cap) -> uint32_t {
        uint32_t n = 0;
        for (KilnEntity e : sheltered) {
            if (out && n < cap) out[n] = e;
            ++n;
        }
        return n;
    };
    api.service = [](KilnStr name, uint32_t) -> const void* {
        const std::string n(name.ptr, name.len);
        if (n == KILN_CAPS_SERVICE) return &caps;
        if (n == KILN_COMBAT_SHELTER_SERVICE) return &shelter;
        return nullptr;
    };
    g_api = &api;
    static KilnWorldApi world{};
    world.exists = [](KilnEntity e) { return e < 6 && exists[e]; };
    world.component = [](KilnEntity e, uint32_t hash, uint32_t* n) -> const void* {
        *n = 1;
        if (e >= 6 || !exists[e]) return nullptr;
        return hash == kFaction ? &factions[e] : nullptr;
    };
    world.find = [](uint32_t, KilnEntity*, uint32_t, uint32_t* count) -> KilnResult {
        *count = 0;
        return KILN_OK;
    };
    g_world = &world;
    g_faction_hash = kFaction, g_npc_hash = kNpc, g_health_hash = kHealth;
    g_storage_offset = 0, g_lifecycle = true;
    static uint8_t destroy_site[32] = {};
    g_destroy_at = reinterpret_cast<uintptr_t>(destroy_site);
    g_at[0] = reinterpret_cast<uintptr_t>(&game_hostile);
    g_at[1] = reinterpret_cast<uintptr_t>(&game_val);
    g_at[2] = reinterpret_cast<uintptr_t>(&game_friend);
    g_at[3] = reinterpret_cast<uintptr_t>(&game_opt);
    g_at[4] = reinterpret_cast<uintptr_t>(&game_friend_val);
    g_resolved = 31;
    assert(prepare());
    // on_ready finds the table (the same lookup the service makes)
    g_shelter = static_cast<const KilnCombatShelterApi*>(
        api.service(KilnStr{KILN_COMBAT_SHELTER_SERVICE, sizeof(KILN_COMBAT_SHELTER_SERVICE) - 1}, KILN_COMBAT_SHELTER_VERSION));
    assert(g_shelter == &shelter);

    // nothing sheltered: no hooks, the game answers
    tick();
    assert(g_sheltered.empty() && !g_answering);
    // Alice sheltered: the hooks go in at the next Pre for her alone
    sheltered = {1};
    tick();
    assert(g_sheltered.count(1) && g_installed == 31 && g_answering);
    assert(!hk_hostile(F(3), F(1)));  // the Vukah does not take her as a target
    assert(!hk_hostile(F(5), F(1)));  // nor does the skeleton
    assert(hk_hostile(F(3), F(2)));   // Bob is the game's: the Vukah fights him
    assert(hk_hostile(F(1), F(3)));   // she still fights the Vukah (player-to-creature is unchanged)
    assert(hk_hostile(F(4), F(3)));   // and so does her wolf
    // between the players' side nothing changes (the game never makes them hostile; PvP is kiln.combat.hostility's)
    assert(!hk_hostile(F(2), F(1)) && !hk_hostile(F(4), F(1)));
    assert(hk_friend(F(2), F(1)) && hk_friend_opt(F(4), F(1), nullptr));
    // the by-value leaves are not per entity: unchanged
    assert(hk_hostile_value(3, 7));
    // Bob too, then Alice is unsheltered: she is the game's again, Bob stays shielded
    sheltered = {1, 2};
    tick();
    assert(!hk_hostile(F(3), F(2)));
    sheltered = {2};
    tick();
    assert(hk_hostile(F(3), F(1)) && !hk_hostile(F(3), F(2)));
    // Bob's entity is destroyed (he leaves): his slot dies at once, before kiln.combat drops his holds
    {
        safetyhook::Context c{0x1000, 2};
        hk_destroy(c);
    }
    assert(hk_hostile(F(3), F(2)));
    exists[2] = false;
    tick();
    assert(g_sheltered.empty());  // gone from the world: not shielded even while still listed
    // he joins again into the same entity and is sheltered again: a fresh lifetime
    exists[2] = true;
    tick();
    assert(g_sheltered.count(2) && g_sheltered[2]->alive.load() && !hk_hostile(F(3), F(2)));
    // the last one is unsheltered: nothing to answer for, the links go out as for any idle spell
    sheltered.clear();
    tick();
    assert(g_sheltered.empty() && !g_answering && hk_hostile(F(3), F(2)));
    // the world stops: forgotten; the next world's Pre reads the list again
    sheltered = {1};
    tick();
    KilnWorldEvent stop{};
    stop.kind = KILN_WORLD_SERVER, stop.event = KILN_WORLD_STOPPING;
    on_world(&stop, nullptr);
    assert(g_sheltered.empty());
    tick();
    assert(g_sheltered.count(1) && !hk_hostile(F(3), F(1)));
    // without kiln.combat.shelter (an older kiln-combat.dll) nothing of this runs
    g_shelter = nullptr;
    tick();
    assert(g_sheltered.empty() && hk_hostile(F(3), F(1)));
    std::cout << "npcai shelter-test: ok" << std::endl;
}
