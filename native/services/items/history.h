// SPDX-License-Identifier: MIT
// kiln.items: the move history (0.2.0-dev.32.12, lane take-unchanged; kiln_items.h "move marks"). An item moved A -> B -> A
// keeps its item entity, its stamp and its slot, so a checked take submitted before the round trip could not tell. The
// history gives every item entity a move mark that changes whenever the item moves (any move the game's commit makes:
// the game's own, another loader's through the game's transaction, Kiln's), a read returns it (read_marked) and a take
// can require it unchanged (KILN_ITEMS_TAKE_UNMOVED). Design: out/take-unchanged/DESIGN.md of the dev.32 wave.
//
// MoveHistory is plain data and one mutex (no game memory): the commit hook records on whatever thread commits, reads
// and the take's check run on the tick thread and in kiln.items' program. It fails closed: whatever it cannot be sure of
// makes every mark handed out so far stale (a take naming one is refused), never fresh.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <new>
#include <unordered_map>

#include "kiln_api.h"
#include "services/kiln_items.h"

namespace kitems {

class MoveHistory {
public:
    // Item entities remembered as moved since the last forget; one more makes it forget (never pruned by "is the item
    // still there": a false "gone" would give a moved item its old mark back, the unsafe direction).
    static constexpr size_t kMaxEntries = 65536;
    // Reserved, never a current mark: a read overlapping an original commit must be refused, not silently unmarked.
    static constexpr uint64_t kStaleMark = ~uint64_t{0};

    // The hook brackets the WHOLE original commit (also on SEH unwind and when nested). Atomics avoid taking the table
    // mutex twice more on every commit. Readers check both before their slot read and when collecting its marks.
    void commit_begin() { commits_.fetch_add(1); }
    void commit_end() { commits_.fetch_sub(1); }

    // Starts it (no-op while running): a new floor, the mark of every item entity that has not moved since. Returns
    // whether it runs.
    bool start() {
        std::lock_guard lock(mu_);
        if (dead_) return false;
        if (!on_) {
            on_ = true;
            floor_ = advance_locked();
        }
        return on_;
    }
    // Off until a restart (faults): every mark is 0 from now on; start() refuses.
    void kill() {
        std::lock_guard lock(mu_);
        on_ = false;
        dead_ = true;
        last_.clear();
    }
    bool on() const {
        std::lock_guard lock(mu_);
        return on_;
    }
    bool dead() const {
        std::lock_guard lock(mu_);
        return dead_;
    }

    // Snapshot taken before a read reads its slots: newest sequence, kStaleMark while any commit is in flight, 0 off.
    uint64_t now() const {
        std::lock_guard lock(mu_);
        return on_ ? (commits_.load() ? kStaleMark : seq_) : 0;
    }
    // The move mark of item entity `e` now: the mark of the last commit that moved it since the floor, else the floor; 0
    // while off.
    uint64_t mark(uint32_t e) const {
        std::lock_guard lock(mu_);
        return mark_locked(e);
    }
    // The mark a read hands out for `e`, given `snapshot` = now() before the read: a mark newer than the snapshot (the
    // item moved while the read ran) is handed out as the snapshot, which `e`'s mark can never be again (marks only
    // grow), so a take naming it is refused. An overlapping original commit instead gives kStaleMark (never current):
    // its moves were already noted but have not finished yet. Neither case may return 0 (the unchecked fallback).
    uint64_t mark_seen(uint32_t e, uint64_t snapshot) const {
        std::lock_guard lock(mu_);
        const uint64_t m = mark_locked(e);
        if (!m || !snapshot) return 0;
        if (snapshot == kStaleMark || commits_.load()) return kStaleMark;
        return m > snapshot ? snapshot : m;
    }

    // One committed transaction moved these item entities: one new mark for all of them. False: allocation failed;
    // everything was forgotten under the same lock, including any partially inserted batch. Never throw into the game.
    bool moved(const uint32_t* ids, uint32_t n) {
        if (!n) return true;
        std::lock_guard lock(mu_);
        if (!on_) return true;
        const uint64_t m = advance_locked();
        if (!m) return true;
        try {
            for (uint32_t i = 0; i < n; ++i) last_[ids[i]] = m;
        } catch (const std::bad_alloc&) {
            forget_locked();
            return false;
        }
        if (last_.size() > kMaxEntries) forget_locked();
        return true;
    }
    // Every mark handed out so far is stale (a commit that could not be read whole, a world that closed or started, ids
    // that start again).
    void forget() {
        std::lock_guard lock(mu_);
        if (on_) forget_locked();
    }

    size_t size() const {
        std::lock_guard lock(mu_);
        return last_.size();
    }
    uint64_t forgets() const {
        std::lock_guard lock(mu_);
        return forgets_;
    }

private:
    uint64_t mark_locked(uint32_t e) const {
        if (!on_) return 0;
        const auto it = last_.find(e);
        return it == last_.end() ? floor_ : it->second;
    }
    uint64_t advance_locked() {
        // Never wrap or issue the reserved stale-read value, even at sequence exhaustion.
        if (seq_ == kStaleMark - 1) {
            on_ = false;
            dead_ = true;
            last_.clear();
            return 0;
        }
        return ++seq_;
    }
    void forget_locked() {
        last_.clear();
        floor_ = advance_locked();
        ++forgets_;
    }

    std::atomic<uint64_t> commits_{0};
    mutable std::mutex mu_;
    std::unordered_map<uint32_t, uint64_t> last_;
    uint64_t seq_ = 0, floor_ = 0, forgets_ = 0;
    bool on_ = false, dead_ = false;
};

// ---- the process' history and the commit hook (received.cpp, beside the hook it shares with items received) ----

// The one history of the process.
MoveHistory& move_history();
// Whether marks can be handed out here: feature items.received (the commit's op layout), the hook placed or placeable,
// not turned off. KILN_ITEMS_HAS_MOVE_MARKS. Any thread.
bool history_available();
// Tick thread (no world job runs): places the hook on the game's commit if it is not in yet and starts the history.
// False: it cannot run (history_available() false); marks are 0 then.
bool history_start();
// read_marked's two halves (items.cpp), on the tick thread: before the read, the history started and its sequence now (0:
// no marks); after it, slot i's mark in marks[i] (0 for an empty slot, a plain stack, or snapshot 0).
uint64_t history_read_begin();
void history_read_marks(const KilnItemsSlot* slots, uint32_t n, uint64_t snapshot, uint64_t* marks);
// The take's check (in kiln.items' program, right before the removal): 0 the item entity's mark is still `mark`, 1 it
// moved since (or every mark was forgotten), 2 the history is off.
int history_check(uint32_t pide, uint64_t mark);
// A server world closed or started, or the entity id counter went down: every mark is stale.
void history_forget(const char* why);

}  // namespace kitems
