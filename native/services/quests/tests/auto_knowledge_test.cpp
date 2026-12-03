// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32.3: the mods' recipes get the player knowledge object every recipe of the game has (Flags, expectedFlags
// 3: flag 0 seen, flag 1 crafted; no knowledge per flag, no XP, no world object), so the crafting menu's "new" mark clears on
// them (docs/re/quests.md "The crafting menu's new mark"). The real compiler and publisher over the synthetic resources of
// bootpack_memory_test.cpp: the one-pass build and the per-mod build's last layer, an id a mod or the game has, the cap.
#define main memory_regression_main
#include "quest_layout_fixture.h"
#include "bootpack_memory_test.cpp"
#undef main

#include <set>

namespace {
constexpr uint32_t kVanillaPlayer = 2;  // base(): the game's one player object
std::vector<uint32_t> ids_from(uint32_t first, size_t n) {
    std::vector<uint32_t> v;
    for (size_t i = 0; i < n; ++i) v.push_back(first + static_cast<uint32_t>(i));
    return v;
}
ModInput recipes_mod(const char* id, std::vector<uint32_t> recipes) {
    ModInput mod;
    mod.id = id;
    mod.recipes = std::move(recipes);
    return mod;
}
// The object the game has for each of its recipes (game data 5d9ef2f1: all 2,542 recipes alike).
bool recipe_shaped(const Bytes& b, uint32_t id) {
    const uint8_t* p = knowledge_find(b.data(), b.size(), true, id);
    if (!p || knowledge_find(b.data(), b.size(), false, id)) return false;
    uint32_t expected = 0, xp = 0;
    std::memcpy(&expected, p + 8, 4);
    std::memcpy(&xp, p + 0x10, 4);
    return p[5] == 0 && p[6] == 1 && p[7] == kFlags && expected == 3 && p[0xc] == 0 && xp == 0 && p[0x14] == 0;
}
size_t player_objects(const Bytes& b) {
    uint32_t w = 0, p = 0;
    return knowledge_counts(b.data(), b.size(), &w, &p) ? p : 0;
}

void one_pass_build() {
    Store store;
    const auto backend = store.backend();
    // a recipe of a mod, the game's own id, and the mod's recipe twice: one object, the game's left as it is
    const auto pack = compile_pack({recipes_mod("lumen", {0x00c0ffee, kVanillaPlayer, 0x00c0ffee})}, backend.game);
    CHECK(pack.ok && pack.any && pack.errors.empty() && pack.shared_failure.empty());
    CHECK(pack.knowledge.size() == 1);
    CHECK(recipe_shaped(pack.res_knowledge, 0x00c0ffee));
    CHECK(player_objects(pack.res_knowledge) == 2);
    CHECK(pack.manifest.contains("autoKnowledge") && pack.manifest["autoKnowledge"].value("objects", 0) == 1);
    CHECK(pack.manifest["mods"].empty());  // no mod's own content: no manifest entry, nothing that could fail a mod
    // the same id tracked by a mod (a KnowledgeBlock Craft): that mod's, with no error, once
    ModInput tracker;
    tracker.id = "tracker";
    tracker.documents = {ojson{{"knowledge", {{"track.r", {{"id", "0x00c0ffee"}, {"track", "craft"}}}}}}};
    const auto both = compile_pack({tracker, recipes_mod("lumen", {0x00c0ffee, 0x00c0ffef})}, backend.game);
    CHECK(both.ok && both.errors.empty());
    CHECK(both.knowledge.size() == 2);
    CHECK(both.manifest["autoKnowledge"].value("objects", 0) == 1);
    CHECK(recipe_shaped(both.res_knowledge, 0x00c0ffee) && recipe_shaped(both.res_knowledge, 0x00c0ffef));
    // no recipes: nothing is built (a game without mods' recipes keeps its own table)
    const auto none = compile_pack({recipes_mod("empty", {})}, backend.game);
    CHECK(!none.any && none.res_knowledge.empty());
    // the per-mod build's own compile leaves them to its last layer
    const auto per_mod = compile_pack({recipes_mod("lumen", {0x00c0ffee})}, backend.game, false);
    CHECK(!per_mod.any && per_mod.knowledge.empty());
}

void last_layer_of_the_per_mod_build() {
    Store store;
    const auto backend = store.backend();
    ModInput quests;  // a mod with its own knowledge, and recipes
    quests.id = "b-quests";
    quests.documents = {ojson{{"knowledge", {{"seen", {{"scope", "both"}}}}}}};
    quests.recipes = {0x0000b001};
    ModInput tracker;  // a later mod tracks the first mod's recipe itself
    tracker.id = "c-tracker";
    tracker.documents = {ojson{{"knowledge", {{"track.r", {{"id", "0x0000a001"}, {"track", "craft"}}}}}}};
    const auto result = bootpack::build({recipes_mod("a-recipes", {0x0000a001, 0x0000a002}), quests, tracker}, backend);
    CHECK(!result.stopped && result.errors.empty());
    std::vector<std::string> committed;
    for (const auto& applied : result.applied) committed.push_back(applied.mod);
    // a mod with only recipes has no layer of its own; the recipes' layer is last
    CHECK(committed == (std::vector<std::string>{"b-quests", "c-tracker", kAutoLayer}));
    CHECK(result.manifest.contains("autoKnowledge") && result.manifest["autoKnowledge"].value("objects", 0) == 2);
    CHECK(result.manifest["autoKnowledge"]["mods"] == (ojson{{"a-recipes", 1}, {"b-quests", 1}}));
    std::set<std::string> ids;
    for (const auto& m : result.manifest["mods"]) ids.insert(m.value("id", ""));
    CHECK(!ids.count(kAutoLayer));  // not a mod: never in the mods' list
    if (!store.layers.empty()) {
        const auto& b = store.layers.back().bytes;
        for (const uint32_t id : {0x0000a001u, 0x0000a002u, 0x0000b001u}) CHECK(recipe_shaped(b, id));
        CHECK(knowledge_find(b.data(), b.size(), false, derive_id("b-quests", "know", "seen")) != nullptr);
        CHECK(player_objects(b) == 1 + 1 + 3);  // the game's, b's own, and three recipes (a001 once: the tracker's)
    }
    for (auto it = result.applied.rbegin(); it != result.applied.rend(); ++it) {
        std::string why;
        CHECK(bootpack::withdraw(*it, backend, &why));
    }
    CHECK(store.layers.empty() && store.original == base());
}

void the_layer_never_stops_a_start() {
    // kiln.assets refuses the recipes' layer: a warning, the mods' layers stay, nothing stops
    Store store;
    auto backend = store.backend();
    const auto put = backend.put;
    uint64_t auto_owner = 0;
    const auto owner = backend.owner;
    backend.owner = [&](const std::string& mod) {
        const uint64_t o = owner(mod);
        if (mod == kAutoLayer) auto_owner = o;
        return o;
    };
    backend.put = [&](uint64_t o, const bootpack::Resource& r, std::string* why) {
        if (o == auto_owner) { *why = "refused here"; return false; }
        return put(o, r, why);
    };
    ModInput quests;
    quests.id = "quests";
    quests.documents = {ojson{{"knowledge", {{"seen", ojson::object()}}}}};
    quests.recipes = {0x00000d01};
    const auto result = bootpack::build({quests}, backend);
    CHECK(!result.stopped && result.errors.empty());
    CHECK(result.applied.size() == 1 && store.layers.size() == 1);
    bool warned = false;
    for (const auto& w : result.warnings) warned |= w.find(kAutoLayer) != std::string::npos && w.find("refused here") != std::string::npos;
    CHECK(warned);
    if (!store.layers.empty()) CHECK(!knowledge_find(store.layers.back().bytes.data(), store.layers.back().bytes.size(), true, 0x00000d01));

    // the game's table cannot be read: with only recipes, a warning in either build, never a shared failure or a stop
    Store bare;
    auto none = bare.backend();
    none.game.read = [](const Guid&, uint32_t, const uint8_t**, size_t*) { return false; };
    const auto stopped = bootpack::build({recipes_mod("only", {0x00000e01})}, none);
    CHECK(!stopped.stopped && stopped.errors.empty() && stopped.applied.empty());
    const auto one = compile_pack({recipes_mod("only", {0x00000e01})}, none.game);
    CHECK(one.shared_failure.empty() && !one.any && one.errors.empty() && !one.warnings.empty());
}

void table_size() {
    Store store;
    const auto backend = store.backend();
    // a large mod set fits: 2,000 recipes
    const auto big = compile_pack({recipes_mod("big", ids_from(0x00100000, 2000))}, backend.game);
    CHECK(big.ok && big.any && big.knowledge.size() == 2000 && big.warnings.empty());
    CHECK(player_objects(big.res_knowledge) == 2001);
    // over the cap: the player table stays at kAutoPlayerCap, one warning names who is left out and how many
    const size_t want = kAutoPlayerCap + 500;
    const auto over = compile_pack({recipes_mod("huge-a", ids_from(0x00200000, want - 600)), recipes_mod("huge-b", ids_from(0x00300000, 600))},
                                   backend.game);
    CHECK(over.ok && over.any);
    CHECK(player_objects(over.res_knowledge) == kAutoPlayerCap);
    const size_t left = want - (kAutoPlayerCap - 1);
    bool told = false;
    for (const auto& w : over.warnings)
        told |= w.find(std::to_string(left) + " recipe(s)") != std::string::npos && w.find("huge-b (" + std::to_string(left) + ")") != std::string::npos;
    CHECK(told);
    // the game's reservation warning does not count the recipes' objects (they hold a state only for recipes a player looked at)
    for (const auto& w : over.warnings) CHECK(w.find("reserves") == std::string::npos);
    // review: the one-pass build counts the mods' own player objects (not in the game's table yet) under the same cap
    ModInput own;
    own.id = "own";
    ojson known = ojson::object();
    for (int i = 0; i < 300; ++i) known["k" + std::to_string(i)] = ojson::object();
    own.documents = {ojson{{"knowledge", known}}};
    const auto capped = compile_pack({own, recipes_mod("many", ids_from(0x00400000, kAutoPlayerCap))}, backend.game);
    CHECK(capped.ok && capped.any && capped.errors.empty());
    CHECK(player_objects(capped.res_knowledge) == kAutoPlayerCap);
    CHECK(capped.manifest["autoKnowledge"].value("objects", 0) == static_cast<int>(kAutoPlayerCap) - 301);
    // the helper itself: an id taken by a mod, an id of the game's other map, 0
    std::vector<std::string> warnings;
    const Bytes b = base();
    const auto defs = auto_recipe_knowledge(b.data(), b.size(), {{"m", {0, 1, kVanillaPlayer, 7, 8}}}, {8}, &warnings);
    CHECK(defs.size() == 1 && defs.front().id == 7 && warnings.empty());  // 1 is the game's world object, 2 its player one
}
}  // namespace

int main() {
    quest_fixture::use();  // the game's quest layouts, as every supported build has them
    one_pass_build();
    last_layer_of_the_per_mod_build();
    the_layer_never_stops_a_start();
    table_size();
    std::printf("auto knowledge: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
