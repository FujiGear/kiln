// SPDX-License-Identifier: MIT
// kiln.net.holds (kiln_net_holds.h), the parts without the game: what is held from which player slot, read lock-free by the
// replication queue hook (net.cpp hk_enqueue), and the slot masks the tick thread derives from the holds and the players.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace knet::holds {

constexpr uint32_t kMax = 1024;   // KILN_NET_HOLDS_MAX
constexpr uint32_t kSeenMax = 64; // KILN_NET_HOLDS_SEEN_MAX
constexpr int kMaxParents = 8;    // as the Kiln-only template walk (net.cpp kMaxParents)

// The hook's view: sorted (entity, held slot mask) rows. One writer (the tick thread, under net.cpp's g_mu); readers on the
// game's replication threads retry while a publish is under way (a seqlock over atomics: release stores, acquire loads).
class Table {
public:
    // Tick thread: the rows (any order; entity 0 and mask 0 are dropped).
    void publish(std::vector<std::pair<uint32_t, uint32_t>> rows) {
        rows.erase(std::remove_if(rows.begin(), rows.end(), [](const auto& r) { return !r.first || !r.second; }), rows.end());
        std::sort(rows.begin(), rows.end());
        if (rows.size() > kMax) rows.resize(kMax);
        uint32_t any = 0;
        for (const auto& r : rows) any |= r.second;
        seq_.fetch_add(1, std::memory_order_acq_rel);  // odd: writing
        for (size_t i = 0; i < rows.size(); ++i) {
            ids_[i].store(rows[i].first, std::memory_order_release);
            masks_[i].store(rows[i].second, std::memory_order_release);
        }
        n_.store(static_cast<uint32_t>(rows.size()), std::memory_order_release);
        any_.store(any, std::memory_order_release);
        seq_.fetch_add(1, std::memory_order_release);  // even: done
    }

    // Slots some hold keeps something from (0: the hook has nothing to look up).
    uint32_t slots() const { return any_.load(std::memory_order_acquire); }

    // The slots `id` is held from (0: none). false: a publish kept overlapping (the caller keeps the entity back to be safe).
    bool lookup(uint32_t id, uint32_t* mask) const {
        for (int tries = 0; tries < 8; ++tries) {
            const uint32_t s0 = seq_.load(std::memory_order_acquire);
            if (s0 & 1) continue;
            uint32_t lo = 0, hi = std::min(n_.load(std::memory_order_acquire), kMax), m = 0;
            while (lo < hi) {
                const uint32_t mid = lo + (hi - lo) / 2;
                const uint32_t v = ids_[mid].load(std::memory_order_acquire);
                if (v == id) {
                    m = masks_[mid].load(std::memory_order_acquire);
                    break;
                }
                if (v < id) lo = mid + 1;
                else hi = mid;
            }
            // The loads above are acquire, so the check below cannot move before them (no fence: TSan does not model one).
            if (seq_.load(std::memory_order_relaxed) == s0) return *mask = m, true;
        }
        return false;
    }

private:
    std::atomic<uint32_t> seq_{0}, n_{0}, any_{0};
    std::atomic<uint32_t> ids_[kMax]{}, masks_[kMax]{};
};

// Whether `entity`, or a parent of it (up to kMaxParents), is held from `slot`. parent(id, &p) reads an entity's parent
// (false: it cannot be read: the walk ends there). An inconsistent read keeps the entity back (it goes out later, when the
// player's job sends what was kept back).
template <class ParentFn>
bool held(const Table& t, uint32_t entity, uint32_t slot, ParentFn&& parent) {
    if (slot >= 32 || !((t.slots() >> slot) & 1)) return false;
    uint32_t id = entity;
    for (int depth = 0; depth <= kMaxParents && id != 0; ++depth) {
        uint32_t mask = 0;
        if (!t.lookup(id, &mask) || ((mask >> slot) & 1)) return true;
        if (depth == kMaxParents) break;
        uint32_t p = 0;
        if (!parent(id, &p)) return false;
        id = p;
    }
    return false;
}

// The holds the tick thread keeps: entity -> the player entities that see it.
using Holds = std::map<uint32_t, std::vector<uint32_t>>;

// A player slot of this world: its player entity, and whether it is the local machine's (a host's own game: never held).
struct Slot {
    uint32_t slot;
    uint32_t player;
    bool local;
};

// The rows for Table::publish: each held entity is held from every slot (players who join later included) but the local
// machine's and its seen_by players'. A slot whose player is not known yet is held (what was kept goes out once it is).
inline std::vector<std::pair<uint32_t, uint32_t>> rows(const Holds& holds, const std::vector<Slot>& slots) {
    uint32_t local = 0;
    for (const auto& s : slots)
        if (s.local && s.slot < 32) local |= 1u << s.slot;
    std::vector<std::pair<uint32_t, uint32_t>> out;
    out.reserve(holds.size());
    for (const auto& [entity, seen] : holds) {
        uint32_t allowed = local;
        for (const auto& s : slots)
            if (s.slot < 32 && std::find(seen.begin(), seen.end(), s.player) != seen.end()) allowed |= 1u << s.slot;
        out.emplace_back(entity, ~allowed);
    }
    return out;
}

// The slots that `now` holds less from than `before` (sorted rows, as rows() and Table::publish keep them): a released
// hold, a player a hold names now, a slot whose player became known and is named. What those slots' jobs kept back is
// sent (each id looked at again by the hook), so a slot that gets nothing new is not woken.
inline uint32_t lost(const std::vector<std::pair<uint32_t, uint32_t>>& before, const std::vector<std::pair<uint32_t, uint32_t>>& now) {
    uint32_t out = 0;
    for (const auto& [entity, mask] : before) {
        const auto it = std::lower_bound(now.begin(), now.end(), std::make_pair(entity, 0u));
        out |= mask & ~(it != now.end() && it->first == entity ? it->second : 0u);
    }
    return out;
}

}  // namespace knet::holds
