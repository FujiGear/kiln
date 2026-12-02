// SPDX-License-Identifier: MIT
// kiln.spawn's origin records (kiln_spawn.h origin(), since 0.2.0-dev.32.12): who made an entity through kiln.spawn, kept
// from the moment do_spawn created it, and the check that the entity under the id now is that one. Plain data and one leaf
// mutex; nothing here touches game memory (spawn.cpp reads the entity through kiln.world and hands the facts to check()).
// Host-tested: tests/origin_test.cpp.
//
// Why the check is enough (docs/kiln/services/spawn.md "Who made an entity"): a record names one server world (its
// session; the records are dropped when a world stops or starts); in one world the engine never hands an id to a second
// entity (its id counter only grows), and should it, the second entity has another generation. Tracked spawns also keep
// Kiln's existing SpawnTime marker (ECS now + 1..997 ns); NO_TRACK keeps ECS now and requires the captured generation.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "kiln_api.h"

namespace kspawn::origin {

constexpr size_t kMaxRecords = 32768;  // more at once: the oldest is dropped first

struct Record {
    uint32_t entity = 0;
    uint32_t session = 0;      // kiln.spawn's server-world session when it was made (never 0 in a record)
    int64_t spawn_time = 0;    // the SpawnTime the entity was created with
    bool own_marker = false;   // tracked spawn's marker; false: NO_TRACK's ECS now or the caller's own value
    bool has_ref = false;      // kiln.world read the entity right after the create: generation and world_session are set
    uint32_t generation = 0;   // the engine's generation of the id then
    uint64_t world_session = 0;  // kiln.world's session then
    KilnOwner owner = 0;       // spawn_by's / the Gate's owner; 0: the call named none
    uint64_t stamp = 0;        // the spawn stamp (Kiln.Spawn's EntityRef serial)
    uint32_t flags = 0;        // the request's KILN_SPAWN_* flags
    double made_at = 0;        // seconds (the sweep leaves young records alone)
    uint64_t seq = 0;          // set by add(): its place in the eviction order
    char mod[64] = {};         // the mod id the spawn named, NUL-terminated
};

// What kiln.world says about the entity under the id now.
struct Now {
    enum Status { Alive, Absent, Stale, Unreadable, Unavailable };
    Status status = Unavailable;
    uint32_t generation = 0;
    bool has_spawn_time = false;  // its SpawnTime was read (the entity has one)
    int64_t spawn_time = 0;
};

enum class Verdict {
    Spawned,    // the entity under the id now is the one the record names
    Gone,       // it is not: no entity, another world, another generation, another (or no) SpawnTime
    Unchecked,  // it could not be told: the reads are off or failed, or a caller's own SpawnTime without a generation
};

// The record against the entity now. Pure.
inline Verdict check(const Record& r, const Now& n) {
    switch (n.status) {
        case Now::Absent:
        case Now::Stale:
            return Verdict::Gone;
        case Now::Unreadable:
        case Now::Unavailable:
            return Verdict::Unchecked;
        case Now::Alive:
            break;
    }
    if (r.has_ref && n.generation != r.generation) return Verdict::Gone;
    if (!n.has_spawn_time || n.spawn_time != r.spawn_time) return Verdict::Gone;
    // a SpawnTime the caller chose may be a value the game writes too: only the engine's generation proves it then
    if (!r.own_marker && !r.has_ref) return Verdict::Unchecked;
    return Verdict::Spawned;
}

// Kiln's SpawnTime marker: ECS now (whole ticks) plus 1..997 ns, never a value the game writes (spawn.cpp spawn_marker).
inline int64_t marker(int64_t ecs_now, uint64_t n) { return ecs_now + 1 + static_cast<int64_t>(n % 997); }

// The records. Any thread; the lock is held only to copy a record in or out.
class Registry {
public:
    // Records r (a record of the same id is replaced). Past kMaxRecords the oldest is dropped. Returns its seq.
    uint64_t add(Record r) {
        std::lock_guard lock(mu_);
        auto it = by_id_.find(r.entity);
        if (it != by_id_.end()) {
            order_.erase(it->second.seq);
            by_id_.erase(it);
        }
        while (by_id_.size() >= kMaxRecords && !order_.empty()) {
            by_id_.erase(order_.begin()->second);
            order_.erase(order_.begin());
            ++evicted_;
        }
        r.seq = next_++;
        order_[r.seq] = r.entity;
        by_id_[r.entity] = r;
        count_.store(by_id_.size(), std::memory_order_release);
        return r.seq;
    }
    // The record of `entity` made in `session` (false: none, or of another world).
    bool find(uint32_t entity, uint32_t session, Record* out) const {
        if (count_.load(std::memory_order_acquire) == 0 || !entity || !session) return false;
        std::lock_guard lock(mu_);
        auto it = by_id_.find(entity);
        if (it == by_id_.end() || it->second.session != session) return false;
        *out = it->second;
        return true;
    }
    // Revalidate a copied record after the world reads, without keeping the lock across those calls.
    bool current(const Record& r) const {
        std::lock_guard lock(mu_);
        auto it = by_id_.find(r.entity);
        return it != by_id_.end() && it->second.seq == r.seq && it->second.session == r.session;
    }
    // Drops the record of `entity` (any).
    bool drop(uint32_t entity) {
        std::lock_guard lock(mu_);
        auto it = by_id_.find(entity);
        if (it == by_id_.end()) return false;
        order_.erase(it->second.seq);
        by_id_.erase(it);
        count_.store(by_id_.size(), std::memory_order_release);
        return true;
    }
    // Drops that very record: a newer record of the same id (a spawn since it was copied out) stays.
    bool drop_if(uint32_t entity, uint64_t seq) {
        std::lock_guard lock(mu_);
        auto it = by_id_.find(entity);
        if (it == by_id_.end() || it->second.seq != seq) return false;
        order_.erase(seq);
        by_id_.erase(it);
        count_.store(by_id_.size(), std::memory_order_release);
        return true;
    }
    void clear() {
        std::lock_guard lock(mu_);
        by_id_.clear();
        order_.clear();
        cursor_ = 0;
        count_.store(0, std::memory_order_release);
    }
    size_t size() const { return count_.load(std::memory_order_acquire); }
    uint64_t evicted() const {
        std::lock_guard lock(mu_);
        return evicted_;
    }
    // Examine at most `n` records for the sweep, returning those made before `made_before`. Young records consume the
    // budget too. Round robin over the eviction order, resuming where the last call stopped (wraps).
    std::vector<Record> next_for_sweep(size_t n, double made_before) {
        std::vector<Record> out;
        std::lock_guard lock(mu_);
        if (order_.empty() || !n) return out;
        auto it = order_.upper_bound(cursor_);
        if (it == order_.end()) it = order_.begin();
        const uint64_t first = it->first;
        size_t examined = 0;
        do {
            const Record& r = by_id_.at(it->second);
            if (r.made_at < made_before) out.push_back(r);
            cursor_ = it->first;
            if (++it == order_.end()) it = order_.begin();
        } while (++examined < n && it->first != first);
        return out;
    }

private:
    mutable std::mutex mu_;
    std::unordered_map<uint32_t, Record> by_id_;
    std::map<uint64_t, uint32_t> order_;  // seq -> entity
    std::atomic<size_t> count_{0};
    uint64_t next_ = 1, cursor_ = 0, evicted_ = 0;
};

// Copies a mod id into a record's field (clipped, NUL-terminated).
inline void set_mod(Record* r, const char* p, size_t n) {
    const size_t k = n < sizeof r->mod - 1 ? n : sizeof r->mod - 1;
    if (k) std::memcpy(r->mod, p, k);
    r->mod[k] = 0;
}

}  // namespace kspawn::origin
