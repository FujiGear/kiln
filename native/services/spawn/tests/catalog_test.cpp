// SPDX-License-Identifier: MIT
// kiln.spawn's template catalog (catalog.cpp) at the size the engine has (12,269 templates on 26430625): find() answers
// as before (exact name, then any case, then the in-game name, then a GUID text; the first in the catalog's order), and a
// name lookup costs microseconds, not a pass over every entry with a lower-case copy of each name. The Gate's spawn action
// resolves its template inside the Gate turn (review of G9: one turn took 145 ms). No game or Wine.
#include <cctype>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "../catalog.h"
#include "host/guid_host.h"

using namespace kspawn;

namespace {
int failures = 0, passes = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    ok ? ++passes : ++failures;
}

Guid guid_of(uint32_t n) {
    Guid g;
    g.b[0] = static_cast<uint8_t>(n), g.b[1] = static_cast<uint8_t>(n >> 8), g.b[2] = static_cast<uint8_t>(n >> 16);
    g.b[3] = 0x5a, g.b[15] = 0xc3;
    return g;
}

std::vector<TemplateRow> engine_rows() {
    std::vector<TemplateRow> rows;
    for (uint32_t i = 0; i < 12269; ++i) {
        TemplateRow r;
        r.guid = guid_of(i + 1);
        char name[64];
        std::snprintf(name, sizeof name, "%s_%05u_AG%u", i % 3 == 0 ? "Enemy_Wildlife" : i % 3 == 1 ? "Prop_Deco" : "Base_Loot", i,
                      i % 7);
        r.name = name;
        r.flags_known = true;
        rows.push_back(r);
    }
    // two engine templates of one name in different cases, and one exact twin: the first in the catalog's order answers
    rows[100].name = "Twin_Template";
    rows[101].name = "twin_template";
    rows[102].name = "Twin_Template";
    return rows;
}

double us_per(int n, const std::string& name) {
    catalog::Entry e;
    const auto t0 = std::chrono::steady_clock::now();
    bool any = false;
    for (int i = 0; i < n; ++i) any |= catalog::find(name, &e);
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / n;
    (void)any;
    return us;
}
}  // namespace

int main() {
    catalog::init();
    const size_t shipped = catalog::count();
    check(shipped > 200, "the shipped catalog loads (" + std::to_string(shipped) + " entries)");
    catalog::Entry first;
    check(catalog::at(0, &first), "the catalog has a first entry");

    const auto t0 = std::chrono::steady_clock::now();
    const size_t engine = catalog::merge_engine(engine_rows());
    const double merge_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(engine == 12269 && catalog::count() >= 12269, "12,269 engine templates merged (" + std::to_string(catalog::count()) + " entries)");
    std::printf("  merge of 12,269 engine templates: %.1f ms\n", merge_ms);

    catalog::Entry e;
    check(catalog::find("Enemy_Wildlife_00003_AG3", &e) && e.guid == guid_of(4), "an engine template by its exact name");
    check(catalog::find("enemy_wildlife_00003_ag3", &e) && e.guid == guid_of(4), "and in any case");
    check(catalog::find("Twin_Template", &e) && e.guid == guid_of(101) && e.name == "Twin_Template",
          "an exact name wins over another case of it (the first of its twins in the catalog's order)");
    catalog::Entry twin_lower;
    check(catalog::find("twin_template", &twin_lower) && twin_lower.name == "twin_template" && twin_lower.guid == guid_of(102),
          "the exact lower-case one is found by its exact name");
    catalog::Entry twin_any;
    check(catalog::find("TWIN_TEMPLATE", &twin_any), "a name in a third case finds one of them");
    {
        // the first in the catalog's order (by lower-case name, then GUID): the smallest GUID of the three
        catalog::Entry best{};
        bool have = false;
        for (size_t i = 0; i < catalog::count(); ++i) {
            catalog::Entry x;
            catalog::at(i, &x);
            std::string l = x.name;
            for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (l == "twin_template") {
                best = x, have = true;
                break;
            }
        }
        check(have && twin_any.guid == best.guid, "any case: the first entry in the catalog's order, as before");
    }
    const Guid g = guid_of(4242);
    check(catalog::find(g.text(), &e) && e.guid == g, "a GUID text finds its template");
    check(catalog::find("{" + g.text() + "}", &e) && e.guid == g, "also in braces");
    check(!catalog::find("No_Such_Template_G9", &e) && !catalog::find("", &e), "an unknown name and an empty one: none");
    // a shipped entry's in-game name (display) still finds it
    bool display_ok = true;
    int displays = 0;
    for (size_t i = 0; i < catalog::count() && displays < 20; ++i) {
        catalog::Entry x;
        catalog::at(i, &x);
        if (x.display.empty()) continue;
        ++displays;
        catalog::Entry y;
        if (!catalog::find(x.display, &y)) display_ok = false;
    }
    check(displays > 0 && display_ok, "a shipped template's in-game name finds a template (" + std::to_string(displays) + " tried)");

    // the cost of one lookup at the engine's size (the Gate turn's budget is 1 ms for everything it runs)
    const double unknown = us_per(200, "No_Such_Template_G9"), known = us_per(200, "base_loot_12266_ag2");
    std::printf("  find over %zu entries: unknown name %.1f us, a name in another case %.1f us\n", catalog::count(), unknown, known);
    check(unknown < 100.0 && known < 100.0, "a name lookup over 12,269 templates takes microseconds (under 100 us)");

    std::printf("catalog_test: %d passed, %d failed\n", passes, failures);
    return failures ? 1 : 0;
}
