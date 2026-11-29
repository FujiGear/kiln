// SPDX-License-Identifier: MIT
// kiln.npcai's shield of villagers with a combat body (since 0.2.0-dev.31.33): in a start with combat bodies, a villager
// with Health is no one's hostile target until his mod's order (kiln.combat.villagers) says he fights and may be attacked;
// a villager without Health, and every start without bodies, is the game's. Real service, fake game leaves.
#include <cassert>
#include <iostream>
#include "../npcai.cpp"

namespace {
thread_local bool test_tick = true;
// entities: 1 a player, 2 a Vukah, 3 Gunther (a villager with a combat body), 4 Hannah (a villager without one), 5 a
// villager with a combat body that appears later
uint8_t factions[6] = {0, 7, 3, 7, 7, 7};
bool exists[6] = {false, true, true, true, true, false};
bool has_health[6] = {false, true, true, true, false, true};
bool is_villager[6] = {false, false, false, true, true, true};
constexpr uint32_t kFaction = 1, kNpc = 2, kHealth = 3;
bool body_row = true;
uint32_t gunther_mode = KILN_VILLAGER_CIVILIAN, gunther_flags = 0;
bool game_hostile(const uint8_t* a, const uint8_t* b) { return a && b && *a != *b; }
bool game_val(uint8_t a, uint8_t b) { return a != b; }
bool game_friend(const uint8_t* a, const uint8_t* b) { return a && b && *a == *b; }
bool game_opt(const uint8_t* a, const uint8_t* b, const void*) { return game_friend(a, b); }
bool game_friend_val(uint8_t a, uint8_t b) { return a == b; }
void tick() { on_pre(nullptr, nullptr); }
// one scan for new villagers every kVbScanEvery Pre runs
void ticks(uint64_t n) { for (uint64_t i = 0; i < n; ++i) tick(); }
}  // namespace

int main() {
    KilnApi api{};
    api.on_tick_thread = [] { return test_tick; };
    api.server_world = [] { return uintptr_t{0x1000}; };
    api.log = [](KilnOwner, int32_t, KilnStr) {};
    static KilnCapsApi caps{};
    caps.find = [](KilnStr name, KilnCapRow* out) -> KilnResult {
        if (std::string(name.ptr, name.len) != "villagers.combat.body") return KILN_ERR_NOT_FOUND;
        out->state = body_row ? KILN_CAP_AVAILABLE : KILN_CAP_UNAVAILABLE;
        return KILN_OK;
    };
    static KilnVillagerGuardApi guard{};
    guard.header.size = sizeof guard;
    guard.mode = [](KilnEntity e, uint32_t* flags) -> uint32_t {
        if (flags) *flags = e == 3 ? gunther_flags : 0;
        return e == 3 ? gunther_mode : static_cast<uint32_t>(KILN_VILLAGER_CIVILIAN);
    };
    api.service = [](KilnStr name, uint32_t) -> const void* {
        const std::string n(name.ptr, name.len);
        if (n == KILN_CAPS_SERVICE) return &caps;
        if (n == KILN_VILLAGER_GUARD_SERVICE) return &guard;
        return nullptr;
    };
    g_api = &api;
    static KilnWorldApi world{};
    world.exists = [](KilnEntity e) { return e < 6 && exists[e]; };
    world.component = [](KilnEntity e, uint32_t hash, uint32_t* n) -> const void* {
        *n = 1;
        if (e >= 6 || !exists[e]) return nullptr;
        if (hash == kFaction) return &factions[e];
        if (hash == kHealth) return has_health[e] ? &factions[e] : nullptr;
        if (hash == kNpc) return is_villager[e] ? &factions[e] : nullptr;
        return nullptr;
    };
    world.find = [](uint32_t hash, KilnEntity* out, uint32_t cap, uint32_t* count) -> KilnResult {
        *count = 0;
        for (KilnEntity e = 1; e < 6; ++e)
            if (exists[e] && hash == kNpc && is_villager[e] && *count < cap) out[(*count)++] = e;
        return KILN_OK;
    };
    g_world = &world;
    g_faction_hash = kFaction, g_npc_hash = kNpc, g_health_hash = kHealth;
    g_guard = &guard;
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

    // the first Pre: bodies are here, the scan finds Gunther (Health) and not Hannah (none); the hooks go in for him
    tick();
    assert(g_vb_armed && g_bodies.size() == 1 && g_bodies.count(3) && g_shielded.count(3));
    assert(g_installed == 31 && g_answering);
    assert(!hk_hostile(&factions[2], &factions[3]));   // the Vukah does not fight the civilian Gunther
    assert(hk_hostile(&factions[2], &factions[1]));    // nor is anything else changed: it fights the player
    assert(hk_friend(&factions[1], &factions[3]));     // friendship is the game's
    assert(!hk_hostile(&factions[2], &factions[4]) == !game_hostile(&factions[2], &factions[4]));  // Hannah: the game's answer
    // his mod orders him to fight, not targetable: still shielded; targetable: the game decides again
    gunther_mode = KILN_VILLAGER_FIGHTING;
    tick();
    assert(!hk_hostile(&factions[2], &factions[3]));
    gunther_flags = KILN_VILLAGER_TARGETABLE;
    tick();
    assert(g_shielded.empty() && hk_hostile(&factions[2], &factions[3]));
    assert(!g_answering);  // nothing to answer for: the links go out as for any idle spell
    // downed: shielded again, at the next Pre
    gunther_mode = KILN_VILLAGER_DOWNED;
    tick();
    assert(g_answering && !hk_hostile(&factions[2], &factions[3]));
    gunther_mode = KILN_VILLAGER_CIVILIAN, gunther_flags = 0;
    // a villager with a body appears: shielded from the next scan
    exists[5] = true;
    tick();
    assert(!g_bodies.count(5));
    ticks(kVbScanEvery);
    assert(g_bodies.count(5) && g_shielded.count(5) && !hk_hostile(&factions[2], &factions[5]));
    // he is gone: his slot dies with him (a new entity at the same address is not shielded)
    {
        safetyhook::Context c{0x1000, 5};
        hk_destroy(c);
    }
    assert(hk_hostile(&factions[2], &factions[5]));
    exists[5] = false;
    tick();
    assert(!g_bodies.count(5));
    // the world stops: everything is forgotten, the next world's first scan finds them again
    KilnWorldEvent stop{};
    stop.kind = KILN_WORLD_SERVER, stop.event = KILN_WORLD_STOPPING;
    on_world(&stop, nullptr);
    assert(g_bodies.empty() && g_shielded.empty());
    g_vb_pre = 0;
    tick();
    assert(g_bodies.count(3) && !hk_hostile(&factions[2], &factions[3]));

    // a start without combat bodies: nothing is scanned, nothing hooked for villagers
    clear_entities();
    g_vb_checked = false, g_vb_armed = false, g_vb_pre = 0;
    body_row = false;
    tick();
    assert(!g_vb_armed && g_bodies.empty() && g_shielded.empty());
    ticks(kVbScanEvery + 1);
    assert(g_bodies.empty() && !g_answering);
    std::cout << "npcai shield-test: ok" << std::endl;
}
