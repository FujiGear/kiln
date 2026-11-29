// SPDX-License-Identifier: MIT
// gate: binder declared stationMenus (kiln.stationmenus' layouts as the kiln:stationMenus declared registry: Kiln data, no game memory)
// kiln:stationMenus (schema/registry/kiln/stationMenus.json; the Gate's declared registries, lane G13): the crafting-menu
// layouts mods define through kiln.stationmenus (menulayout.cpp) as a registry a data pack or code edits: a recipe's tab and
// set (placement[i]), a tab's icon (tabs[i].icon).
//  - The base: per workshop the newest local layer of every mod (ml::newest_local without the registry's own layer), one
//    entry per layout "<def mod>:<def key>" (lower case). Published again whenever a mod defines or removes a layout.
//  - The resolved values: where they differ from the layout, the registry puts its own layer above it (kiln-content's owner,
//    one per definition), the layout with the recipes moved and the icons set; where they equal it, its layer goes. A place the
//    layout does not have (a tab or set past its end, a tab past 512 recipes) keeps the recipe where the layout put it.
//    Joined clients get the moved layout in the server's snapshot as any layer.
#include <algorithm>
#include <map>
#include <mutex>
#include <set>

#include "content.h"
#include "menulayout.h"
#include "registry/declared.h"

namespace kc::ml {

namespace {

using json = nlohmann::json;
constexpr const char* kRegistry = "kiln:stationMenus";
constexpr size_t kMaxPlaced = 4096;  // the schema's placement maxItems

struct Binder {
    std::mutex mu;
    std::map<std::string, std::string> base;   // entry id -> the layout's canonical record
    std::map<std::string, KilnHandle> mine;    // entry id -> the registry's layer
    std::map<std::string, std::string> mine_text;
    uint64_t sub = 0;
};
Binder& B() {
    static Binder& b = *new Binder();  // never destroyed: subscriptions outlive static destruction order
    return b;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return s;
}

std::string entry_of(const Record& r) { return lower(r.def_mod) + ":" + lower(r.def_key); }

json entry_json(const Record& r, bool* fits) {
    json tabs = json::array(), placement = json::array();
    size_t n = 0;
    for (size_t t = 0; t < r.tabs.size(); ++t) {
        tabs.push_back({{"icon", r.tabs[t].icon}, {"sets", r.tabs[t].sets.size()}});
        for (size_t s = 0; s < r.tabs[t].sets.size(); ++s)
            for (const uint32_t id : r.tabs[t].sets[s].recipes) placement.push_back({{"recipe", id}, {"tab", t}, {"set", s}}), ++n;
    }
    *fits = n <= kMaxPlaced;
    return {{"workshop", r.workshop}, {"baseWorkshop", r.base}, {"tabs", std::move(tabs)}, {"placement", std::move(placement)}};
}

// The layout with the resolved placement and icons, as a record kiln.stationmenus takes (keys and texts as they are).
std::string moved(const std::string& canonical, const json& resolved) {
    json j = json::parse(canonical, nullptr, false);
    if (!j.is_object() || !j["tabs"].is_array()) return canonical;
    json& tabs = j["tabs"];
    if (resolved.contains("tabs") && resolved["tabs"].is_array())
        for (size_t t = 0; t < tabs.size() && t < resolved["tabs"].size(); ++t)
            if (resolved["tabs"][t].is_object() && resolved["tabs"][t].contains("icon") && resolved["tabs"][t]["icon"].is_number_integer()) {
                const int64_t icon = resolved["tabs"][t]["icon"].get<int64_t>();
                if (icon >= 0 && icon < static_cast<int64_t>(kMaxTabs)) tabs[t]["iconFromTab"] = icon;
            }
    // every recipe of the layout and its place; then emptied sets filled in the resolved order
    struct Place {
        size_t tab, set;
        json item;
    };
    std::map<uint32_t, Place> where;
    std::vector<uint32_t> order;
    for (size_t t = 0; t < tabs.size(); ++t)
        for (size_t s = 0; s < tabs[t]["sets"].size(); ++s) {
            for (const json& r : tabs[t]["sets"][s]["recipes"]) {
                const uint32_t id = r.value("recipeId", 0u);
                where[id] = {t, s, r};
                order.push_back(id);
            }
            tabs[t]["sets"][s]["recipes"] = json::array();
        }
    std::vector<size_t> in_tab(tabs.size(), 0);
    std::set<uint32_t> placed;
    auto put = [&](uint32_t id, size_t t, size_t s) {
        const auto w = where.find(id);
        if (w == where.end() || placed.count(id)) return;
        const bool fits = t < tabs.size() && s < tabs[t]["sets"].size() && in_tab[t] < kMaxRecipesPerTab;
        if (!fits) t = w->second.tab, s = w->second.set;
        tabs[t]["sets"][s]["recipes"].push_back(w->second.item);
        ++in_tab[t];
        placed.insert(id);
    };
    if (resolved.contains("placement") && resolved["placement"].is_array())
        for (const json& p : resolved["placement"])
            if (p.is_object() && p.contains("recipe") && p["recipe"].is_number_unsigned())
                put(p["recipe"].get<uint32_t>(), p.value("tab", size_t(99)), p.value("set", size_t(99)));
    for (const uint32_t id : order) {
        const auto& w = where[id];
        put(id, w.tab, w.set);
    }
    return j.dump(-1, ' ', false, json::error_handler_t::strict);
}

void apply(const std::string& text) {
    const json doc = json::parse(text, nullptr, false);
    if (!doc.is_object() || !doc["entries"].is_object()) return;
    Binder& b = B();
    std::vector<std::pair<std::string, std::string>> define_now;  // id, record
    std::vector<std::pair<std::string, KilnHandle>> remove_now;
    {
        std::lock_guard lk(b.mu);
        for (const auto& [id, canonical] : b.base) {
            const json& r = doc["entries"].contains(id) ? doc["entries"][id] : json();
            const std::string want = r.is_object() ? moved(canonical, r) : canonical;
            if (want == canonical) {
                if (const auto m = b.mine.find(id); m != b.mine.end()) remove_now.emplace_back(id, m->second);
            } else if (b.mine_text[id] != want) {
                define_now.emplace_back(id, want);
            }
        }
        for (const auto& [id, h] : b.mine)  // a layout that is gone: its layer goes too
            if (!b.base.count(id)) remove_now.emplace_back(id, h);
    }
    for (const auto& [id, h] : remove_now) {
        uint64_t g = 0;
        remove(g_owner, h, &g);
        std::lock_guard lk(B().mu);
        B().mine.erase(id);
        B().mine_text.erase(id);
    }
    for (const auto& [id, record] : define_now) {
        KilnHandle h = 0;
        uint64_t g = 0;
        std::string state, error;
        if (define(g_owner, record, &h, &g, &state, &error) == KILN_OK) {
            std::lock_guard lk(B().mu);
            B().mine[id] = h;
            B().mine_text[id] = record;
            LOGI("registry: kiln:stationMenus moves layout %s's recipes or icons (%s)", id.c_str(), state.c_str());
        } else {
            LOGW("registry: kiln:stationMenus: layout %s as the registry resolved it was refused: %s; the layout stays as its mod defined it",
                 id.c_str(), error.c_str());
        }
    }
}

void publish() {
    json entries = json::object();
    {
        std::lock_guard lk(B().mu);
        B().base.clear();
        for (const auto& rec : newest_local(g_owner)) {
            bool fits = true;
            json e = entry_json(*rec, &fits);
            const std::string id = entry_of(*rec);
            if (!fits) {
                LOGW("registry: kiln:stationMenus leaves layout %s out: it lists more than 4096 recipes", id.c_str());
                continue;
            }
            entries[id] = std::move(e);
            B().base[id] = rec->canonical;
        }
    }
    std::string why;
    if (!registry::declared::host().provide(kRegistry, "kiln", true, entries, &why))
        LOGW("registry: kiln:stationMenus did not take the layouts: %s", why.c_str());
    // before the stage the stage's end pushes the values (apply); after it provide recomposed and pushed already
}

void on_changed(KilnOwner who) {
    if (who == g_owner) return;  // the registry's own layer
    publish();
}

}  // namespace

void bind_registry() {
    set_registry_hook(&on_changed);
    B().sub = registry::declared::host().subscribe(0, kRegistry, [](const std::string&, const std::string& text, uint64_t) { apply(text); });
}

}  // namespace kc::ml
