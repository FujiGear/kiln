// SPDX-License-Identifier: MIT
// kiln.net.holds' parts without the game (holds.h): which slots a hold keeps an entity from (the local machine and the
// players it names see it; players not known yet are held from), the parent walk (an altar's children are held with it),
// and the hook's lock-free view while the tick thread publishes (run under TSan by test-net-host.sh).
#include "../holds.h"

#include <cstdio>
#include <string>
#include <thread>

namespace {
int failures = 0;
void check(bool ok, const std::string& why) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", why.c_str());
    failures += !ok;
}
using namespace knet::holds;

// A world: entity -> parent (0: none). 600 is an altar, 601..603 its children, 610 a grandchild, 700 another entity.
bool parent_of(uint32_t id, uint32_t* p) {
    switch (id) {
        case 601: case 602: case 603: *p = 600; return true;
        case 610: *p = 603; return true;
        case 600: case 700: case 800: *p = 0; return true;
        case 900: return false;  // its record cannot be read
        default: *p = id - 1; return true;  // a long chain
    }
}

void test_rows() {
    Holds holds{{600, {}}, {700, {3}}};
    // slot 0: the host (local machine), slot 1: player 2, slot 2: player 3
    const std::vector<Slot> slots{{0, 1, true}, {1, 2, false}, {2, 3, false}};
    const auto r = rows(holds, slots);
    check(r.size() == 2 && r[0].first == 600 && r[0].second == ~1u, "a hold with nobody named: every slot but the host's");
    check(r[1].first == 700 && r[1].second == ~(1u | 4u), "player 3 named: its slot and the host's see it");
    check((r[0].second >> 5) & 1, "a slot without a known player (one who joins later) is held from");
    const auto none = rows({}, slots);
    check(none.empty(), "no holds: no rows");
}

// What wakes a slot's job to send what it kept back (net.cpp recompute_holds_locked -> the resend bit).
void test_lost() {
    const std::vector<Slot> slots{{0, 1, true}, {1, 2, false}, {2, 3, false}};
    const auto held = rows({{600, {}}, {700, {3}}}, slots);
    check(lost(held, held) == 0, "nothing changed: no slot is woken");
    check(lost({}, held) == 0, "a new hold takes, it gives nothing back");
    check(lost(held, rows({{700, {3}}}, slots)) == ~1u, "600 released: every slot it was held from gets its kept ids");
    check(lost(held, rows({{600, {2}}, {700, {3}}}, slots)) == 2u, "player 2 named: only slot 1 is woken");
    check(lost(held, rows({{600, {}}, {700, {}}}, slots)) == 0, "a hold that names fewer players wakes nobody");
    check(lost(held, {}) == (~1u | ~5u), "the world's holds cleared: every held slot is woken");
    // a player who joins later: their slot is held from until known, then woken when the hold names them
    const auto before = rows({{600, {4}}}, slots);
    const std::vector<Slot> joined{{0, 1, true}, {1, 2, false}, {2, 3, false}, {3, 4, false}};
    check(lost(before, rows({{600, {4}}}, joined)) == 8u, "a named player whose slot becomes known: that slot is woken");
}

void test_lookup_and_walk() {
    Table t;
    check(t.slots() == 0 && !held(t, 600, 1, parent_of), "an empty table holds nothing");
    t.publish({{700, 1u << 2}, {600, ~1u}, {0, 5}, {800, 0}});
    uint32_t m = 0;
    check(t.lookup(600, &m) && m == ~1u, "lookup finds a row");
    check(t.lookup(800, &m) && m == 0, "a row with no slot is dropped");
    check(t.lookup(0, &m) && m == 0, "entity 0 is dropped");
    check(t.slots() == (~1u | 4u), "slots() is every row's slots");
    check(held(t, 600, 1, parent_of) && !held(t, 600, 0, parent_of), "the altar is held from slot 1, not from the host's slot 0");
    check(held(t, 602, 1, parent_of) && held(t, 610, 1, parent_of), "its children and a grandchild are held with it");
    check(!held(t, 700, 1, parent_of) && held(t, 700, 2, parent_of), "another entity's row stands on its own");
    check(!held(t, 900, 1, parent_of), "an entity whose parent cannot be read is not held");
    check(!held(t, 600, 40, parent_of), "a slot past 31 is never held");
    t.publish({{1000, 2}});
    check(held(t, 1008, 1, parent_of) && !held(t, 1009, 1, parent_of), "the walk goes up 8 parents and no further");
    t.publish({});
    check(t.slots() == 0 && !held(t, 600, 1, parent_of), "an empty publish lets everything go");
    std::vector<std::pair<uint32_t, uint32_t>> many;
    for (uint32_t i = 1; i <= kMax + 10; ++i) many.emplace_back(i, 2);
    t.publish(many);
    check(t.lookup(kMax, &m) && m == 2 && t.lookup(kMax + 1, &m) && m == 0, "at most kMax rows are kept");
}

void test_concurrent() {
    Table t;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> wrong{0}, reads{0};
    // Readers: 600 is always held from slot 1 in every published table; 700 flips.
    t.publish({{600, 2}});
    std::thread readers[3];
    for (auto& r : readers)
        r = std::thread([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                if (!held(t, 601, 1, parent_of)) wrong.fetch_add(1);
                reads.fetch_add(1, std::memory_order_relaxed);
            }
        });
    for (int i = 0; i < 20000; ++i) {
        if (i & 1) t.publish({{600, 2}, {700, 2}, {650, 4}});
        else t.publish({{600, 2}});
    }
    stop = true;
    for (auto& r : readers) r.join();
    check(wrong.load() == 0, "readers never see a held entity let go while tables are published (" + std::to_string(reads.load()) + " reads)");
}
}  // namespace

int main() {
    test_rows();
    test_lost();
    test_lookup_and_walk();
    test_concurrent();
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
