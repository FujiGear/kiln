// SPDX-License-Identifier: MIT
// Pure loot-context dispatch and listener ownership. Linux host tests use fake floats and a fault-flag invoker.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>

#include "services/kiln_loot.h"

namespace kiln::loot {

struct Counters {
    std::atomic<uint64_t> calls{0}, changed{0}, refused{0}, faults{0};
};

struct Listener {
    KilnHandle handle;
    KilnOwner owner;
    KilnLootFn fn;
    void* user;
    std::atomic<bool> live{true};
    Listener(KilnHandle h, KilnOwner o, KilnLootFn f, void* u) : handle(h), owner(o), fn(f), user(u) {}
};
using ListenerList = std::vector<std::shared_ptr<Listener>>;
static_assert(std::atomic<const ListenerList*>::is_always_lock_free && std::atomic<uint32_t>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free, "loot callbacks require lock-free snapshot admission");

// Like abilities.cpp's AttachSet: writers publish an immutable list, readers take only atomic loads/increments.
// The reader count precedes the pointer load (both seq_cst), so an exchanged list is freed only after all readers
// that could have seen it have left. Reclamation is on a writer, never a job thread. The live flag also closes old
// snapshots immediately on removal; a callback that already passed that admission check is allowed to finish.
class Listeners {
public:
    class Read {
    public:
        explicit Read(const Listeners& owner) : owner_(owner) {
            owner_.readers_.fetch_add(1, std::memory_order_seq_cst);
            list_ = owner_.published_.load(std::memory_order_seq_cst);
        }
        ~Read() { owner_.readers_.fetch_sub(1, std::memory_order_seq_cst); }
        Read(const Read&) = delete;
        Read& operator=(const Read&) = delete;
        const ListenerList* get() const { return list_; }
    private:
        const Listeners& owner_;
        const ListenerList* list_ = nullptr;
    };

    ~Listeners() { delete published_.load(); }  // process lifetime in production; host test readers have all left
    Read read() const { return Read(*this); }
    bool empty() const { return published_.load(std::memory_order_seq_cst) == nullptr; }
    uint32_t count() const { return count_.load(std::memory_order_relaxed); }

    KilnResult listen(KilnOwner owner, KilnLootFn fn, void* user, KilnHandle* out,
                      KilnResult (*check_owner)(KilnOwner) = nullptr) {
        if (out) *out = 0;
        if (!fn || !out) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        if (retired_owners_.contains(owner)) return KILN_ERR_REVOKED;
        // Checked while holding mu_: a racing retirement either rejects this registration or removes it afterward.
        if (check_owner) {
            const KilnResult rc = check_owner(owner);
            if (rc != KILN_OK) return rc;
        }
        const KilnHandle h = next_++;
        current_.push_back(std::make_shared<Listener>(h, owner, fn, user));
        publish();
        *out = h;
        return KILN_OK;
    }

    KilnResult unlisten(KilnHandle handle) {
        std::lock_guard lock(mu_);
        const auto it = std::find_if(current_.begin(), current_.end(),
                                     [handle](const auto& l) { return l->handle == handle; });
        if (it == current_.end()) return KILN_ERR_NOT_FOUND;
        (*it)->live.store(false, std::memory_order_seq_cst);
        current_.erase(it);
        publish();
        return KILN_OK;
    }

    void remove_owner(KilnOwner owner) {
        if (!owner) return;  // Kiln's immortal core owner
        std::lock_guard lock(mu_);
        retired_owners_.insert(owner);  // ids are never reused; even a late registration must stay refused
        const size_t before = current_.size();
        std::erase_if(current_, [owner](const auto& l) {
            if (l->owner != owner) return false;
            l->live.store(false, std::memory_order_seq_cst);
            return true;
        });
        if (current_.size() != before) publish();
    }

private:
    void publish() {  // mu_ held
        const auto* next = current_.empty() ? nullptr : new ListenerList(current_);
        const auto* old = published_.exchange(next, std::memory_order_seq_cst);
        if (old) retired_.emplace_back(old);
        count_.store(static_cast<uint32_t>(current_.size()), std::memory_order_relaxed);
        if (readers_.load(std::memory_order_seq_cst) == 0) retired_.clear();
    }
    std::mutex mu_;
    ListenerList current_;
    std::unordered_set<KilnOwner> retired_owners_;
    KilnHandle next_ = 1;
    std::atomic<const ListenerList*> published_{nullptr};
    mutable std::atomic<uint32_t> readers_{0};
    std::atomic<uint32_t> count_{0};
    std::vector<std::unique_ptr<const ListenerList>> retired_;
};

// These four floats are contiguous in the qualified context; native installation verifies all captured offsets.
struct Levels {
    float base_level, level_offset, range_min, range_max;
};
static_assert(sizeof(Levels) == 16 && offsetof(Levels, range_max) == 12);

inline bool same(const Levels& a, const Levels& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
inline bool server_world(uint8_t kind) { return kind == KILN_WORLD_SERVER; }

// A fresh local record per listener makes all identity fields read-only even if a native listener clobbers them.
// Invoke returns false when the production SEH guard (or the host fault flag) fired. Only a successful finite answer
// replaces the previous values. The final assignment is the only game-memory write; count it only after it succeeds.
template <class Invoke>
void apply(Levels& levels, KilnEntity source, KilnEntity opener, uint32_t scene_node,
           const ListenerList& listeners, Counters& counters, Invoke&& invoke) {
    if (listeners.empty()) return;
    counters.calls.fetch_add(1, std::memory_order_relaxed);
    const Levels original = levels;
    Levels chosen = original;
    for (const auto& l : listeners) {
        if (!l->live.load(std::memory_order_seq_cst)) continue;
        KilnLootRoll roll{sizeof(KilnLootRoll), source, opener, scene_node, KILN_LOOT_CONTAINER,
                          chosen.base_level, chosen.level_offset, chosen.range_min, chosen.range_max};
        if (!invoke(*l, roll)) {
            counters.faults.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        if (!std::isfinite(roll.base_level) || !std::isfinite(roll.level_offset) ||
            !std::isfinite(roll.range_min) || !std::isfinite(roll.range_max)) {
            counters.refused.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        chosen = {roll.base_level, roll.level_offset, roll.range_min, roll.range_max};
    }
    if (!same(chosen, original)) {
        levels = chosen;
        counters.changed.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace kiln::loot
