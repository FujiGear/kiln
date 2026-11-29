// SPDX-License-Identifier: MIT
// Execute the production hook bodies with fake trampolines and the real synchronized rule snapshots.
#define KILN_RULES_HOST_TEST
#include "rules.cpp"
#include "creative.cpp"

#include <cstdlib>
#include <string>
#include <thread>

// flight.cpp is not part of this test (flight_math_test.cpp checks its decisions)
namespace kiln_rules_flight {
void counters(uint64_t* a, uint64_t* b, uint64_t* c, uint64_t* d) { *a = *b = *c = *d = 0; }
}  // namespace kiln_rules_flight

namespace {
int failures = 0, payments = 0, removals = 0, fog_calls = 0;
void check(bool ok, const char* message) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", message);
    failures += !ok;
}
uint32_t pay(void*, int64_t*, uint32_t, uint32_t, void*) { ++payments; return 9; }
kiln_rules_creative::Result12* remove_items(kiln_rules_creative::Result12* out, void*, uint32_t, uint32_t, uint64_t, uint32_t) {
    ++removals; out->error = 1; out->value = 1; return out;
}
void fog(void*, const float*, float range) {
    ++fog_calls;
    if (range > 120) throw 1; // widened discovery can fault while the game's original range still works
}
void fog_record(void*, const float*, float) { ++fog_calls; }

// kiln.flame and a game API with no symbols, for the Creative Mode check
bool flame_on = false;
int flame_asks = 0;
bool KILN_CALL flame_running(KilnStr id) { ++flame_asks; return flame_on && std::string(id.ptr, id.len) == "creative"; }
const KilnFlameApi flame_table = {{sizeof(KilnFlameApi), KILN_FLAME_VERSION}, nullptr, nullptr, &flame_running, nullptr};
// kiln-flame 1.1.0's symbols(): what <game>\mods\creative holds for this game build
uint32_t flame_symbols_state = KILN_FLAME_SYMBOLS_FOUND;
uint32_t KILN_CALL flame_symbols(KilnStr id, KilnStr* file) {
    static const char sigs[] = "S:\\Enshrouded\\mods\\creative\\sigs\\6AEB144C-2A3F000.json";
    if (file) *file = KilnStr{sigs, sizeof sigs - 1};
    return std::string(id.ptr, id.len) == "creative" ? flame_symbols_state : KILN_FLAME_SYMBOLS_UNKNOWN;
}
KilnFlameApi flame_table_symbols = {{sizeof(KilnFlameApi), KILN_FLAME_VERSION}, nullptr, nullptr, &flame_running, nullptr, &flame_symbols};
// an older kiln-flame: the four functions of 1.0.0 only, its header.size says so
const KilnFlameApi flame_table_old = {{offsetof(KilnFlameApi, symbols), KILN_FLAME_VERSION}, nullptr, nullptr, &flame_running, nullptr, nullptr};
const KilnFlameApi* flame_published_table = &flame_table;
bool flame_published = true;
const void* KILN_CALL api_service(KilnStr name, uint32_t) {
    return flame_published && std::string(name.ptr, name.len) == KILN_FLAME_SERVICE ? flame_published_table : nullptr;
}
uint32_t KILN_CALL api_side() { return KILN_SIDE_CLIENT; }
// the features and symbols this build "has" (empty: none)
std::string features_on, symbols_on;
bool listed(const std::string& list, KilnStr name) { return list.find("," + std::string(name.ptr, name.len) + ",") != std::string::npos; }
bool KILN_CALL api_feature(KilnStr name) { return listed(features_on, name); }
KilnResult KILN_CALL api_symbol(KilnStr name, uintptr_t* out) {
    if (!listed(symbols_on, name)) return KILN_ERR_NOT_FOUND;
    *out = 0x140b2ddd0;  // never called: a hook on it is only recorded
    return KILN_OK;
}
// kiln-items.dll and its dry-run bridge (kiln_stations_craft_preview), when `items_loaded`
bool items_loaded = false;
void* module_export(const wchar_t* module, const char* name) {
    static int bridge = 0;
    return items_loaded && std::wstring(module) == L"kiln-items.dll" && std::string(name) == "kiln_stations_craft_preview" ? &bridge : nullptr;
}
KilnResult KILN_CALL api_constant(KilnStr, int64_t*) { return KILN_ERR_NOT_FOUND; }
}

int main() {
    namespace c = kiln_rules_creative;
    auto rules = kDefault;
    rules.flags = KILN_RULES_FREE_CRAFTING | KILN_RULES_KEEP_CONSUMABLES;
    store(g_players[3], &rules);
    alignas(16) uint8_t tx[256]{};
    c::g_tx_operator = 224;
    auto& actor = *reinterpret_cast<uint32_t*>(tx + 224);
    actor = 3;
    uint8_t before[sizeof tx];
    std::memcpy(before, tx, sizeof tx);
    c::g_recipe_ret = 100;
    c::h_alt.target = reinterpret_cast<void*>(&pay);
    check(c::pay_free(100, tx, 3), "only the recipe payment by its authorized inventory owner is free");
    check(!storage_payment_free(400, 400, 3, 3), "free crafting alone never makes a storage upgrade free");
    check(!c::pay_free(101, tx, 3) && !c::pay_free(100, tx, 4) && !c::pay_free(100, tx, 2000),
          "trades, upgrades, building, other players and station inventories cannot borrow a waiver");
    actor = 4;
    check(!c::pay_free(100, tx, 4), "a second player's craft still pays");
    actor = 2000;
    check(!c::pay_free(100, tx, 2000), "an autonomous station still pays");
    actor = 3;
    kiln::test::caller = 107;
    check(c::hk_alt(tx, nullptr, 3, 10, nullptr) == 0, "flagged recipe payer accepts its exact recipe call");
    kiln::test::caller = 108;
    check(c::hk_alt(tx, nullptr, 3, 1, nullptr) == 9, "flagged recipe payer refuses unrelated return addresses");
    c::g_recipe_ret = 0;
    kiln::test::caller = 7;
    check(c::hk_alt(tx, nullptr, 3, 1, nullptr) == 9 && !c::pay_free(100, tx, 3),
          "a missing recipe call disables both waivers");
    check(payments == 2, "both refused alternate payments ran the original payer exactly once");
    check(std::memcmp(before, tx, sizeof tx) == 0, "waivers never queue removals or outputs, including multi-craft payments");
    c::g_recipe_ret = 100;
    check(!c::pay_free(100, nullptr, 3), "a missing transaction does not get a free payment");
    store(g_players[3], nullptr);
    check(!c::pay_free(100, tx, 3), "revoking free crafting takes effect on the next repeated craft");
    store(g_players[3], &rules);

    c::h_remove.target = reinterpret_cast<void*>(&remove_items);
    c::g_ammo_ret = 200;
    c::g_cost_ret = 300;
    c::g_buff_ret = 250;  // food and potions: ApplyBuffEvent's consume
    c::Result12 out{};
    for (auto ret : {uintptr_t{200}, uintptr_t{300}, uintptr_t{250}}) {
        kiln::test::caller = ret;
        out = {1, {}, 1, 1};
        check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 1) == &out && out.error == 0 && out.zero == 0 && out.value == 0,
              "each consume site returns success with no removal for the rule's player");
    }
    kiln::test::caller = 201;
    check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 1)->error == 1, "other inventory-removal callers still remove items");
    kiln::test::caller = 251;
    check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 1)->error == 1, "buff application outside the exact consume call cannot borrow a waiver");
    kiln::test::caller = 250;
    check(c::hk_remove(&out, tx, 4, 7, uint64_t{8}, 1)->error == 1, "food consumed by another player is still removed");
    kiln::test::caller = 200;
    check(c::hk_remove(&out, tx, 4, 7, uint64_t{8}, 1)->error == 1, "consumption by another player still removes items");
    check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 2)->error == 1, "consume waiver requires the pinned one-item removal");
    store(g_players[3], nullptr);
    check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 1)->error == 1, "revoking kept consumables takes effect immediately");
    check(removals == 6, "unrelated removals ran the game's path exactly once each");
    check(std::memcmp(before, tx, sizeof tx) == 0, "kept consumables queue neither removals nor duplicate replacement items");

    // The craft buttons (AlphaNovaLight, 0.2.0-dev.31.31: Craft needed the materials with free crafting on): kiln-items'
    // crafting-menu dry run asks kiln_rules_free_crafting_preview whether the local player crafts free.
    store(g_local, nullptr);
    store(g_players[3], &rules);  // the server world's player 3 (a hosting game's own player, or a guest) crafts free
    check(!kiln_rules_free_crafting_preview(0) && !kiln_rules_free_crafting_preview(1),
          "a server player's free-crafting rule never makes the local crafting menu's dry run free");
    store(g_players[3], nullptr);
    store(g_local, &rules);
    {
        // ... and the other way round: the local player's rule (a guest's game told by its server, or edited) never makes
        // a real craft free. The server world's payment reads only the server's rules for the transaction's operator.
        kiln::test::caller = 107;
        const int paid = payments;
        check(!c::pay_free(100, tx, 3) && c::hk_alt(tx, nullptr, 3, 1, nullptr) == 9 && payments == paid + 1,
              "a local FREE_CRAFTING without the server's rule leaves both real recipe payments to the game");
    }
    {
        const auto counted = c::S.craft_ui.load();
        check(kiln_rules_free_crafting_preview(0) == 1 && c::S.craft_ui == counted,
              "the local player's FREE_CRAFTING makes the menu's dry run free; asking counts nothing");
        check(kiln_rules_free_crafting_preview(1) == 1 && c::S.craft_ui == counted + 1,
              "an answered dry run is counted once (creative status craft_ui)");
        KilnRulesCreative cs{};
        cs.size = sizeof cs;
        check(c::creative_status(&cs) == KILN_OK && cs.craft_ui == counted + 1, "the creative status reports the answered dry runs");
    }
    {
        auto keep_only = kDefault;
        keep_only.flags = KILN_RULES_KEEP_CONSUMABLES;
        store(g_local, &keep_only);
        const auto counted = c::S.craft_ui.load();
        check(!kiln_rules_free_crafting_preview(1) && c::S.craft_ui == counted,
              "other local rules (kept consumables alone) leave the dry run the game's, and count nothing");
    }
    store(g_local, nullptr);
    check(!kiln_rules_free_crafting_preview(0), "revoking the local rule gives the dry run back to the game at once");

    c::h_fog.target = reinterpret_cast<void*>(&fog);
    c::g_map_mode = KILN_RULES_MAP_RADIUS;
    c::g_map_radius = 200;
    bool fault = false;
    try { c::hk_fog(nullptr, nullptr, 120); } catch (...) { fault = true; }
    check(!fault && fog_calls == 2, "a widened discovery fault falls back to the game's original range");
    c::g_sweep_fow = c::g_done_fow = tx;
    c::reset_map();
    check(c::g_map_mode == KILN_RULES_MAP_DEFAULT && !c::g_sweep_fow && !c::g_done_fow,
          "world lifecycle clears the map mode and sweep identity even if the next world reuses the address");
    c::h_fog.target = reinterpret_cast<void*>(&fog_record);
    c::g_map_mode = KILN_RULES_MAP_WHOLE;
    float map[2] = {10240, 10240};
    bool bounded = true;
    for (int frame = 0; frame < 120; ++frame) {
        const auto was = fog_calls;
        c::hk_fog(map, nullptr, 120);
        bounded &= fog_calls - was <= 1 + creative_math::kSweepPerFrame;
    }
    check(bounded && c::g_done_fow == map, "the whole map completes with at most four added discover calls per frame");
    const auto was = fog_calls;
    c::hk_fog(map, nullptr, 120);
    check(fog_calls == was + 1, "a completed sweep adds no more discovery work");
    c::reset_map();
    c::g_map_mode = KILN_RULES_MAP_WHOLE;
    map[0] = 0;
    const auto faults = c::S.faults.load();
    c::hk_fog(map, nullptr, 120);
    check(c::S.faults == faults + 1 && c::g_done_fow == map, "an unknown map layout disables the sweep for that object");
    c::g_hooks = KILN_RULES_HOOK_CRAFT | KILN_RULES_HOOK_CONSUME;
    c::pay_hook_failed();
    check(c::g_hooks == KILN_RULES_HOOK_CONSUME && !c::h_alt && !c::pay_free(100, tx, 3),
          "failure to install the shared payer disables both recipe waivers while leaving consumption available");

    KilnApi api{};
    api.service = &api_service;
    api.side = &api_side;
    api.feature = &api_feature;
    api.symbol = &api_symbol;
    api.constant = &api_constant;
    std::string off;
    flame_published = false;
    check(c::install(&api, 0, off) == 0 && off.find("Creative Mode") == std::string::npos && !c::flame_creative(),
          "without kiln-flame the creative hooks install as before (here: no symbols)");
    flame_published = true;
    off.clear();
    check(c::install(&api, 0, off) == 0 && off.find("Creative Mode") == std::string::npos, "kiln-flame without Creative Mode changes nothing");
    {
        // Craft buttons on a client: the menus' own dry run (kiln-items, feature stations.craft_ui), never a hook on the
        // status cache. Before: rules/client.CraftableAmount was hooked and its status raised to the amount asked.
        test_module_export = &module_export;
        features_on = ",rules.craft_ui,stations.craft_ui,";
        symbols_on = ",rules/client.CraftableAmount,";
        items_loaded = true;
        const int attempts = kiln::test::attempts;
        off.clear();
        check(c::install(&api, 0, off) == KILN_RULES_HOOK_CRAFT_UI && off.find("craft buttons") == std::string::npos,
              "with kiln-items' dry run the craft buttons are on");
        check(kiln::test::attempts == attempts, "nothing is hooked for the craft buttons (the menu's status cache is left alone)");
        items_loaded = false;
        off.clear();
        check(c::install(&api, 0, off) == 0 && off.find("craft buttons (stations.craft_ui)") != std::string::npos &&
                  kiln::test::attempts == attempts,
              "without kiln-items' bridge the craft buttons are off and say why; the status cache is still not hooked");
        items_loaded = true;
        features_on = ",rules.craft_ui,";
        off.clear();
        check(c::install(&api, 0, off) == 0 && off.find("craft buttons (stations.craft_ui)") != std::string::npos,
              "rules.craft_ui alone (the status cache's symbol) no longer turns the craft buttons on");
        features_on.clear();
        symbols_on.clear();
        items_loaded = false;
        test_module_export = nullptr;
    }
    flame_on = true;
    off.clear();
    const int asks = flame_asks;
    check(c::install(&api, 0, off) == 0 && off.find("(Creative Mode runs)") != std::string::npos && flame_asks == asks + 1,
          "with Creative Mode running nothing is hooked, before any symbol lookup, and status says why");
    flame_on = false;
    check(c::flame_creative() && flame_asks == asks + 1, "once seen running, Creative Mode stays seen (its hooks stay too)");
    {
        // Creative Mode that cannot work: kiln-flame started it, but the folder it reads (<game>\mods\creative) has no
        // symbol file for this build and no recipes, so it switched its game features off (the player's start of
        // 2026-11-11: run from the Library, "No recipes at ...\mods\creative\symbols: game features stay disabled").
        // Kiln's creative hooks must not stay off for it; a mod that may still resolve the build keeps them off.
        c::g_flame = false;
        flame_on = true;
        flame_published_table = &flame_table_symbols;
        flame_symbols_state = KILN_FLAME_SYMBOLS_NONE;
        off.clear();
        check(!c::flame_creative() && c::install(&api, 0, off) == 0 && off.find("Creative Mode runs") == std::string::npos && !c::idle(),
              "a Creative Mode without symbols for this build leaves Kiln's creative hooks on");
        flame_symbols_state = KILN_FLAME_SYMBOLS_RECIPES;
        check(c::flame_creative() && c::idle(), "a Creative Mode that may resolve this build from its recipes keeps them off");
        c::g_flame = false;
        flame_symbols_state = KILN_FLAME_SYMBOLS_FOUND;
        check(c::flame_creative(), "a Creative Mode with its symbol file for this build keeps them off");
        c::g_flame = false;
        flame_published_table = &flame_table_old;
        check(c::flame_creative(), "an older kiln-flame (no symbols()) is still asked whether Creative Mode runs");
        flame_published_table = &flame_table;
        flame_on = false;
        c::g_flame = true;  // as the checks above left it: Creative Mode seen running
    }
    store(g_players[3], &rules);
    c::g_recipe_ret = 100;
    check(!c::pay_free(100, tx, 3), "late Creative Mode disables an already installed recipe waiver");
    const int old_removals = removals;
    kiln::test::caller = 250;
    check(c::hk_remove(&out, tx, 3, 7, uint64_t{8}, 1)->error == 1 && removals == old_removals + 1,
          "late Creative Mode makes installed food hooks call the original exactly once");
    store(g_local, &rules);
    check(!kiln_rules_free_crafting_preview(1), "late Creative Mode gives the crafting menu's dry run back to the game");
    const int old_fog = fog_calls;
    c::hk_fog(map, nullptr, 120);
    check(fog_calls == old_fog + 1, "late Creative Mode disables installed map widening and sweeps");
    struct { uint64_t prefix; uint64_t canary; } short_status{8, 0x12345678};
    check(c::creative_status(reinterpret_cast<KilnRulesCreative*>(&short_status)) == KILN_OK && short_status.canary == 0x12345678,
          "the new creative status fields never overrun an older caller's prefix");
    static_assert(sizeof(KilnRulesCreative) == 80 && offsetof(KilnRulesCreative, flight_takeoffs) == 56);
    std::printf("creative hooks: %d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
