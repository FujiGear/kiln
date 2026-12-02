// SPDX-License-Identifier: MIT
// respec-apis: respec_pay_sources (craft_sources.h), the order kiln.stations' respec_sources reports: the payer's own
// sources (the bag, the base's Magic chests with access) and then the respec links as the payment adapter merges them.
#include <cstdio>
#include <map>
#include <set>
#include <vector>

#include "../craft_sources.h"

namespace {
int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))
using namespace kitems;
constexpr uint32_t kRune = 0x41a792dc, kPlayer = 3;

CraftSource link(uint32_t container, bool respec = true, bool after = false, uint32_t player = kPlayer,
                 std::vector<uint32_t> items = {}, bool deny = true) {
    CraftSource s;
    s.player = player, s.container = container, s.respec = respec, s.after_outputs = after, s.items = items, s.deny = deny;
    return s;
}

struct World {
    std::map<uint32_t, uint64_t> runes;  // entity -> Runes it holds
    std::set<uint32_t> no_access;        // containers source_access refuses
    int counts = 0;
    auto access() {
        return [this](uint32_t, uint32_t c) { return !no_access.count(c); };
    }
    auto count() {
        return [this](uint32_t e, uint32_t item) -> uint64_t {
            ++counts;
            auto it = runes.find(e);
            return item == kRune && it != runes.end() ? it->second : 0;
        };
    }
};

std::vector<std::pair<uint32_t, uint32_t>> kinds(const std::vector<RespecSourceRow>& rows) {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (const auto& r : rows) out.push_back({r.kind, r.entity});
    return out;
}

void the_payers_order() {
    World w;
    w.runes = {{kPlayer, 2}, {100, 5}, {101, 0}, {102, 1}, {200, 4}, {201, 3}, {202, 9}};
    // links: 201 after outputs, 200 before, 102 is one of the base's chests (counted with the base), 200 again
    const std::vector<CraftSource> links{link(201, true, true), link(200), link(102), link(200), link(202, false)};
    const auto rows = respec_pay_sources(links, kPlayer, kRune, {100, 101, 102}, true, true, w.access(), w.count());
    using P = std::pair<uint32_t, uint32_t>;
    CHECK(kinds(rows) == (std::vector<P>{{KILN_RESPEC_SOURCE_BAG, kPlayer}, {KILN_RESPEC_SOURCE_BASE_CHEST, 100},
                                         {KILN_RESPEC_SOURCE_BASE_CHEST, 102}, {KILN_RESPEC_SOURCE_LINK, 200},
                                         {KILN_RESPEC_SOURCE_LINK, 201}}));
    CHECK(rows[0].holds == 2 && rows[1].holds == 5 && rows[2].holds == 1 && rows[3].holds == 4 && rows[4].holds == 3);
}

void what_the_payer_skips() {
    World w;
    w.runes = {{kPlayer, 0}, {100, 5}, {200, 4}, {300, 6}, {400, 1}, {500, 7}};
    w.no_access = {300};
    const std::vector<CraftSource> links{link(300), link(400, true, false, 9), link(500, true, false, kPlayer, {kRune}, true),
                                         link(200)};
    // no CanAccessInventories: the payer gives no base list; the links' own access check decides each link
    auto rows = respec_pay_sources(links, kPlayer, kRune, {100}, false, true, w.access(), w.count());
    using P = std::pair<uint32_t, uint32_t>;
    // an empty bag, no base list, 300 refused by the access check, 400 another player's, 500 denies Runes: 200 only
    CHECK(kinds(rows) == (std::vector<P>{{KILN_RESPEC_SOURCE_LINK, 200}}));
    // the respec does not pay from links here: the bag and the base only
    rows = respec_pay_sources(links, kPlayer, kRune, {100}, true, false, w.access(), w.count());
    CHECK(kinds(rows) == (std::vector<P>{{KILN_RESPEC_SOURCE_BASE_CHEST, 100}}));
    // an allow-list naming Runes pays
    rows = respec_pay_sources({link(500, true, false, kPlayer, {kRune}, false)}, kPlayer, kRune, {}, true, true, w.access(), w.count());
    CHECK(kinds(rows) == (std::vector<P>{{KILN_RESPEC_SOURCE_LINK, 500}}));
    // no item resolved: never a link
    CHECK(respec_pay_sources(links, kPlayer, 0, {}, true, true, w.access(), w.count()).empty());
}
}  // namespace

int main() {
    the_payers_order();
    what_the_payer_skips();
    std::printf("respec_price_logic_test: %d pass, %d fail\n", pass, fail);
    return fail ? 1 : 0;
}
