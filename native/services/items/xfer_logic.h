// SPDX-License-Identifier: MIT
// kiln.items: what the transfer hooks decide that needs no game memory, so a host test runs it (xfer_logic_test.cpp):
// what a transaction the hook could not read as the server world's means (EMBER #1: a hosting client's own copy of the
// player's transfer is no broken layout), the failed check in words, and where the game's sort puts its stacks back
// around the slots transfer rules keep in place. xfer.cpp reads the game; this decides.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "moves.h"

namespace kitems {

// Why a game transaction could not be read as the server world's (access_from_tx). Every value but Ok and OtherWorld is
// a layout this Kiln does not know.
enum class TxCheck : uint8_t {
    Ok = 0,
    OtherWorld,    // the storage's kind byte is not the server world's: a hosting client's client or prediction world
    NoSymbols,     // items/JobStorage or items/ComponentMapFind did not resolve
    NoContext,     // tx[0], the ProgramContext, is null
    NoJob,         // *tx[0], the job, is null
    NoStorage,     // JobStorage(job) answered null
    NoItems,       // tx[1], the item registry, is null
    NoRegistry,    // the storage has no ECS registry
    NullAccessor,  // one of the accessor words the hooks read is null (TxWhy::accessor says which)
    Accessor,      // an accessor's component type index is not the world's (TxWhy::accessor says which)
    Fault,         // reading the transaction or the source's pages faulted
};

struct TxWhy {
    TxCheck check = TxCheck::Ok;
    int accessor = -1;  // NullAccessor, Accessor: the index into the accessor table (engine.h Acc)
};

// The storage kind byte (storage + 8): 0 the server world, 1 a client's prediction world, 2 its client world
// (docs/re/network.md). A hosting client runs the player's transfer in its prediction world too (inventory_actions is a
// predicted program, docs/re/player-state.md), in the same process as its server world.
constexpr uint8_t kStorageServer = 0;
constexpr TxCheck world_check(uint8_t storage_kind) { return storage_kind == kStorageServer ? TxCheck::Ok : TxCheck::OtherWorld; }

enum class TxAction : uint8_t {
    Run,          // the server world's transfer: rules, handlers and reports
    PassThrough,  // another world's copy of it: untouched, the hooks stay on (the server world runs the real one)
    Broken,       // a layout this Kiln does not know: untouched, and the hooks are off until a restart
};
constexpr TxAction tx_action(TxCheck c) {
    return c == TxCheck::Ok ? TxAction::Run : c == TxCheck::OtherWorld ? TxAction::PassThrough : TxAction::Broken;
}

// The failed check in words (kiln.log, Items.Transfers' status detail). names: the accessor names (engine.h kAccNames),
// count of them. Returns what snprintf returns.
inline int tx_why_text(const TxWhy& w, const char* const* names, int count, char* out, size_t cap) {
    const char* acc = w.accessor >= 0 && w.accessor < count && names ? names[w.accessor] : "?";
    switch (w.check) {
        case TxCheck::Ok: return std::snprintf(out, cap, "the transaction checked out");
        case TxCheck::OtherWorld: return std::snprintf(out, cap, "the transaction is another world's (a hosting client's own copy)");
        case TxCheck::NoSymbols: return std::snprintf(out, cap, "items/JobStorage or items/ComponentMapFind did not resolve");
        case TxCheck::NoContext: return std::snprintf(out, cap, "its ProgramContext word (tx[0]) is null");
        case TxCheck::NoJob: return std::snprintf(out, cap, "its ProgramContext has no job");
        case TxCheck::NoStorage: return std::snprintf(out, cap, "its job has no entity storage");
        case TxCheck::NoItems: return std::snprintf(out, cap, "its item registry word (tx[1]) is null");
        case TxCheck::NoRegistry: return std::snprintf(out, cap, "its entity storage has no component registry");
        case TxCheck::NullAccessor: return std::snprintf(out, cap, "its %s accessor word is null", acc);
        case TxCheck::Accessor: return std::snprintf(out, cap, "its %s accessor is not the world's component type", acc);
        case TxCheck::Fault: return std::snprintf(out, cap, "reading it faulted");
    }
    return std::snprintf(out, cap, "unknown check");
}

// The status detail (status2.detail, Items.Transfers.Status().Detail, the items.transfer row) of hooks that a server-world
// transaction turned off: the failed check (tx_why_text) in a sentence, whole in status2.detail's 160 bytes for every check
// and accessor (review of jace-fix: five of the seven accessor checks were cut off). Returns what snprintf returns.
#define KITEMS_BROKEN_DETAIL "the transfer hooks are off until a restart: a server-world transaction did not check out (%s)"
inline int broken_detail(const TxWhy& w, const char* const* names, int count, char* out, size_t cap) {
    char why[160 - (sizeof KITEMS_BROKEN_DETAIL - 3)];  // what is left of the 160 bytes for the check's words
    tx_why_text(w, names, count, why, sizeof why);
    return std::snprintf(out, cap, KITEMS_BROKEN_DETAIL, why);
}
#undef KITEMS_BROKEN_DETAIL

// ---- the game's sort (gameplay/InventorySort, docs/re/items.md section 13) ----
// The sort takes every stack off the inventory's Generic pages (not a player's action bars), orders and merges them,
// and puts them back one after another: stack i into page i / 8, slot i % 8 of the pages it took from. Kiln skips the
// take of a kept slot and puts stack i into the i-th slot that is not kept, so a kept stack stays where it is and nothing
// is put over it.

// Whether a rule's kinds cover a sort: 0 (every kind) and KILN_TRANSFER_ANY (quick stack and move all, the default of
// every rule written before the sort kind existed) do, and so does the sort's own bit.
constexpr bool kinds_cover_sort(uint32_t kinds) {
    return kinds == 0 || (kinds & KILN_TRANSFER_SORT) != 0 || (kinds & KILN_TRANSFER_ANY) == KILN_TRANSFER_ANY;
}

// The slots a sort of `inventory` (the owner of `pages`) leaves in place: KEEP_SLOT slots that hold a stack, and stacks of
// a KEEP_ITEM item (its entity 0 or `inventory`). DENY rules do not stop a sort: it moves nothing in or out
// (ContainerActionEvent cancels one). Appends to `v`.
inline void sort_keeps(const RuleView* rules, size_t n, uint32_t inventory, const Page* pages, size_t npages, Verdict* v) {
    for (size_t r = 0; r < n; ++r) {
        const RuleView& rule = rules[r];
        if (!kinds_cover_sort(rule.kinds)) continue;
        if (rule.type == KILN_TRANSFER_KEEP_ITEM && rule.entity != 0 && rule.entity != inventory) continue;
        if (rule.type != KILN_TRANSFER_KEEP_SLOT && rule.type != KILN_TRANSFER_KEEP_ITEM) continue;
        for (size_t p = 0; p < npages; ++p)
            for (uint32_t k = 0; k < kSlotsPerPage; ++k) {
                const Stack& s = pages[p].s[k];
                if (is_empty(s)) continue;
                if (rule.type == KILN_TRANSFER_KEEP_SLOT ? s.slot == rule.slot : s.item == rule.item) keep_slot(v, s.slot);
            }
    }
}

inline bool slot_kept(const uint64_t* kept, size_t n, uint64_t slot) {
    for (size_t i = 0; i < n; ++i)
        if (kept[i] == slot) return true;
    return false;
}

// Where the sort puts back its `index`-th stack (0-based): the index-th slot, in the game's order (`pages`: the page
// entities the sort took from, 8 slots each), that is not in `kept`. 0 when there is none (the caller then leaves the
// game's own slot: the put into a kept slot fails and the game rolls the whole sort back).
inline uint64_t sort_put_slot(const uint32_t* pages, size_t npages, const uint64_t* kept, size_t nkept, uint64_t index) {
    uint64_t free = 0;
    for (size_t p = 0; p < npages; ++p)
        for (uint32_t k = 0; k < kSlotsPerPage; ++k) {
            const uint64_t slot = KILN_SLOT_ID(pages[p], k);
            if (slot_kept(kept, nkept, slot)) continue;
            if (free++ == index) return slot;
        }
    return 0;
}

}  // namespace kitems
