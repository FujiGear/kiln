// SPDX-License-Identifier: MIT
// kiln.items' moves within one owner (KILN_ITEMS_MOVE_WITHIN, since 0.2.0-dev.32.11), the pure part (slotmove_logic.h), on
// the host, no game: the request check, the cells a move may take from and fill (a player's equipment, action bar, currency
// and customization pages, the cells a SlotSelection names), what the slot transfer will do (move, merge, swap, no room),
// the after-check that rolls back anything but the planned result (a lost, duplicated or re-made item, another slot
// changed), and the ledger. The engine against a fake inventory world is move_test.cpp's mode "within".
//   g++ -std=c++20 -I native/core/abi native/services/items/tests/slotmove_logic_test.cpp && ./a.out
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../slotmove_logic.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            ++g_failed;                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
        }                                                                     \
    } while (0)

using namespace kitems;
using namespace kitems::within;

namespace {

constexpr uint32_t WOOD = 10, IRON = 11, SWORD = 7, AXE = 6, COIN = 14;
// a player's pages in walk order (the owner's client 2026-11-16, move_test.cpp issue109): Equipment x3, the two action
// bars, two root Generic pages, the worn backpack's two, Currency, Customization
constexpr uint32_t EQ1 = 51, EQ2 = 52, EQ3 = 57, BAR1 = 53, BAR2 = 54, G1 = 55, G2 = 56, BP1 = 61, BP2 = 62, CUR = 58, CUS = 59;
constexpr uint32_t kPages[11] = {EQ1, EQ2, EQ3, BAR1, BAR2, G1, G2, BP1, BP2, CUR, CUS};
constexpr uint8_t kCats[11] = {kLinkEquipment, kLinkEquipment, kLinkEquipment, kLinkGeneric, kLinkGeneric, kLinkGeneric,
                               kLinkGeneric, kLinkGeneric, kLinkGeneric, kLinkCurrency, kLinkCustomization};

struct World {
    Page p[11];
    uint64_t sel[4] = {KILN_SLOT_ID(EQ1, 0), KILN_SLOT_ID(G2, 7), KILN_SLOT_ID(BAR1, 0), 0};  // worn helmet, selected bow, in hand
    World() {
        for (int i = 0; i < 11; ++i) {
            p[i] = Page{};
            p[i].entity = kPages[i];
            for (uint32_t k = 0; k < kSlotsPerPage; ++k) p[i].s[k].slot = KILN_SLOT_ID(kPages[i], k);
        }
    }
    Stack& at(uint32_t inv, uint32_t k) {
        for (auto& pg : p)
            if (pg.entity == inv) return pg.s[k];
        static Stack none;
        return none;
    }
    void put(uint32_t inv, uint32_t k, uint32_t item, uint32_t count, uint32_t pide = 0) {
        Stack& s = at(inv, k);
        s.item = item;
        s.count = count;
        s.pide = pide;
    }
    Owner owner(bool actionbar = false) const {
        Owner o;
        o.pages = p;
        o.cats = kCats;
        o.n = 11;
        o.person = true;
        o.actionbar = actionbar;
        o.bars[0] = BAR1;
        o.bars[1] = BAR2;
        o.selected = sel;
        o.selected_n = 3;
        return o;
    }
};

ItemFacts plain(uint32_t max = 250) { return ItemFacts{max, false, 9}; }
ItemFacts gear() { return ItemFacts{1, true, 1}; }
ItemFacts currency() { return ItemFacts{999, false, kItemCategoryCurrency}; }
ItemFacts none() { return ItemFacts{}; }
uint64_t S(uint32_t inv, uint32_t k) { return KILN_SLOT_ID(inv, k); }

KilnItemsCheckedMoveRequest good() {
    KilnItemsCheckedMoveRequest q{};
    q.base.size = sizeof q;
    q.base.flags = KILN_ITEMS_MOVE_CHECKED | KILN_ITEMS_MOVE_WITHIN;
    q.base.kind = KILN_MOVE_STACK;
    q.base.from = q.base.to = 3;
    q.base.slot = S(G1, 0);
    q.base.to_slot = S(G1, 1);
    q.base.count = 4;
    q.source = {WOOD, 10, 0, 0};
    return q;
}

void request_tests() {
    CHECK(request_ok(good(), 100000));
    auto q = good();
    q.base.flags = KILN_ITEMS_MOVE_WITHIN;
    CHECK(!request_ok(q, 100000));  // CHECKED is required
    q = good();
    q.base.flags = KILN_ITEMS_MOVE_CHECKED;
    CHECK(!request_ok(q, 100000));  // so is WITHIN
    q = good();
    q.base.flags |= KILN_ITEMS_MOVE_DRY_RUN | KILN_ITEMS_MOVE_ACTIONBAR | KILN_ITEMS_MOVE_SILENT;
    CHECK(request_ok(q, 100000));
    q = good();
    q.base.flags |= KILN_ITEMS_MOVE_EQUIPPED;
    CHECK(!request_ok(q, 100000));  // equipped and held cells never move within an owner
    q = good();
    q.base.flags |= KILN_ITEMS_MOVE_AS_PICKUP;
    CHECK(!request_ok(q, 100000));  // a move within one owner is never like a pickup (KILN_ITEMS_MOVE_AS_PICKUP refused)
    q = good();
    q.base.to = 4;
    CHECK(!request_ok(q, 100000));  // within one owner only
    q = good();
    q.base.from = q.base.to = 0;
    CHECK(!request_ok(q, 100000));
    q = good();
    q.base.kind = KILN_MOVE_ALL;
    CHECK(!request_ok(q, 100000));
    q = good();
    q.base.to_slot = q.base.slot;
    CHECK(!request_ok(q, 100000));  // the same slot
    q = good();
    q.base.to_slot = 0;
    CHECK(!request_ok(q, 100000));  // a destination is required
    q = good();
    q.base.to_slot = KILN_SLOT_ID(G1, 0) + (8ull << 32);  // index 8
    CHECK(!request_ok(q, 100000));
    q = good();
    q.base.slot = 1ull << 41;
    CHECK(!request_ok(q, 100000));
    q = good();
    q.base.count = 0;
    CHECK(!request_ok(q, 100000));
    q.base.count = 11;
    CHECK(!request_ok(q, 100000));  // more than the source witness holds
    q.base.count = 10;
    CHECK(request_ok(q, 100000));
    CHECK(!request_ok(q, 9));       // more than kiln.items takes
    q = good();
    q.source = {WOOD, 0, 0, 0};
    CHECK(!request_ok(q, 100000));
    q.source = {SWORD, 1, 3077, 0};
    q.base.count = 1;
    CHECK(!request_ok(q, 100000));  // an item entity needs its stamp
    q.source = {SWORD, 1, 0xffffffffu, 9};
    CHECK(!request_ok(q, 100000));
    q.source = {SWORD, 1, 3077, 9};
    CHECK(request_ok(q, 100000));
    q.destination = {IRON, 0, 0, 0};
    CHECK(!request_ok(q, 100000));  // a destination witness is all zeros (empty) or a valid stack
    q.destination = {IRON, 5, 0, 0};
    CHECK(request_ok(q, 100000));
    q.destination = {AXE, 1, 4000, 0};
    CHECK(!request_ok(q, 100000));
    q.destination = {AXE, 1, 4000, 12};
    CHECK(request_ok(q, 100000));
}

void plan_tests() {
    World w;
    w.put(G1, 0, WOOD, 10);
    w.put(G1, 1, WOOD, 245);
    w.put(G1, 2, WOOD, 250);
    w.put(G1, 3, IRON, 5);
    w.put(G1, 4, SWORD, 1, 3077);
    w.put(G1, 5, SWORD, 1, 3078);
    w.put(BP1, 0, WOOD, 1);
    const Owner o = w.owner();

    size_t page = 99;
    CHECK(cell(w.p, 11, S(G1, 3), &page) == &w.at(G1, 3) && page == 5);
    CHECK(cell(w.p, 11, S(77, 0)) == nullptr && cell(w.p, 11, S(G1, 0) + (8ull << 32)) == nullptr);

    // empty destination: the whole stack in one call (mode 0), part of it one item per call (mode 2)
    Plan p = plan(o, S(G1, 0), S(G2, 0), 10, plain(), none());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Move && p.mode == 0 && p.calls == 1 && p.src.item == WOOD && p.dst.count == 0);
    p = plan(o, S(G1, 0), S(G2, 0), 3, plain(), none());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Move && p.mode == 2 && p.calls == 3);
    p = plan(o, S(G1, 0), S(BP2, 0), 10, plain(), none());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Move);  // into the worn backpack's pages
    // the same plain item: a merge, whole or in part; a full one: no room
    p = plan(o, S(G1, 0), S(G1, 1), 10, plain(), plain());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Merge && p.mode == 0 && p.calls == 1);
    p = plan(o, S(G1, 0), S(G1, 1), 4, plain(), plain());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Merge && p.mode == 2 && p.calls == 4);
    p = plan(o, S(G1, 0), S(G1, 2), 10, plain(), plain());
    CHECK(p.status == KILN_ITEMS_NO_ROOM && p.kind == Kind::Merge);
    p = plan(o, S(BP1, 0), S(G1, 0), 1, plain(), plain());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Merge);
    // another item, or gear: the whole stack swaps; part of a stack has no room there
    p = plan(o, S(G1, 0), S(G1, 3), 10, plain(), plain(99));
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Swap && p.mode == 0 && p.calls == 1 && p.dst.item == IRON);
    p = plan(o, S(G1, 0), S(G1, 3), 9, plain(), plain(99));
    CHECK(p.status == KILN_ITEMS_NO_ROOM);
    p = plan(o, S(G1, 4), S(G1, 3), 1, gear(), plain(99));
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Swap);
    p = plan(o, S(G1, 3), S(G1, 4), 5, plain(99), gear());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Swap);
    p = plan(o, S(G1, 3), S(G1, 4), 2, plain(99), gear());
    CHECK(p.status == KILN_ITEMS_NO_ROOM);
    p = plan(o, S(G1, 4), S(G1, 5), 1, gear(), gear());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Swap);  // two swords of one item: two item entities, never merged
    p = plan(o, S(G1, 4), S(G2, 1), 1, gear(), none());
    CHECK(p.status == KILN_ITEMS_DONE && p.kind == Kind::Move && p.mode == 0 && p.calls == 1);
    // gear the registry knows as gear but without an item entity: refused (as a checked move)
    w.put(G2, 2, AXE, 1, 0);
    p = plan(w.owner(), S(G2, 2), S(G2, 3), 1, gear(), none());
    CHECK(p.status == KILN_ITEMS_REFUSED);
    p = plan(w.owner(), S(G1, 3), S(G2, 2), 5, plain(99), gear());
    CHECK(p.status == KILN_ITEMS_REFUSED);  // nor as the swap's other stack
    // the slots must be the owner's, the source must hold something, and they must differ
    CHECK(plan(o, S(77, 0), S(G2, 0), 1, plain(), none()).status == KILN_ITEMS_SLOT_CHANGED);
    CHECK(plan(o, S(G1, 0), S(77, 0), 1, plain(), none()).status == KILN_ITEMS_SLOT_CHANGED);
    CHECK(plan(o, S(G2, 6), S(G2, 0), 1, plain(), none()).status == KILN_ITEMS_SLOT_CHANGED);
    CHECK(plan(o, S(G1, 0), S(G1, 0), 1, plain(), plain()).status == KILN_ITEMS_REFUSED);
}

void cell_rule_tests() {
    World w;
    w.put(G1, 0, WOOD, 10);
    w.put(EQ1, 1, SWORD, 1, 3077);   // worn, on an equipment page
    w.put(BAR2, 3, IRON, 5);         // on the action bar
    w.put(G2, 7, AXE, 1, 4000);      // a bow selected where it lies (a SlotSelection entry names it)
    w.put(CUR, 0, COIN, 100);
    w.put(CUR, 1, COIN, 999);
    w.put(CUS, 0, IRON, 1);
    const Owner o = w.owner();
    // equipment pages: no equip or unequip by a move, either way
    CHECK(plan(o, S(EQ1, 1), S(G1, 1), 1, gear(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(o, S(G1, 0), S(EQ1, 2), 10, plain(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(cell_refusal(o, S(EQ3, 6), nullptr) != nullptr);
    // the action bar: only with ActionBar, as a source and as a destination
    CHECK(plan(o, S(BAR2, 3), S(G1, 1), 5, plain(99), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(o, S(G1, 0), S(BAR2, 4), 10, plain(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(o, S(G1, 0), S(BAR2, 3), 10, plain(), plain(99)).status == KILN_ITEMS_REFUSED);
    const Owner bar = w.owner(true);
    CHECK(plan(bar, S(BAR2, 3), S(G1, 1), 5, plain(99), none()).status == KILN_ITEMS_DONE);
    CHECK(plan(bar, S(G1, 0), S(BAR2, 3), 10, plain(), plain(99)).kind == Kind::Swap);
    CHECK(plan(bar, S(G1, 0), S(BAR2, 3), 10, plain(), plain(99)).status == KILN_ITEMS_DONE);
    // cells a SlotSelection names: refused whatever the options (worn, selected where it lies, in hand; an empty one too)
    CHECK(plan(bar, S(G2, 7), S(G1, 1), 1, gear(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(bar, S(G1, 0), S(G2, 7), 10, plain(), gear()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(bar, S(G1, 0), S(BAR1, 0), 10, plain(), none()).status == KILN_ITEMS_REFUSED);  // the empty in-hand cell
    CHECK(cell_refusal(bar, S(BAR1, 1), nullptr) == nullptr);
    // currency: only a currency item lands on a currency page; it may leave for the backpack
    CHECK(plan(o, S(CUR, 0), S(CUR, 2), 100, currency(), none()).status == KILN_ITEMS_DONE);
    CHECK(plan(o, S(CUR, 0), S(CUR, 1), 100, currency(), currency()).status == KILN_ITEMS_NO_ROOM);
    CHECK(plan(o, S(CUR, 0), S(G1, 1), 100, currency(), none()).status == KILN_ITEMS_DONE);
    CHECK(plan(o, S(G1, 0), S(CUR, 2), 10, plain(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(o, S(CUR, 0), S(G1, 0), 100, currency(), plain()).status == KILN_ITEMS_REFUSED);  // the wood would land there
    // customization: never
    CHECK(plan(o, S(CUS, 0), S(G1, 1), 1, plain(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(o, S(G1, 0), S(CUS, 1), 10, plain(), none()).status == KILN_ITEMS_REFUSED);
    // not a person (a chest, a station): every page, nothing selected
    Owner chest = o;
    chest.person = false;
    chest.selected_n = 0;
    CHECK(plan(chest, S(EQ1, 1), S(CUS, 1), 1, gear(), none()).status == KILN_ITEMS_DONE);
    CHECK(plan(chest, S(G1, 0), S(BAR2, 3), 10, plain(), plain(99)).status == KILN_ITEMS_DONE);
    // an NPC (a person without action bars): equipment pages still refused, selected cells too
    Owner npc = o;
    npc.bars[0] = npc.bars[1] = 0;
    CHECK(plan(npc, S(G1, 0), S(EQ1, 2), 10, plain(), none()).status == KILN_ITEMS_REFUSED);
    CHECK(plan(npc, S(G1, 0), S(BAR2, 4), 10, plain(), none()).status == KILN_ITEMS_DONE);  // no bars: a Generic page
}

// after-check: the pages after against the plan
struct Two {
    World before, after;
};
Outcome run_verify(const Two& t, const Plan& p, uint32_t count) { return verify(p, t.before.p, 11, t.after.p, 11, count); }

void verify_tests() {
    Two t;
    t.before.put(G1, 0, WOOD, 10);
    t.before.put(G1, 1, WOOD, 245);
    t.before.put(G1, 3, IRON, 5);
    t.before.put(G1, 4, SWORD, 1, 3077);
    t.before.put(G2, 0, IRON, 1);
    const Owner o = t.before.owner();

    // a whole stack into an empty slot
    Plan p = plan(o, S(G1, 0), S(G1, 2), 10, plain(), none());
    t.after = t.before;
    t.after.put(G1, 0, 0, 0);
    t.after.put(G1, 2, WOOD, 10);
    Outcome r = run_verify(t, p, 10);
    CHECK(r.ok && r.moved == 10);
    Change ch[2];
    CHECK(changes(p, r.moved, ch) == 1 && ch[0].from_slot == S(G1, 0) && ch[0].to_slot == S(G1, 2) && ch[0].item == WOOD &&
          ch[0].amount == 10 && ch[0].pide == 0);
    // nothing changed: ok, nothing moved
    t.after = t.before;
    r = run_verify(t, p, 10);
    CHECK(r.ok && r.moved == 0);
    CHECK(changes(p, 0, ch) == 0);
    // 3 of 10
    p = plan(o, S(G1, 0), S(G1, 2), 3, plain(), none());
    t.after = t.before;
    t.after.put(G1, 0, WOOD, 7);
    t.after.put(G1, 2, WOOD, 3);
    r = run_verify(t, p, 3);
    CHECK(r.ok && r.moved == 3);
    // more than asked arrived: refused
    t.after.put(G1, 0, WOOD, 5);
    t.after.put(G1, 2, WOOD, 5);
    CHECK(!run_verify(t, p, 3).ok);
    // a merge with room for 5 of 10: partial
    p = plan(o, S(G1, 0), S(G1, 1), 10, plain(), plain());
    t.after = t.before;
    t.after.put(G1, 0, WOOD, 5);
    t.after.put(G1, 1, WOOD, 250);
    r = run_verify(t, p, 10);
    CHECK(r.ok && r.moved == 5);
    CHECK(changes(p, r.moved, ch) == 1 && ch[0].amount == 5);
    // duplicated (the destination gained more than the source lost) or lost (less): refused
    t.after.put(G1, 0, WOOD, 6);
    CHECK(!run_verify(t, p, 10).ok);
    t.after.put(G1, 0, WOOD, 4);
    CHECK(!run_verify(t, p, 10).ok);
    // another slot changed: refused
    t.after.put(G1, 0, WOOD, 5);
    t.after.put(G2, 0, IRON, 2);
    CHECK(!run_verify(t, p, 10).ok);
    // the destination holds something else: refused
    t.after = t.before;
    t.after.put(G1, 0, 0, 0);
    t.after.put(G1, 1, IRON, 255);
    CHECK(!run_verify(t, p, 10).ok);
    // a swap: each cell holds the other's stack, the sword's item entity with it
    p = plan(o, S(G1, 4), S(G1, 3), 1, gear(), plain(99));
    t.after = t.before;
    t.after.put(G1, 4, IRON, 5);
    t.after.put(G1, 3, SWORD, 1, 3077);
    r = run_verify(t, p, 1);
    CHECK(r.ok && r.moved == 1);
    CHECK(changes(p, r.moved, ch) == 2 && ch[0].from_slot == S(G1, 4) && ch[0].to_slot == S(G1, 3) && ch[0].pide == 3077 &&
          ch[0].amount == 1 && ch[1].from_slot == S(G1, 3) && ch[1].to_slot == S(G1, 4) && ch[1].item == IRON && ch[1].amount == 5);
    // the sword arrived as another item entity (destroyed and made again): refused
    t.after.put(G1, 3, SWORD, 1, 3999);
    CHECK(!run_verify(t, p, 1).ok);
    // half a swap (the iron went nowhere): refused
    t.after = t.before;
    t.after.put(G1, 4, 0, 0);
    t.after.put(G1, 3, SWORD, 1, 3077);
    CHECK(!run_verify(t, p, 1).ok);
    // gear moved into an empty slot keeps its item entity; another one is refused
    p = plan(o, S(G1, 4), S(G2, 5), 1, gear(), none());
    t.after = t.before;
    t.after.put(G1, 4, 0, 0);
    t.after.put(G2, 5, SWORD, 1, 3077);
    CHECK(run_verify(t, p, 1).ok && run_verify(t, p, 1).moved == 1);
    t.after.put(G2, 5, SWORD, 1, 0);
    CHECK(!run_verify(t, p, 1).ok);
    // the pages themselves changed (a page gone, another entity): refused
    t.after = t.before;
    CHECK(!verify(p, t.before.p, 11, t.after.p, 10, 1).ok);
    t.after.p[6].entity = 99;
    CHECK(!verify(p, t.before.p, 11, t.after.p, 11, 1).ok);
    // an emptied cell may keep a stale item id with count 0 (the game's take without the clear flag)
    p = plan(o, S(G1, 0), S(G1, 2), 10, plain(), none());
    t.after = t.before;
    t.after.put(G1, 0, WOOD, 0);
    t.after.put(G1, 2, WOOD, 10);
    CHECK(run_verify(t, p, 10).ok);
}

}  // namespace

int main() {
    request_tests();
    plan_tests();
    cell_rule_tests();
    verify_tests();
    std::printf("slotmove logic test: %d check(s), %d failure(s)\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
