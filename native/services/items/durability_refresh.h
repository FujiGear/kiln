// SPDX-License-Identifier: MIT
// kiln.items, live-balance 4c: the loaded item entities' maximum durability follows a live change of the durability balance
// rows (kiln.internal.items, items_internal.h). Pure logic, no game memory (host test tests/durability_refresh_test.cpp);
// gear.cpp runs it in Pre on the tick thread, server world only, over kiln.world's find and its own gear queue.
//
// The game computes an item's maximum durability once: item_durability_init, while ItemState lacks DurabilityInitialized.
// Clearing that bit (a DURABILITY_REFRESH gear write: gear_logic.h clears the bit and nothing else) makes it compute the maximum
// again at the table's current values, keeping current at the same share (out/research/rbal4/ANSWER.md section 3). So:
//  - one sweep per effective revision: every loaded entity with ItemState (find, asked again with the size it reports: no fixed
//    buffer), those item_durability_init computes (classify), one stamped refresh each for those it computed already. One whose
//    bit is clear is still to be computed by the game, at the table as it is now: it counts as refreshed, nothing is queued;
//  - a newer revision during a sweep starts it again from the start (an item already refreshed is refreshed again: the game's
//    recompute keeps the ratio, so twice is the same as once);
//  - backpressure: at most kInFlight of the sweep's requests wait in the gear queue (it admits 1024 for everyone and applies 32
//    a step), never more than the queue's room; the rest waits at the cursor for the next Pre, nothing is skipped;
//  - later-loaded items: once a durability change happened in this world session, every kRecheckSteps the loaded entities are
//    listed again and an (entity, stamp) not yet refreshed at the current revision is refreshed (one set per revision, cleared
//    on a new revision and at the world's end). A DROPPED request leaves the set, so the next check queues it again;
//  - at most kReadsPerStep entity reads per Pre, candidates or not.
// Threads: notify() any thread (an atomic); everything else the tick thread (Pre, and the gear results' callbacks in Pre).
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "services/kiln_items.h"

namespace kitems::refresh {

constexpr uint32_t fnv1a(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}
constexpr uint32_t kItemStateHash = 0x3a2fac75u;  // keen::ecs::ItemState: every item entity has it
constexpr uint32_t kUsedItemHash = 0x0b02361du;   // keen::ecs::UsedItem: item_durability_init's required read
static_assert(kItemStateHash == fnv1a("keen::ecs::ItemState") && kUsedItemHash == fnv1a("keen::ecs::UsedItem"));
constexpr uint64_t kRecheckSteps = 64;  // the later-loaded items' check, at most this often
constexpr uint32_t kReadsPerStep = 256; // entity reads per Pre
constexpr uint32_t kInFlight = 64;      // the sweep's own requests waiting in the gear queue at most (2 x its 32 a step)
constexpr uint32_t kFirstFind = 1024;   // the first find's buffer; it keeps the size of the largest world seen

struct Candidate {
    KilnEntity entity = 0;
    uint32_t stamp = 0;
    uint32_t item = 0;
};

// item_durability_init computes this entity's maximum while its DurabilityInitialized bit is clear: an item entity whose item
// is in the registry (gear's read_state found it), with UsedItem (the program's required read) and a Durability with both
// values (it writes them). Where the item is (worn, a backpack, storage, the ground) does not matter.
inline bool recomputable(bool found, const KilnItemsGearState& s, bool used_item) {
    return found && used_item && (s.flags & KILN_ITEMS_GEAR_HAS_DURABILITY);
}
// What one entity's read says.
enum class Seen : uint8_t {
    Other,      // nothing to refresh: not recomputable, no stamp (item instances off), or gone
    Computing,  // its bit is clear: the game computes it at its next step, at the table as it is now (nothing to queue)
    Candidate,  // computed already: a refresh clears the bit, so the game computes it again at the current table
};
inline Seen classify(bool found, const KilnItemsGearState& s, bool used_item, uint32_t stamp) {
    if (stamp == 0 || !recomputable(found, s, used_item)) return Seen::Other;
    return (s.flags & KILN_ITEMS_GEAR_DURABILITY_INIT) ? Seen::Candidate : Seen::Computing;
}
inline bool is_candidate(bool found, const KilnItemsGearState& s, bool used_item, uint32_t stamp) {
    return classify(found, s, used_item, stamp) == Seen::Candidate;
}
// The request for one: DURABILITY_REFRESH alone (never REPAIR, DURABILITY_MAX or DURABILITY), the stamp and item it was read
// with, so the program's recheck skips an entity that is gone or holds another item by then.
inline KilnItemsGearRequest request(const Candidate& c) {
    KilnItemsGearRequest r{};
    r.size = sizeof r;
    r.flags = KILN_ITEMS_GEAR_DURABILITY_REFRESH;
    r.entity = c.entity;
    r.stamp = c.stamp;
    r.item = c.item;
    return r;
}

// What the gear queue said to one request: queued, full now (the request waits at the cursor), gear writes unavailable now.
enum class Admit : uint8_t { Queued, Full, Unavailable };

// One pass (a revision's sweep, or a later check): what it queued and how its requests ended.
struct PassStats {
    uint32_t queued = 0;
    uint32_t computing = 0;  // seen with the bit clear: the game's own computation, at the current table, was still to come
    uint32_t refreshed = 0;  // DONE, the bit cleared: the game recomputes the maximum
    uint32_t unchanged = 0;  // DONE without a change: the bit was clear by then (the game's own computation was still to come)
    uint32_t stale = 0;      // STALE: gone, or another item at that entity (run_impl's recheck)
    uint32_t dropped = 0;    // DROPPED: the world did not run the program; queued again at the next check
    uint32_t failed = 0;     // anything else (REFUSED, UNAVAILABLE)
};

struct StepReport {
    uint64_t revision = 0;
    bool started = false;     // a new revision: the sweep (re)started from the start
    bool enumerated = false;  // the loaded entities were listed in this Pre
    bool finished = false;    // a pass ended: the first of its revision, or a check that queued something (pass, first_pass)
    bool first_pass = false;
    bool full = false;        // the queue (or the sweep's share of it) is full: the rest waits for the next Pre
    bool unavailable = false; // gear writes are unavailable now: the rest waits
    KilnResult find = KILN_OK; // not OK: the list could not be read; tried again in the next Pre
    uint32_t found = 0, read = 0, queued = 0;
    PassStats pass{};
};

class Sweep {
public:
    // Any thread (kiln.internal.items): an effective change of a durability row landed.
    void notify() { requested_.fetch_add(1, std::memory_order_acq_rel); }
    // Is there a durability change in this world session (or one to start)? One atomic load while there is none.
    bool due() const { return active_ || requested_.load(std::memory_order_acquire) != rev_; }
    // Does step() have anything to do in this Pre: a new revision, a list to read, a pass to feed or finish, a check due?
    bool busy(uint64_t now) const {
        return requested_.load(std::memory_order_acquire) != rev_ || (active_ && (enumerate_ || pass_open_ || now >= next_check_));
    }
    // No server world (the menu, a joined client): nothing is loaded to refresh, and an item loaded later is computed at the
    // table as it is then. A change now is not kept for later.
    void idle() {
        if (active_ || !flights_.empty()) world_end();
        rev_ = requested_.load(std::memory_order_acquire);
    }
    // The world ended: the next session starts without a change; results still to come for this one are ignored.
    void world_end() {
        rev_ = requested_.load(std::memory_order_acquire);
        active_ = enumerate_ = pass_open_ = first_ = false;
        list_.clear();
        cursor_ = 0;
        refreshed_.clear();
        flights_.clear();
        current_ = 0;
        next_check_ = 0;
        pass_ = PassStats{};
    }

    // Pre, tick thread. Env: KilnResult find(KilnEntity*, uint32_t capacity, uint32_t* count) (kiln.world's find over
    // ItemState); Seen read(KilnEntity, Candidate*) (read it: classify, and the entity, stamp and item for any but Other);
    // uint32_t room() (what the gear queue admits now); Admit submit(const Candidate&, uint64_t* ticket) (queue request(c); its
    // result reaches done).
    template <class Env>
    StepReport step(uint64_t now, Env& env) {
        StepReport r;
        const uint64_t want = requested_.load(std::memory_order_acquire);
        if (want != rev_) {  // a newer effective change: from the start, every item again
            rev_ = want;
            active_ = true;
            refreshed_.clear();
            list_.clear();
            cursor_ = 0;
            current_ = 0;  // the older revision's requests still run; their results no longer count
            enumerate_ = true;
            first_ = true;
            r.started = true;
        }
        r.revision = rev_;
        if (!active_) return r;
        // later-loaded items: list them again once the last pass is over and kRecheckSteps passed since its list
        if (!enumerate_ && !pass_open_ && now >= next_check_) enumerate_ = true;
        if (enumerate_) {
            r.find = enumerate(env);
            if (r.find != KILN_OK) return r;  // nothing lost: listed again in the next Pre
            enumerate_ = false;
            pass_open_ = true;
            cursor_ = 0;
            next_check_ = now + kRecheckSteps;
            pass_ = PassStats{};
            r.enumerated = true;
            r.found = static_cast<uint32_t>(list_.size());
        }
        if (!pass_open_) return r;
        feed(env, r);
        if (cursor_ >= list_.size() && current_ == 0) {  // fed, and every request of it came back
            pass_open_ = false;
            if (first_ || pass_.queued) {
                r.finished = true;
                r.first_pass = first_;
                r.pass = pass_;
            }
            first_ = false;
        }
        return r;
    }

    // A result of one of the sweep's requests (gear's callback, Pre). Anything else, or one from before the world ended, is
    // ignored; one of an older revision only frees its place (the newer sweep queues that item again).
    void done(uint64_t ticket, int32_t status, uint32_t changed) {
        const auto it = flights_.find(ticket);
        if (it == flights_.end()) return;
        const Flight f = it->second;
        flights_.erase(it);
        if (f.rev != rev_ || !active_) return;
        if (current_) --current_;
        switch (status) {
        case KILN_ITEMS_GEAR_DONE: ++((changed & KILN_ITEMS_GEAR_CHANGED_STATE) ? pass_.refreshed : pass_.unchanged); break;
        case KILN_ITEMS_GEAR_STALE: ++pass_.stale; break;
        case KILN_ITEMS_GEAR_DROPPED:
            ++pass_.dropped;
            refreshed_.erase(f.key);  // not refreshed: the next check queues it again
            break;
        default: ++pass_.failed; break;
        }
    }

    uint32_t in_flight() const { return static_cast<uint32_t>(flights_.size()); }
    bool active() const { return active_; }
    uint64_t revision() const { return rev_; }

private:
    struct Flight {
        uint64_t rev;
        uint64_t key;
    };
    static uint64_t key(const Candidate& c) { return (static_cast<uint64_t>(c.entity) << 32) | c.stamp; }

    // Every loaded entity with ItemState into list_, the buffer grown to the count find reports (it cannot change between two
    // calls in Pre; the loop does not rely on that). No ItemState type in this world: no item entity.
    template <class Env>
    KilnResult enumerate(Env& env) {
        constexpr size_t kMax = std::numeric_limits<uint32_t>::max();
        list_.resize(std::min(std::max<size_t>(list_.capacity(), kFirstFind), kMax));
        for (int tries = 0; tries < 8; ++tries) {
            uint32_t n = 0;
            const KilnResult rc = env.find(list_.data(), static_cast<uint32_t>(list_.size()), &n);
            if (rc == KILN_OK && n <= list_.size()) {
                list_.resize(n);
                return KILN_OK;
            }
            if (rc == KILN_ERR_NOT_FOUND) {
                list_.clear();
                return KILN_OK;
            }
            if (rc != KILN_ERR_BUFFER_TOO_SMALL || n <= list_.size()) {
                list_.clear();
                return rc == KILN_OK ? KILN_ERR_INTERNAL : rc;
            }
            list_.resize(std::min<size_t>(static_cast<size_t>(n) + n / 4 + 16, kMax));
        }
        list_.clear();
        return KILN_ERR_BUFFER_TOO_SMALL;
    }

    // From the cursor: read, and queue each candidate not yet refreshed at this revision while the queue admits it.
    template <class Env>
    void feed(Env& env, StepReport& r) {
        const uint32_t flying = static_cast<uint32_t>(flights_.size());
        uint32_t room = std::min(env.room(), flying < kInFlight ? kInFlight - flying : 0u);
        while (cursor_ < list_.size() && r.read < kReadsPerStep) {
            Candidate c{};
            ++r.read;
            const Seen seen = env.read(list_[cursor_], &c);
            if (seen == Seen::Other || refreshed_.count(key(c))) {
                ++cursor_;
                continue;
            }
            if (seen == Seen::Computing) {  // the game computes it at the current table: refreshed at this revision
                refreshed_.insert(key(c));
                ++pass_.computing;
                ++cursor_;
                continue;
            }
            if (room == 0) {  // backpressure: this entity is read again in the next Pre
                r.full = true;
                return;
            }
            uint64_t ticket = 0;
            const Admit a = env.submit(c, &ticket);
            if (a != Admit::Queued) {
                (a == Admit::Full ? r.full : r.unavailable) = true;
                return;
            }
            refreshed_.insert(key(c));
            flights_[ticket] = Flight{rev_, key(c)};
            ++current_;
            ++cursor_;
            --room;
            ++r.queued;
            ++pass_.queued;
        }
    }

    std::atomic<uint64_t> requested_{0};    // effective changes counted (any thread)
    uint64_t rev_ = 0;                      // the revision the sweep works on
    bool active_ = false;                   // a durability change happened in this world session
    bool enumerate_ = false, pass_open_ = false, first_ = false;
    std::vector<KilnEntity> list_;          // this pass's loaded ItemState entities
    size_t cursor_ = 0;
    uint64_t next_check_ = 0;
    std::unordered_set<uint64_t> refreshed_;               // (entity, stamp) queued, or computed by the game, at this revision
    std::unordered_map<uint64_t, Flight> flights_;         // ticket -> its request, any revision, until its result
    uint32_t current_ = 0;                                 // this pass's requests still out
    PassStats pass_{};
};

}  // namespace kitems::refresh
