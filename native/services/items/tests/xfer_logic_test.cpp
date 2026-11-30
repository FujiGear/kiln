// SPDX-License-Identifier: MIT
// kiln.items' transfer and sort decisions on the host (no Wine, no game): xfer_logic.h. EMBER #1: in a client-hosted
// world Items.Transfers did nothing; the hooks saw the hosting client's prediction world run the player's transfer, took
// its transaction for a broken layout and turned themselves off for good, while Items.Transfers.Available stayed true.
// And the game's sort ignored keep rules.
//   g++ -std=c++20 -Wall -Wextra -I native/core/abi native/services/items/tests/xfer_logic_test.cpp && ./a.out
#include <cstdio>
#include <cstring>
#include <string>

#include "../xfer_logic.h"

using namespace kitems;

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* text) {
    ++checks;
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", text);
}

Page page(uint32_t entity, std::initializer_list<std::pair<uint32_t, uint32_t>> stacks) {
    Page p;
    p.entity = entity;
    uint32_t k = 0;
    for (auto [item, count] : stacks) {
        p.s[k] = Stack{KILN_SLOT_ID(entity, k), item, count, 0};
        ++k;
    }
    for (; k < kSlotsPerPage; ++k) p.s[k] = Stack{KILN_SLOT_ID(entity, k), 0, 0, 0};
    return p;
}

std::string why(TxCheck c, int accessor = -1) {
    const char* names[] = {"Fuel", "Inventory"};
    char out[160];
    tx_why_text(TxWhy{c, accessor}, names, 2, out, sizeof out);
    return out;
}

void worlds() {
    check(world_check(0) == TxCheck::Ok, "the server world's storage (kind 0) is the one the hooks read");
    check(world_check(1) == TxCheck::OtherWorld && world_check(2) == TxCheck::OtherWorld,
          "a hosting client's prediction (1) and client (2) worlds are another world, not a broken layout");
    check(tx_action(TxCheck::Ok) == TxAction::Run, "the server world's transfer runs the rules");
    check(tx_action(TxCheck::OtherWorld) == TxAction::PassThrough,
          "EMBER #1: another world's copy of the transfer passes through and leaves the hooks on");
    for (TxCheck c : {TxCheck::NoSymbols, TxCheck::NoContext, TxCheck::NoJob, TxCheck::NoStorage, TxCheck::NoItems,
                      TxCheck::NoRegistry, TxCheck::NullAccessor, TxCheck::Accessor, TxCheck::Fault})
        check(tx_action(c) == TxAction::Broken, ("a server-world layout that does not check out turns the hooks off: " + why(c, 1)).c_str());
    check(why(TxCheck::Accessor, 1).find("Inventory accessor") != std::string::npos, "the failed check names the accessor");
    check(why(TxCheck::NullAccessor, 0).find("Fuel accessor word is null") != std::string::npos, "a null accessor word is named");
    check(why(TxCheck::Accessor, 9).find("? accessor") != std::string::npos, "an accessor index out of range reads ?");
}

// review of jace-fix: the status detail of hooks a server-world transaction turned off (Items.Transfers.Status().Detail, the
// items.transfer row) is whole in status2.detail (159 characters and the NUL) for every check and every accessor the hooks
// read; it was cut off for five of the seven accessors ("... is not the world's InventoryEmptyState compo")
void details() {
    // engine.cpp's kAccNames, in its order
    const char* names[] = {"Fuel", "Inventory", "InventoryEmptyState", "InventorySetup", "ItemState", "OwnerRelationship", "SlotSelection"};
    constexpr int count = static_cast<int>(std::size(names));
    char out[sizeof(KilnItemsStatus2{}.detail)];
    bool whole = true;
    std::string worst;
    for (TxCheck c : {TxCheck::NoSymbols, TxCheck::NoContext, TxCheck::NoJob, TxCheck::NoStorage, TxCheck::NoItems,
                      TxCheck::NoRegistry, TxCheck::NullAccessor, TxCheck::Accessor, TxCheck::Fault})
        for (int a = -1; a < count; ++a) {
            const int n = broken_detail(TxWhy{c, a}, names, count, out, sizeof out);
            const bool ok = n > 0 && static_cast<size_t>(n) < sizeof out && out[n - 1] == ')';
            if (!ok && whole) worst = std::to_string(n) + " characters: " + out;
            whole &= ok;
        }
    check(whole, ("every broken-hooks detail fits status2.detail whole" + (worst.empty() ? std::string() : " (" + worst + ")")).c_str());
    broken_detail(TxWhy{TxCheck::Accessor, 2}, names, count, out, sizeof out);
    check(std::string(out).find("InventoryEmptyState accessor") != std::string::npos && std::string(out).find("until a restart") != std::string::npos,
          "the detail names the accessor and says the hooks are off until a restart");
}

void kinds() {
    check(kinds_cover_sort(0) && kinds_cover_sort(KILN_TRANSFER_ANY) && kinds_cover_sort(KILN_TRANSFER_SORT) &&
              kinds_cover_sort(KILN_TRANSFER_ANY | KILN_TRANSFER_SORT) && kinds_cover_sort(KILN_TRANSFER_QUICK_STACK | KILN_TRANSFER_SORT),
          "every kind (0), Any (every rule made before the sort kind) and the sort's bit cover a sort");
    check(!kinds_cover_sort(KILN_TRANSFER_QUICK_STACK) && !kinds_cover_sort(KILN_TRANSFER_MOVE_ALL),
          "a rule for quick stack alone or move all alone does not cover a sort");
}

constexpr uint32_t WOOD = 11, IRON = 12, TORCH = 13;
constexpr uint32_t BAG = 500, P1 = 600, P2 = 601, BAR = 602;

void keeps() {
    Page pages[3] = {page(P1, {{WOOD, 9}, {IRON, 5}, {WOOD, 4}, {TORCH, 1}}), page(P2, {{TORCH, 3}}), page(BAR, {{TORCH, 2}})};
    RuleView rules[] = {
        {KILN_TRANSFER_KEEP_SLOT, 0, 0, 0, KILN_SLOT_ID(P1, 2)},                        // the locked slot (Jace's slot lock)
        {KILN_TRANSFER_KEEP_SLOT, KILN_TRANSFER_ANY, 0, 0, KILN_SLOT_ID(P1, 6)},        // an empty slot: nothing to keep
        {KILN_TRANSFER_KEEP_SLOT, KILN_TRANSFER_QUICK_STACK, 0, 0, KILN_SLOT_ID(P1, 1)},  // quick stack only
        {KILN_TRANSFER_KEEP_ITEM, KILN_TRANSFER_SORT, BAG, TORCH, 0},                   // torches of this bag, sort only
        {KILN_TRANSFER_KEEP_ITEM, 0, 999, IRON, 0},                                     // iron of another inventory
        {KILN_TRANSFER_DENY, 0, BAG, 0, 0},                                             // a deny does not stop a sort
    };
    Verdict v;
    sort_keeps(rules, std::size(rules), BAG, pages, 3, &v);
    check(!v.deny, "a deny rule does not stop a sort (it moves nothing in or out)");
    check(v.keep_count == 4 && v.keep[0] == KILN_SLOT_ID(P1, 2) && v.keep[1] == KILN_SLOT_ID(P1, 3) && v.keep[2] == KILN_SLOT_ID(P2, 0) &&
              v.keep[3] == KILN_SLOT_ID(BAR, 0),
          "kept in a sort: the locked slot and this bag's torches; not an empty kept slot, a quick-stack-only rule or another inventory's item");
    Verdict w;
    sort_keeps(rules, std::size(rules), 777, pages, 3, &w);
    check(w.keep_count == 1 && w.keep[0] == KILN_SLOT_ID(P1, 2), "a KEEP_ITEM of one inventory keeps nothing in another's sort");
}

void puts() {
    const uint32_t pages[2] = {P1, P2};
    check(sort_put_slot(pages, 2, nullptr, 0, 0) == KILN_SLOT_ID(P1, 0) && sort_put_slot(pages, 2, nullptr, 0, 9) == KILN_SLOT_ID(P2, 1),
          "nothing kept: stack i goes where the game puts it (page i / 8, slot i % 8)");
    const uint64_t kept[2] = {KILN_SLOT_ID(P1, 0), KILN_SLOT_ID(P1, 2)};
    check(sort_put_slot(pages, 2, kept, 2, 0) == KILN_SLOT_ID(P1, 1) && sort_put_slot(pages, 2, kept, 2, 1) == KILN_SLOT_ID(P1, 3),
          "kept slots are stepped over: stack 0 into slot 1, stack 1 into slot 3");
    check(sort_put_slot(pages, 2, kept, 2, 6) == KILN_SLOT_ID(P2, 0) && sort_put_slot(pages, 2, kept, 2, 13) == KILN_SLOT_ID(P2, 7),
          "the free slots run on into the next page");
    check(sort_put_slot(pages, 2, kept, 2, 14) == 0, "past the last free slot there is none (the game's own put then fails and rolls back)");
    // a whole sort: 16 slots, two kept, so at most 14 stacks come back, each into a slot that is not kept, none twice
    bool ok = true;
    uint64_t seen[16] = {};
    for (uint64_t i = 0; i < 14; ++i) {
        const uint64_t s = sort_put_slot(pages, 2, kept, 2, i);
        ok &= s != 0 && !slot_kept(kept, 2, s) && !slot_kept(seen, i, s);
        seen[i] = s;
    }
    check(ok, "every stack of a sort lands in its own slot that is not kept");
}
}  // namespace

int main() {
    worlds();
    details();
    kinds();
    keeps();
    puts();
    std::printf("xfer logic: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
