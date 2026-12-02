// SPDX-License-Identifier: MIT
// kiln.items.received (kiln_items_received.h): the pure part, host-tested (tests/received_test.cpp): which items of one
// committed inventory transaction players received, and from where. received.cpp reads the transaction (its op list,
// each slot's holder, the pickup bit, operator and source) inside the game's commit and hands it here; nothing here
// touches game memory.
//
// The rule (docs/kiln/services/items.md "Items received"): per player and item, what arrived in the player's
// inventories (the game's own arrivals: a created stack, or the put half of a move) minus what left that same player in
// the same transaction (a take, or the take half of a move). Gear first pairs by item entity: an item entity that left
// and arrived in one player moved inside. Only a positive net is received; a piece of gear arriving with an item entity
// that did not leave the player is received on its own, whatever else left.
#pragma once
#include <cstdint>

#include "../../core/abi/services/kiln_items_received.h"

namespace kitems::received {

enum class OpKind : uint8_t {
    Other = 0,   // water, equipment selection, destroy: nothing that arrives or is taken for this purpose
    PutNew,      // a created stack (addItems / putStack): may be gear whose item entity the commit creates
    PutMoved,    // the put half of a move (putItems): the stack keeps its item entity
    Take,        // removeItems' take
    TakeMoved,   // the take half of a move (takeItems)
};

// One op of the transaction, with what the hook found about its slot's holder.
struct Op {
    uint64_t slot = 0;
    uint32_t item = 0;
    uint32_t amount = 0;
    uint32_t pide = 0;    // the op's item entity (0 for a plain stack, and for created gear before the commit)
    OpKind kind = OpKind::Other;
    uint32_t holder = 0;  // the holder of the slot's inventory (0: not found)
    bool player = false;  // that holder is a player
};

// The transaction around the ops.
struct Tx {
    uint32_t operator_entity = 0;  // tx operator (the PickupEvent's receiver)
    uint32_t source = 0;           // tx source (the PickupEvent's source)
    bool pickup = false;           // the pickup bit: the game sends its pickup notice for arrivals in the operator
    bool kiln = false;             // a kiln.items request committed it
    KilnOwner owner = 0;           // kiln: its owner (0: Kiln's own, or not known)
    uint64_t ticket = 0;           // kiln: its ticket (0: not known)
    uint64_t step = 0;
};

// One row, and the arrival op it came from: for a created stack the hook reads the slot after the commit (a piece of gear
// has its item entity then).
struct Row {
    KilnItemsReceived r{};
    uint32_t op = 0;
    bool read_after = false;
};

struct Result {
    uint32_t rows = 0;
    bool truncated = false;  // more rows than the capacity: the rest was dropped
};

namespace detail {
constexpr bool arrival(OpKind k) { return k == OpKind::PutNew || k == OpKind::PutMoved; }
constexpr bool take(OpKind k) { return k == OpKind::Take || k == OpKind::TakeMoved; }
}  // namespace detail

// The rows of one transaction: ops[0..n) in the transaction's order, `used` a scratch of n flags (any content). Rows are
// written in the order of their arrival ops, at most `cap`. Call finish() after the hook filled in what it reads after the
// commit.
inline Result classify(const Op* ops, uint32_t n, const Tx& tx, Row* rows, uint32_t cap, bool* used) {
    using namespace detail;
    Result out;
    for (uint32_t i = 0; i < n; ++i) used[i] = false;
    // an item entity that left and arrived in the same player moved inside: both sides drop out first
    for (uint32_t i = 0; i < n; ++i) {
        const Op& a = ops[i];
        if (!arrival(a.kind) || !a.player || a.pide == 0 || used[i]) continue;
        for (uint32_t j = 0; j < n; ++j) {
            const Op& t = ops[j];
            if (used[j] || !take(t.kind) || t.pide != a.pide || t.item != a.item || t.holder != a.holder) continue;
            used[i] = used[j] = true;
            break;
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        const Op& first = ops[i];
        if (used[i] || !arrival(first.kind) || !first.player || first.amount == 0 || first.holder == 0) continue;
        // the first arrival of this (player, item) not yet handled: handle all of them now (an arrival the pass above
        // found moved inside is no first one: review-items-received, GiveEquip over a worn piece of the same item)
        bool seen = false;
        for (uint32_t k = 0; k < i && !seen; ++k)
            seen = !used[k] && arrival(ops[k].kind) && ops[k].player && ops[k].holder == first.holder &&
                   ops[k].item == first.item && ops[k].amount != 0;
        if (seen) continue;
        const uint32_t player = first.holder, item = first.item;
        // A piece of gear that arrives with its item entity did not leave this player (the pass above): it is received
        // whatever else left (a same-item swap with a chest). What left the player nets against the other arrivals:
        // stacks, and created gear (an item entity taken and one made in its place is a re-creation, no row).
        uint64_t in = 0, out_of = 0;
        for (uint32_t k = 0; k < n; ++k) {
            const Op& o = ops[k];
            if (used[k] || o.item != item || o.holder != player) continue;
            if (arrival(o.kind) && o.player) in += o.pide ? 0 : o.amount;
            else if (take(o.kind)) out_of += o.amount;
        }
        uint64_t left = in > out_of ? in - out_of : 0;
        for (uint32_t k = i; k < n; ++k) {
            const Op& a = ops[k];
            if (used[k] || !arrival(a.kind) || !a.player || a.holder != player || a.item != item || a.amount == 0) continue;
            if (!a.pide && !left) continue;
            const uint32_t count = a.pide ? a.amount : static_cast<uint32_t>(a.amount < left ? a.amount : left);
            if (!a.pide) left -= count;
            // where it came from: a take of the same item (the same item entity for gear) from another holder
            uint32_t from = 0;
            for (uint32_t j = 0; j < n && !from; ++j) {
                const Op& t = ops[j];
                if (!take(t.kind) || t.item != item || t.holder == player || t.holder == 0) continue;
                if (a.pide != 0 && t.pide != a.pide) continue;
                from = t.holder;
            }
            // a moved stack (no item entity, nothing to read after the commit) from the same holder as an earlier row of
            // this player and item joins that row, so a loot-all of many stacks is one row, not cap rows and truncated
            if (a.kind == OpKind::PutMoved && !a.pide) {
                const uint32_t kind = from ? KILN_RECEIVED_INVENTORY : KILN_RECEIVED_UNKNOWN;
                const uint32_t source = from ? from : tx.source;
                bool joined = false;
                for (uint32_t w = 0; w < out.rows && !joined; ++w) {
                    KilnItemsReceived& m = rows[w].r;
                    if (rows[w].read_after || m.pide || m.player != player || m.item != item || m.kind != kind || m.source != source)
                        continue;
                    m.count += count;
                    joined = true;
                }
                if (joined) continue;
            }
            if (out.rows >= cap) {
                out.truncated = true;
                return out;
            }
            Row& row = rows[out.rows++];
            row = Row{};
            row.op = k;
            row.read_after = a.kind == OpKind::PutNew;
            KilnItemsReceived& r = row.r;
            r.player = player;
            r.item = item;
            r.count = count;
            r.slot = a.slot;
            r.pide = a.pide;
            r.rarity = 0xFF;
            if (from) {
                r.kind = KILN_RECEIVED_INVENTORY;
                r.source = from;
            } else if (a.kind == OpKind::PutNew) {
                r.kind = tx.source ? KILN_RECEIVED_WORLD : KILN_RECEIVED_CREATED;
                r.source = tx.source;
            } else {
                r.kind = KILN_RECEIVED_UNKNOWN;
                r.source = tx.source;
            }
            if (tx.pickup && tx.operator_entity == player) r.flags |= KILN_RECEIVED_PICKUP;
            if (tx.kiln) {
                r.flags |= KILN_RECEIVED_BY_KILN;
                r.owner = tx.owner;
                r.ticket = tx.ticket;
            }
            r.step = tx.step;
        }
    }
    return out;
}

// After the hook read the item entities a commit created (rows with read_after: pide set when the slot now holds gear of
// that item): gear rows get the GEAR flag, and plain rows of one player, item, kind, source and flags merge into the first
// of them (its slot), counts added. Returns the rows left; order kept.
inline uint32_t finish(Row* rows, uint32_t n) {
    uint32_t w = 0;
    for (uint32_t i = 0; i < n; ++i) {
        KilnItemsReceived& r = rows[i].r;
        if (r.pide) {
            r.flags |= KILN_RECEIVED_GEAR;
            rows[w++] = rows[i];
            continue;
        }
        bool merged = false;
        for (uint32_t j = 0; j < w && !merged; ++j) {
            KilnItemsReceived& m = rows[j].r;
            if (m.pide || m.player != r.player || m.item != r.item || m.kind != r.kind || m.source != r.source ||
                m.flags != r.flags)
                continue;
            m.count += r.count;
            merged = true;
        }
        if (!merged) rows[w++] = rows[i];
    }
    return w;
}

}  // namespace kitems::received
