// SPDX-License-Identifier: MIT
// kiln.combat max health (Combat.RaiseMaxHealth, since 0.2.0-dev.32.11): the portable part. A raise is "at least T" per
// owner; Kiln's share of the creature's <Health>_Max_Adder slot (the game's own max-health modifier, where food, rings and
// armour add theirs) is max(0, highest T - natural), natural = the max without Kiln's share. Each Pre the service reads the
// raised creatures and carries out plan(): follow the natural max (level, player count, the game's buffs), give the share
// back when the raises end, put the current value back at its share after the game's enemy scaling re-based it, and forget
// an entity that is no longer the one raised. Evidence: docs/re/combat.md "Maximum health". Host test:
// tests/max_health_test.cpp. No Windows, no game.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

namespace kc::maxhp {

inline constexpr int32_t kMaxTarget = 1000000000;  // the range of creatureState's health (KILN_MAX_HEALTH_TARGET_MAX)
inline constexpr size_t kMaxEntities = 4096;       // raised entities at once

// Kiln identity stamps (core/src/entity_stamp.h): bits 60-63 = place + 1 (1 players, 3 spawn), bit 59 of a spawn stamp = a
// tracker serial, else the entity's SpawnTime; 0 = none. Is the entity under the id now (stamp `now`) the one raised?
// A SpawnTime names one spawn; an entity loaded from the save has none (and every entity spawned later has one), and
// kiln.spawn may find a loaded one's tracker record later, so none and a tracker serial are the same entity unless both
// are serials that differ. Player stamps (sessions) match exactly.
inline bool same_entity(uint64_t raised, uint64_t now) {
    if (raised == now) return true;
    constexpr uint64_t kTracker = 1ull << 59;
    auto players = [](uint64_t s) { return (s >> 60) == 1; };
    auto spawn_time = [&](uint64_t s) { return s != 0 && !players(s) && !(s & kTracker); };
    if (players(raised) || players(now) || spawn_time(raised) || spawn_time(now)) return false;
    return raised == 0 || now == 0;
}

// One raised entity's Health slots now.
struct Reading {
    int32_t current = 0, max = 0, base = 0, adder = 0;
    uint64_t stamp = 0;             // the identity stamp it carries now
    bool rescaled_by_game = false;  // it has DynamicEnemyScaling: the game's enemy_scaling re-bases its health
};

struct Entry {
    std::map<uint64_t, int32_t> targets;  // owner -> at least
    int32_t applied = 0;                  // Kiln's share of the Adder slot now
    uint64_t stamp = 0;                   // identity when first raised
    int32_t last_base = 0;                // <Health>_Max_Base at the last pass
    bool base_known = false;
    int32_t target() const {
        int32_t t = 0;
        for (const auto& [owner, v] : targets) t = std::max(t, v);
        return t;
    }
};

struct Plan {
    bool gone = false;          // another entity under the id: forget it, never write
    bool remade = false;        // the same entity's Adder slot holds less than Kiln's share: the game re-made its health
    int32_t natural = 0;        // the max without Kiln's share
    int32_t bonus = 0;          // Kiln's share after the write
    int32_t adder_delta = 0;    // to add to the Adder slot (the game's attrAdd re-runs the max's formula)
    bool set_current = false;   // then set the current value to `current`
    int32_t current = 0;
};

inline Plan plan(const Entry& e, const Reading& r) {
    Plan p;
    if (!same_entity(e.stamp, r.stamp)) return p.gone = true, p;
    int32_t applied = e.applied;
    if (r.adder < applied) applied = 0, p.remade = true;  // nothing of Kiln's is left to take back
    const int64_t natural = static_cast<int64_t>(r.max) - applied;
    const int64_t others = static_cast<int64_t>(r.adder) - applied;  // the game's own modifiers in the slot
    int64_t bonus = std::max<int64_t>(0, static_cast<int64_t>(e.target()) - natural);
    bonus = std::min<int64_t>(bonus, static_cast<int64_t>(INT32_MAX) - std::max<int64_t>(others, 0));  // the slot stays s32
    bonus = std::min<int64_t>(bonus, static_cast<int64_t>(INT32_MAX) - std::max<int64_t>(natural, 0));  // and so does the max
    bonus = std::max<int64_t>(bonus, 0);
    p.natural = static_cast<int32_t>(std::clamp<int64_t>(natural, INT32_MIN, INT32_MAX));
    p.bonus = static_cast<int32_t>(bonus);
    p.adder_delta = static_cast<int32_t>(bonus - applied);
    // The game's enemy_scaling (a level or player-count change) wrote <Health>_Max_Base and then the current value as
    // trunc(base x old current / old max): its share of the BASE, not of the max with the Adder (docs/re/combat.md). Put it
    // back at that share of the new max. Only with a share of Kiln's in the slot, on a creature the game scales, alive.
    if (r.rescaled_by_game && e.base_known && r.base != e.last_base && applied > 0 && r.base > 0 && r.current > 0) {
        const int64_t new_max = natural + bonus;
        const double share = std::min(1.0, static_cast<double>(r.current) / r.base);
        p.set_current = new_max > 0;
        p.current = static_cast<int32_t>(std::clamp<int64_t>(std::llround(share * static_cast<double>(new_max)), 1, std::max<int64_t>(new_max, 1)));
    }
    return p;
}

// The raises of every entity. Not thread-safe: the service guards it.
class Book {
public:
    // Owner `owner` raises entity `e` to at least `target`. A new entity takes `stamp`; nullptr (and *full) when kMaxEntities
    // other entities are raised already.
    Entry* raise(uint32_t e, uint64_t owner, int32_t target, uint64_t stamp, bool* full) {
        *full = false;
        auto it = m_.find(e);
        if (it == m_.end()) {
            if (m_.size() >= kMaxEntities) return *full = true, nullptr;
            it = m_.emplace(e, Entry{}).first;
            it->second.stamp = stamp;
        }
        it->second.targets[owner] = target;
        return &it->second;
    }
    Entry* find(uint32_t e) {
        auto it = m_.find(e);
        return it == m_.end() ? nullptr : &it->second;
    }
    // The owner's raise of `e` ends (the next plan gives back what no other raise needs). false: it had none.
    bool release(uint32_t e, uint64_t owner) {
        Entry* en = find(e);
        return en && en->targets.erase(owner) > 0;
    }
    // Every raise of `owner` ends; returns how many.
    size_t release_owner(uint64_t owner) {
        size_t n = 0;
        for (auto& [e, en] : m_) n += en.targets.erase(owner);
        return n;
    }
    // After the plan's writes: Kiln's share and the base it saw; an entity with no raise and no share left is forgotten.
    void commit(uint32_t e, const Plan& p, const Reading& after) {
        Entry* en = find(e);
        if (!en) return;
        en->applied = p.bonus;
        en->last_base = after.base;
        en->base_known = true;
        if (en->targets.empty() && en->applied == 0) m_.erase(e);
    }
    void erase(uint32_t e) { m_.erase(e); }
    void clear() { m_.clear(); }
    size_t size() const { return m_.size(); }
    std::vector<uint32_t> entities() const {
        std::vector<uint32_t> v;
        v.reserve(m_.size());
        for (const auto& [e, en] : m_) v.push_back(e);
        return v;
    }

private:
    std::unordered_map<uint32_t, Entry> m_;
};

}  // namespace kc::maxhp
