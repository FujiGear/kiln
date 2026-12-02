// SPDX-License-Identifier: MIT
// kiln.items: moves within one owner's inventories (KILN_ITEMS_MOVE_WITHIN, since 0.2.0-dev.32.11) without game memory:
// the request check, which cells a move may take from and fill, what the game's slot transfer will do (move, merge,
// swap), the check of the owner's pages after it, and the ledger. engine.cpp (run_move_within_impl) feeds it the pages
// read through the program's accessors; tests/slotmove_logic_test.cpp runs it on the host (no Wine, no game).
//
// The game's side (docs/re/items.md section 26): a player's drag inside an inventory is the slot transfer
// (items/SlotTransfer) between two cells. Two plain stacks of one item merge up to the max stack (the rest stays); an empty
// cell takes the stack (or part of it); anything else swaps when the whole stack moves (mode 0) and is refused for part of
// a stack. Gear moves with its item entity, never destroyed.
#pragma once
#include <cstddef>
#include <cstdint>

#include "moves.h"
#include "services/kiln_items.h"

static_assert(KILN_ITEMS_MOVE_WITHIN == 0x40u && KILN_ITEMS_HAS_MOVE_WITHIN == 0x08u, "kiln_items.h: moves within one owner");
static_assert((KILN_ITEMS_MOVE_WITHIN & (KILN_ITEMS_MOVE_DRY_RUN | KILN_ITEMS_MOVE_EQUIPPED | KILN_ITEMS_MOVE_ACTIONBAR |
                                         KILN_ITEMS_MOVE_SILENT | KILN_ITEMS_MOVE_CHECKED | KILN_ITEMS_MOVE_AS_PICKUP)) == 0,
              "KILN_ITEMS_MOVE_WITHIN is a bit of its own");

namespace kitems::within {

// The flags a move within one owner takes: CHECKED and WITHIN (both required), DRY_RUN, ACTIONBAR, SILENT.
constexpr uint32_t kRequired = KILN_ITEMS_MOVE_CHECKED | KILN_ITEMS_MOVE_WITHIN;
constexpr uint32_t kAllowed = kRequired | KILN_ITEMS_MOVE_DRY_RUN | KILN_ITEMS_MOVE_ACTIONBAR | KILN_ITEMS_MOVE_SILENT;

// A well-formed request (the caller has checked base.size >= sizeof(KilnItemsCheckedMoveRequest)): a STACK move with
// kRequired and nothing outside kAllowed, `to` == `from` != 0, two distinct valid slot ids, a source witness (item, count;
// an item entity only with its stamp), `count` 1 to min(max_count, the source witness' count), and a destination witness
// that is all zeros (an empty cell) or valid like the source's.
bool request_ok(const KilnItemsCheckedMoveRequest& q, uint32_t max_count);

// What the item registry says about one stack's item.
struct ItemFacts {
    uint32_t max_stack = 0;
    bool gear = false;          // the stack has an item entity, or the item's ItemInfo says it has one (HasPIDE)
    uint8_t category = 0xFF;    // ItemInfo category (kItemCategoryCurrency), 0xFF unknown
};

// The owner's inventories as read before the move, and its SlotSelection.
struct Owner {
    const Page* pages = nullptr;
    const uint8_t* cats = nullptr;   // each page's InventoryCategory (null: all Generic)
    size_t n = 0;
    bool person = false;             // a player's or an NPC's inventory: the page rules below; anyone else: every page
    bool actionbar = false;          // MoveOptions.ActionBar: a player's action-bar pages may give and take
    uint32_t bars[2] = {0, 0};       // a player's two action-bar pages (SlotSelection)
    const uint64_t* selected = nullptr;  // every cell a SlotSelection names: equipment entries and the item in hand
    uint32_t selected_n = 0;
};

// The cell `slot` among the pages; null when it is not one of them. *page (optional) = its page's index.
const Stack* cell(const Page* pages, size_t n, uint64_t slot, size_t* page = nullptr);

enum class Kind : uint8_t { None, Move, Merge, Swap };

struct Plan {
    Kind kind = Kind::None;
    int32_t status = KILN_ITEMS_REFUSED;  // KILN_ITEMS_DONE: run it; otherwise the refusal (nothing runs)
    const char* why = "";
    int32_t mode = 0;      // the slot transfer's mode: 0 the whole stack in one call, 2 one item per call
    uint32_t calls = 0;    // how many calls (mode 2: `count`; each one that moves nothing ends the run)
    uint64_t from = 0, to = 0;  // the source and destination slot ids
    Stack src{}, dst{};    // the two cells before the move
};

// Why a stack may not leave `slot`, or `lands` may not lie in it (null: nothing lands, the cell is only a source); null
// when it may. Any owner: a cell a SlotSelection names. A person: an action-bar page without o.actionbar, an Equipment,
// Customization or unknown page, a Currency page for an item that is no currency.
const char* cell_refusal(const Owner& o, uint64_t slot, const ItemFacts* lands);

// What moving `count` of the stack in `src` to `dst` does (both cells of o; witnesses already checked): the kind, the
// slot transfer's mode and calls, or the refusal: SLOT_CHANGED (a slot is not the owner's, or the source is empty),
// REFUSED (cell_refusal, gear without an item entity), NO_ROOM (a full stack of the item; part of a stack onto another
// item or gear).
Plan plan(const Owner& o, uint64_t src, uint64_t dst, uint32_t count, const ItemFacts& s, const ItemFacts& d);

// The owner's pages after the slot transfer against the plan: every other cell as before, and the two holding the planned
// result (move / merge: the destination gained n of the source's stack, the source lost n, 1 <= n <= count, gear's item
// entity unchanged; swap: each holds the other's stack). Nothing changed at all is ok with moved 0. Anything else is not
// ok, with why.
struct Outcome {
    bool ok = false;
    uint32_t moved = 0;   // items of the source stack that arrived in the destination
    const char* why = "";
};
Outcome verify(const Plan& p, const Page* before, size_t n_before, const Page* after, size_t n_after, uint32_t count);

// The ledger of a checked outcome: one change (move, merge), two (swap: the destination's stack into the source slot second).
// Returns how many were written to out[0..1].
uint32_t changes(const Plan& p, uint32_t moved, Change* out);

// ---------------------------------------------------------------------------------------------- implementation ----

namespace detail {
inline bool witness_ok(const KilnItemsSlotWitness& w) {
    return w.item != 0 && w.count != 0 && ((w.pide == 0) == (w.stamp == 0)) && w.pide != 0xffffffffu;
}
inline bool slot_ok(uint64_t s) {
    return s != 0 && (s >> 40) == 0 && KILN_SLOT_INDEX(s) < kSlotsPerPage && KILN_SLOT_INVENTORY(s) != 0;
}
inline bool same(const Stack& x, const Stack& y) {
    if (is_empty(x) || is_empty(y)) return is_empty(x) && is_empty(y);
    return x.item == y.item && x.count == y.count && pide_of(x) == pide_of(y);
}
inline Plan refuse(Plan p, int32_t status, const char* why) {
    p.status = status;
    p.why = why;
    p.mode = 0;
    p.calls = 0;
    return p;
}
inline Outcome fail(const char* why) {
    Outcome r;
    r.why = why;
    return r;
}
}  // namespace detail

inline bool request_ok(const KilnItemsCheckedMoveRequest& q, uint32_t max_count) {
    const KilnItemsMoveRequest& r = q.base;
    if (r.size < sizeof(KilnItemsCheckedMoveRequest)) return false;
    if ((r.flags & kRequired) != kRequired || (r.flags & ~kAllowed) != 0) return false;
    if (r.kind != KILN_MOVE_STACK || r.from == 0 || r.to != r.from) return false;
    if (!detail::slot_ok(r.slot) || !detail::slot_ok(r.to_slot) || r.slot == r.to_slot) return false;
    if (!detail::witness_ok(q.source) || r.count < 1 || r.count > q.source.count || r.count > max_count) return false;
    const KilnItemsSlotWitness& d = q.destination;
    return (d.item == 0 && d.count == 0 && d.pide == 0 && d.stamp == 0) || detail::witness_ok(d);
}

inline const Stack* cell(const Page* pages, size_t n, uint64_t slot, size_t* page) {
    if (!detail::slot_ok(slot)) return nullptr;
    for (size_t i = 0; i < n; ++i) {
        if (pages[i].entity == 0 || pages[i].entity != KILN_SLOT_INVENTORY(slot)) continue;
        if (page) *page = i;
        return &pages[i].s[KILN_SLOT_INDEX(slot)];
    }
    return nullptr;
}

inline const char* cell_refusal(const Owner& o, uint64_t slot, const ItemFacts* lands) {
    for (uint32_t i = 0; i < o.selected_n; ++i)
        if (o.selected[i] != 0 && o.selected[i] == slot)
            return "the slot is worn, selected or in hand: Items.Equip and Items.Unequip move those";
    if (!o.person) return nullptr;  // a chest, a station, a player storage: every page, as Items.Move
    size_t p = o.n;
    if (!cell(o.pages, o.n, slot, &p)) return "the slot is not one of the owner's";
    const uint32_t entity = o.pages[p].entity;
    if (entity == o.bars[0] || entity == o.bars[1])
        return o.actionbar ? nullptr : "the slot is on the player's action bar (MoveOptions.ActionBar allows it)";
    switch (o.cats ? o.cats[p] : kLinkGeneric) {
        case kLinkGeneric:
            return nullptr;
        case kLinkEquipment:
            return "the slot is on an equipment page: a move is no equip or unequip (Items.Equip, Items.Unequip)";
        case kLinkCurrency:
            return !lands || lands->category == kItemCategoryCurrency ? nullptr : "a currency page takes only a currency item";
        default:
            return "the slot is on a page the player cannot fill (customization or unknown)";
    }
}

inline Plan plan(const Owner& o, uint64_t src, uint64_t dst, uint32_t count, const ItemFacts& s, const ItemFacts& d) {
    Plan p;
    p.from = src;
    p.to = dst;
    const Stack* a = cell(o.pages, o.n, src);
    const Stack* b = cell(o.pages, o.n, dst);
    if (!a || !b) return detail::refuse(p, KILN_ITEMS_SLOT_CHANGED, "a slot is not one of the owner's (read again)");
    p.src = *a;
    p.dst = *b;
    if (src == dst) return detail::refuse(p, KILN_ITEMS_REFUSED, "the source and the destination are the same slot");
    if (is_empty(*a)) return detail::refuse(p, KILN_ITEMS_SLOT_CHANGED, "the source slot holds nothing (read again)");
    if (count < 1 || count > a->count) return detail::refuse(p, KILN_ITEMS_NOT_ENOUGH, "the source holds fewer items than the count");
    const bool sgear = s.gear || pide_of(*a) != 0;
    const bool dgear = !is_empty(*b) && (d.gear || pide_of(*b) != 0);
    if (sgear && pide_of(*a) == 0) return detail::refuse(p, KILN_ITEMS_REFUSED, "the selected gear has no item identity");
    if (dgear && pide_of(*b) == 0) return detail::refuse(p, KILN_ITEMS_REFUSED, "the destination's gear has no item identity");
    // the game's slot transfer decides: an empty cell takes it, two plain stacks of one item merge, anything else swaps
    p.kind = is_empty(*b) ? Kind::Move : (!sgear && !dgear && a->item == b->item) ? Kind::Merge : Kind::Swap;
    if (const char* why = cell_refusal(o, src, p.kind == Kind::Swap ? &d : nullptr)) return detail::refuse(p, KILN_ITEMS_REFUSED, why);
    if (const char* why = cell_refusal(o, dst, &s)) return detail::refuse(p, KILN_ITEMS_REFUSED, why);
    if (p.kind == Kind::Merge && s.max_stack <= b->count)
        return detail::refuse(p, KILN_ITEMS_NO_ROOM, "the destination stack is full");
    if (p.kind == Kind::Swap && count != a->count)
        return detail::refuse(p, KILN_ITEMS_NO_ROOM, "the destination holds another item or gear: only a whole stack swaps with it");
    const bool whole = count == a->count;
    p.status = KILN_ITEMS_DONE;
    p.why = "";
    p.mode = whole ? 0 : 2;
    p.calls = whole ? 1 : count;
    return p;
}

inline Outcome verify(const Plan& p, const Page* before, size_t n_before, const Page* after, size_t n_after, uint32_t count) {
    if (p.status != KILN_ITEMS_DONE || p.kind == Kind::None) return detail::fail("there was no plan to check");
    if (n_before != n_after) return detail::fail("the owner's pages changed");
    const Stack* sa = nullptr;
    const Stack* da = nullptr;
    for (size_t i = 0; i < n_before; ++i) {
        if (before[i].entity != after[i].entity) return detail::fail("the owner's pages changed");
        for (uint32_t k = 0; k < kSlotsPerPage; ++k) {
            const uint64_t slot = KILN_SLOT_ID(before[i].entity, k);
            if (slot == p.from) sa = &after[i].s[k];
            else if (slot == p.to) da = &after[i].s[k];
            else if (!detail::same(before[i].s[k], after[i].s[k])) return detail::fail("another slot of the owner changed");
        }
    }
    if (!sa || !da) return detail::fail("a slot of the move is gone");
    const Stack& S = p.src;
    const Stack& D = p.dst;
    Outcome r;
    if (detail::same(*sa, S) && detail::same(*da, D)) return r.ok = true, r;  // nothing moved
    if (p.kind == Kind::Swap) {
        if (!detail::same(*sa, D) || !detail::same(*da, S)) return detail::fail("the swap did not end with each stack in the other's slot");
        r.ok = true;
        r.moved = S.count;
        return r;
    }
    if (is_empty(*da) || da->item != S.item || pide_of(*da) != pide_of(S))
        return detail::fail("the destination does not hold the source's item (or its item entity)");
    const uint32_t base = is_empty(D) ? 0 : D.count;
    if (da->count <= base) return detail::fail("the destination lost items");
    const uint32_t n = da->count - base;
    if (n > count || n > S.count) return detail::fail("more arrived than was asked for");
    if (n == S.count ? !is_empty(*sa)
                     : (is_empty(*sa) || sa->item != S.item || sa->count != S.count - n || pide_of(*sa) != pide_of(S)))
        return detail::fail("the source did not lose what the destination gained");
    r.ok = true;
    r.moved = n;
    return r;
}

inline uint32_t changes(const Plan& p, uint32_t moved, Change* out) {
    if (moved == 0 || p.kind == Kind::None) return 0;
    out[0] = Change{};
    out[0].from_slot = p.from;
    out[0].to_slot = p.to;
    out[0].item = p.src.item;
    out[0].amount = p.kind == Kind::Swap ? p.src.count : moved;
    out[0].pide = pide_of(p.src);
    if (p.kind != Kind::Swap) return 1;
    out[1] = Change{};
    out[1].from_slot = p.to;
    out[1].to_slot = p.from;
    out[1].item = p.dst.item;
    out[1].amount = p.dst.count;
    out[1].pide = pide_of(p.dst);
    return 2;
}

}  // namespace kitems::within
