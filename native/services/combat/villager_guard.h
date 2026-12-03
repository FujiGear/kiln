// SPDX-License-Identifier: MIT
// kiln.combat's villager guard (since 0.2.0-dev.31.33; docs/re/villager-combat.md §4.3-§4.4, docs/kiln/services/
// villager-combat.md): the rules applyHitToEntity's hook applies to the hits of villagers with a combat body, and their
// records. Pure: host-tested by tests/guard_test.cpp, no game.
//
// A villager is an entity with the game's DynamicActiveNpcState; one with a combat body has Health too (no vanilla villager
// has). The game deletes such a villager once he dies (lab 2), so:
//   - a lethal hit on him leaves him at 1 health (Clamp) and he goes Downed: no hit lands on him while downed;
//   - while he is a civilian (no record, the default from his first step), or fights but is not targetable, no hit lands
//     on him at all (DropOnVillager);
//   - his own hits never land on a player (entity 1..1023) or on anything of the players' side (factions Player,
//     AutomatedPlayer, PlayerAlly: players, their summons and allies, the other villagers), and none at all while he is
//     downed (DropByVillager);
//   - no hit lands on him either while kiln.decisions' death guard (the backstop at the death boundary) does not hold:
//     a game write of his health just before the death program (enemy_scaling, #37, re-scales it right before death,
//     #38) is caught by nothing else, so he only fights while it holds (DropOnVillager; set_mode refuses Fighting);
//   - heals always land.
// Kiln never makes him fight by itself: the record is the owning mod's order (VillagerCombat, through set_mode).
#pragma once
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "factions.h"

namespace kc::vguard {

constexpr uint8_t kCivilian = 0, kFighting = 1, kDowned = 2;  // KILN_VILLAGER_*
constexpr uint32_t kTargetable = 1u;                            // KILN_VILLAGER_TARGETABLE
// keen::FactionType of the players' side: since 0.2.0-dev.32.14 the build's numbers by name (factions.h
// game_factions()). On a build without one of the names the guard is off (combat.cpp) and this matches nothing.
inline bool player_side(uint8_t f) { return game_factions().player_side(f); }
inline bool player_id(uint32_t e) { return e >= 1 && e <= 1023; }

// What the hook knows about one entity hit.
struct Facts {
    bool target_villager = false;    // the target is a villager with a combat body (DynamicActiveNpcState and Health)
    bool attacker_villager = false;  // the hit's root source is one (not the target itself)
    uint32_t target = 0;             // the target's entity id
    bool target_faction_known = false;
    uint8_t target_faction = 0;      // the target's Faction component
    int32_t health = 0;              // the target's current health (a villager target)
    int32_t change = 0;              // the hit's health change: < 0 damage, > 0 a heal
    uint8_t mode = kCivilian;        // the target's record (civilian without one)
    uint32_t flags = 0;
    uint8_t attacker_mode = kCivilian;  // the attacker's record (an attacker that is a villager with a combat body)
    bool backstop = true;               // kiln.decisions' death guard holds (backstop_live)
};

enum class Verdict : uint8_t { Pass, DropByVillager, DropOnVillager, Clamp };

// The rule for one hit. Clamp: *clamped is the change that leaves him at 1 health (0 when he has 1 or less).
inline Verdict decide(const Facts& f, int32_t* clamped) {
    if (f.attacker_villager && f.change <= 0 &&
        (f.attacker_mode == kDowned || player_id(f.target) || (f.target_faction_known && player_side(f.target_faction))))
        return Verdict::DropByVillager;
    if (!f.target_villager || f.change > 0) return Verdict::Pass;
    if (!f.backstop || f.mode != kFighting || !(f.flags & kTargetable)) return Verdict::DropOnVillager;
    if (f.change < 0 && static_cast<int64_t>(f.health) + f.change < 1) {
        *clamped = f.health > 1 ? -(f.health - 1) : 0;
        return Verdict::Clamp;
    }
    return Verdict::Pass;
}

// A lethal hit the guard turned into a downing: read by the managed layer in Pre (KilnVillagerDowned).
struct Downed {
    uint32_t entity = 0, attacker = 0;
    int32_t health_before = 0, damage = 0, health_after = 0;
    uint64_t step = 0;
};

// The records (villager -> mode, flags) and the downings since the last read. The tick thread writes the records; the
// hook (a worker) reads them and records downings. A mutex: hits on villagers are few, and nothing waits under it.
class Table {
public:
    static constexpr size_t kMaxRecords = 4096, kMaxDowned = 1024;

    // false: too many records (a civilian needs none)
    bool set(uint32_t e, uint8_t mode, uint32_t flags) {
        std::lock_guard l(mu_);
        if (mode == kCivilian && !flags) return m_.erase(e), true;
        if (!m_.count(e) && m_.size() >= kMaxRecords) return false;
        m_[e] = {mode, flags};
        return true;
    }
    uint8_t mode(uint32_t e, uint32_t* flags) const {
        std::lock_guard l(mu_);
        auto it = m_.find(e);
        if (flags) *flags = it == m_.end() ? 0 : it->second.second;
        return it == m_.end() ? kCivilian : it->second.first;
    }
    // the hook's downing: the record becomes Downed (no hit lands any more), the downing is kept for the next read
    void downed(const Downed& d) {
        std::lock_guard l(mu_);
        auto& r = m_[d.entity];
        r.first = kDowned;
        if (downed_.size() < kMaxDowned) downed_.push_back(d);
        else ++lost_;
    }
    size_t read(Downed* out, size_t cap) {
        std::lock_guard l(mu_);
        const size_t n = std::min(cap, downed_.size());
        for (size_t i = 0; i < n; ++i) out[i] = downed_[i];
        downed_.erase(downed_.begin(), downed_.begin() + static_cast<long>(n));
        return n;
    }
    std::vector<uint32_t> entities() const {
        std::lock_guard l(mu_);
        std::vector<uint32_t> out;
        out.reserve(m_.size());
        for (const auto& [e, r] : m_) out.push_back(e);
        return out;
    }
    size_t size() const {
        std::lock_guard l(mu_);
        return m_.size();
    }
    uint64_t lost() const {
        std::lock_guard l(mu_);
        return lost_;
    }
    void clear() {
        std::lock_guard l(mu_);
        m_.clear();
        downed_.clear();
    }

private:
    mutable std::mutex mu_;
    std::unordered_map<uint32_t, std::pair<uint8_t, uint32_t>> m_;
    std::vector<Downed> downed_;
    uint64_t lost_ = 0;
};

// The floor of the Pre after the hooks (and the death boundary's backstop): what health a villager with a combat body is
// put back to when he has less than 1. 0: nothing to write (he has 1 or more, or his maximum is not positive).
inline int32_t floor_of(int32_t current, int32_t max) { return current < 1 && max >= 1 ? 1 : 0; }

// set_health's floor for him: never below 1 (a 0 would be the game's death of him in the next step).
inline int32_t set_floor(int32_t want, int32_t max) { return want < 1 && max >= 1 ? 1 : want; }

// The villagers the Pre floor looks at: the records, the deaths the backstop skipped and every villager with a body the
// scan found (a civilian too: a game write of his health that is no hit, such as a burn's attribute change, is caught
// there before the next death program), each once.
inline std::vector<uint32_t> floor_targets(std::vector<uint32_t> records, const std::vector<uint32_t>& skipped,
                                           const std::vector<uint32_t>& bodies) {
    records.insert(records.end(), skipped.begin(), skipped.end());
    records.insert(records.end(), bodies.begin(), bodies.end());
    std::sort(records.begin(), records.end());
    records.erase(std::unique(records.begin(), records.end()), records.end());
    return records;
}

// kiln.decisions' death guard holds for the villagers: set_death_guard took Kiln's (a list since dev.32's integration:
// dev.32's pets set theirs beside it), decisions.native_guards is available (not lowered by a fault or a refused hook) and events.death
// is not unavailable (pending: the hook goes in at the next safe Pre). States are KILN_CAP_*'s.
constexpr uint32_t kCapUnavailable = 0, kCapAvailable = 1, kCapPending = 2;
inline bool backstop_live(bool set, bool guards_found, uint32_t guards, bool death_found, uint32_t death) {
    return set && guards_found && guards == kCapAvailable && (!death_found || death != kCapUnavailable);
}

// set_mode's rule: a villager fights (hits land on him) only while the backstop holds; any other mode always.
inline bool may_set(uint8_t mode, bool backstop) { return mode != kFighting || backstop; }

}  // namespace kc::vguard
