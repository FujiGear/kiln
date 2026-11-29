// SPDX-License-Identifier: MIT
// Host test of kiln:stationMenus (stationmenus_registry.cpp; the Gate's declared registries, lane G13): a mod's layout from
// kiln.stationmenus becomes the registry's entry, a data pack's edit of a recipe's set and a tab's icon gives the registry's
// own layer above the mod's (what kiln.stationmenus exports and draws), the mod's new layout keeps the edit, and the
// registry's layer goes with the mod's.
#include "../menulayout.cpp"
#include "../stationmenus_registry.cpp"

#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "../registry/compose.h"

namespace kc {
const KilnApi* g_api = nullptr;
KilnOwner g_owner = 9;  // kiln-content's own owner: the registry's layers
void logf(int, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    std::vfprintf(stderr, fmt, a);
    std::fputc('\n', stderr);
    va_end(a);
}
}  // namespace kc

using namespace kc::registry;
using nlohmann::json;

static int g_pass = 0, g_fail = 0;
#define CHECK(c, what)                                                \
    do {                                                              \
        if (c) ++g_pass;                                              \
        else ++g_fail, std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); \
    } while (0)

static const char* kLayout =
    R"({"baseWorkshopId":1302892403,"definition":{"id":"724d7b7b-a362-566b-b0a7-5088f219266f","key":"forge.menu","mod":"menu-example"},)"
    R"("format":1,"origin":{"mod":"menu-example","stationKey":"forge","workshopGuid":"66b9e41a-34d5-51c4-8cec-36c189ab26cc","workshopId":2947643217},)"
    R"("tabs":[{"iconFromTab":0,"id":"27d00d31-a7ce-56d9-ab60-e2c50c02427d","key":"metal","name":{"de":"Metall","en":"Metal"},"sets":[)"
    R"({"heading":null,"id":"90598091-ecc6-50ab-bcb9-0941439c2e80","key":"main","recipes":[{"key":"menu-example:reclaim","recipeId":3112649734},)"
    R"({"key":"menu-example:bolts","recipeId":3696751007}]},{"heading":{"*":"Fine work"},"id":"90598091-ecc6-50ab-bcb9-0941439c2e81","key":"fine","recipes":[]}]}]})";

static json exported() { return json::parse(kc::ml::export_layouts()); }
static std::vector<uint32_t> set_recipes(const json& menu, size_t tab, size_t set) {
    std::vector<uint32_t> out;
    for (const json& r : menu["tabs"][tab]["sets"][set]["recipes"]) out.push_back(r["recipeId"].get<uint32_t>());
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "../../../../schema/registry/kiln";
    std::ifstream f(dir + "/stationMenus.json");
    std::stringstream ss;
    ss << f.rdbuf();
    declared::Host& h = declared::host();
    std::vector<std::string> errs;
    Schema known;
    RegistrySpec items;
    items.name = "items";
    known.registries["items"] = items;
    CHECK(h.declare_text(ss.str(), "kiln", "kiln:stationMenus", 0, true, known, &errs), "kiln:stationMenus declares");
    for (const auto& e : errs) std::printf("  %s\n", e.c_str());
    kc::ml::bind_registry();

    // a mod defines its layout: the registry's entry
    KilnHandle mod_layer = 0;
    uint64_t gen = 0;
    std::string state, error;
    CHECK(kc::ml::define(5, kLayout, &mod_layer, &gen, &state, &error) == KILN_OK, "the mod's layout");
    kc::ml::registry_changed(5);  // the C table's hook (t_define)
    std::string out;
    CHECK(h.read(0, "kiln:stationMenus", "menu-example:forge.menu", "workshop", &out) == KILN_OK && out == "2947643217", "the layout is an entry");
    CHECK(h.read(0, "kiln:stationMenus", "menu-example:forge.menu", "placement", &out) == KILN_OK &&
              json::parse(out).size() == 2 && json::parse(out)[1]["recipe"] == 3696751007u && json::parse(out)[1]["set"] == 0, "its placement");

    // the stage: a data pack moves bolts to the second set and gives the tab another icon
    Schema schema = known;
    h.merge_into(&schema);
    BaseModel base;
    h.base_into(&base);
    Batch b;
    std::vector<Refusal> refused;
    std::string err;
    CHECK(parse_batch(std::string(R"({"ir": 1, "mod": "tidy-menus", "stage": "alter", "source": "content/menus.json", "edits": [
        {"registry": "kiln:stationMenus", "select": {"id": "menu-example:forge.menu"}, "field": "placement[1].set", "op": 1},
        {"registry": "kiln:stationMenus", "select": {"id": "menu-example:*"}, "field": "tabs[0].icon", "op": 3}]})"), schema, &b, &refused, &err),
          "a pack edits kiln:stationMenus");
    CHECK(refused.empty(), "nothing refused");
    ModInput m;
    m.id = "tidy-menus";
    m.batches.push_back(b);
    const Result r = compose(schema, base, {}, {m});
    for (const auto& x : r.refused) std::printf("  refused: %s\n", x.reason.c_str());
    h.take(r, {m});
    json menus = exported()["menus"];
    CHECK(menus.size() == 1, "one layout per workshop");
    CHECK(set_recipes(menus[0], 0, 0) == std::vector<uint32_t>{3112649734u} && set_recipes(menus[0], 0, 1) == std::vector<uint32_t>{3696751007u},
          "the drawn layout has bolts in the second set");
    CHECK(menus[0]["tabs"][0]["iconFromTab"] == 3, "and the tab's icon");
    CHECK(menus[0]["tabs"][0]["name"]["en"] == "Metal", "names stay the layout's");

    // the mod's new layout (one more recipe): the edit stays, the new recipe where the mod put it
    json next = json::parse(kLayout);
    next["tabs"][0]["sets"][0]["recipes"].push_back({{"key", "menu-example:plates"}, {"recipeId", 1001u}});
    CHECK(kc::ml::define(5, next.dump(), &mod_layer, &gen, &state, &error) == KILN_OK, "the mod's new layout");
    kc::ml::registry_changed(5);
    menus = exported()["menus"];
    CHECK(set_recipes(menus[0], 0, 0) == (std::vector<uint32_t>{3112649734u, 1001u}) && set_recipes(menus[0], 0, 1) == std::vector<uint32_t>{3696751007u},
          "the registry's layer follows the mod's new layout, the edit kept");

    // a place the layout does not have keeps the recipe where the layout put it
    uint64_t change = 0;
    std::string rep;
    CHECK(h.change(77, "tidy-menus", R"({"ir": 1, "mod": "tidy-menus", "stage": "alter", "edits": [
        {"registry": "kiln:stationMenus", "select": {"id": "menu-example:forge.menu"}, "field": "placement[0].tab", "op": 9}]})", &change, &rep) == KILN_OK, "a live change");
    menus = exported()["menus"];
    CHECK(set_recipes(menus[0], 0, 0) == (std::vector<uint32_t>{3112649734u, 1001u}), "tab 9 does not exist: reclaim stays");
    CHECK(h.revert(77, change) == KILN_OK, "revert");

    // the mod's layout goes: the registry's layer goes with it
    CHECK(kc::ml::remove(5, mod_layer, &gen) == KILN_OK, "the mod removes its layout");
    kc::ml::registry_changed(5);
    CHECK(exported()["menus"].empty(), "nothing is left of the layout");
    std::printf("stationmenus-registry-test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
