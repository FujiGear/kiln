// SPDX-License-Identifier: MIT
// kiln.combat.hostility: the group tables, the immutable snapshot the attachments read, and each wrapped native's
// decision, over a Game the caller supplies (the game's own helpers in hostility.cpp; fakes in tests/hostility_test.cpp).
// Contract: native/core/abi/services/kiln_combat_hostility.h. Evidence: docs/re/admin-protect.md section 1.
//
// The natives' arguments (disassembly of S 0x188d10, 0x188de0, 0x183070, 0x182eb0, 0x1889b0): an argument is 0 when not
// connected, else a variable handle whose low 16 bits index the program's ImpactVariable layout (value at
// data + layout[i].offset). isEnemy / isFriend (a, b): a not connected = the program's own entity. filterFriends
// (out list?, friends-or-enemies byte, in list, enabled?): copies in to out, then removes the elements the leaf
// refuses. filterFaction (out list?, mask, in list, enabled?, mask override?): keeps elements whose faction bit is in
// the mask. hasFaction (mask, entity, mask override?): the entity's own Faction bit. Each answers error 0, value 1 (the
// filters) or the bool.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace kc::hostility {

constexpr uint32_t kMaxGroup = 4095;
constexpr uint32_t kMaxPlayer = 1023;  // the engine's reserved player range 1..1023 (EntityId.IsPlayer)
constexpr uint32_t kFactionPlayer = 7;
// The player side the leaves treat as one (Player 7, AutomatedPlayer 8, PlayerAlly 11) and Environment (0): never in
// the mask a hostile player joins (docs/re/admin-protect.md 1.1; the spec's "all but Environment and the player side").
constexpr uint16_t kNotEnemyOfPlayers = (1u << 0) | (1u << 7) | (1u << 8) | (1u << 11);
constexpr uint16_t kExpectedEnemyMask = static_cast<uint16_t>(0xFFFFu & ~kNotEnemyOfPlayers);  // 0xF67E

enum Native : uint32_t { IsEnemy = 0, IsFriend = 1, FilterFriends = 2, FilterFaction = 3, HasFaction = 4, NativeCount = 5 };

inline bool is_player(uint32_t e) { return e >= 1 && e <= kMaxPlayer; }
inline uint32_t pair_key(uint32_t a, uint32_t b) { return a < b ? (a << 12) | b : (b << 12) | a; }

// ------------------------------------------------------------------------------------------------- snapshot ----
// Immutable once published. owners[i].group[e] is owner i's group of player e (0 = none); pairs sorted.
struct OwnerSnap {
    uint64_t owner = 0;
    std::vector<uint16_t> group;  // kMaxPlayer + 1 entries
    std::vector<uint32_t> pairs;  // sorted pair_key()s
};

struct Snap {
    std::vector<OwnerSnap> owners;          // only owners with at least one pair and one grouped player
    std::array<uint8_t, kMaxPlayer + 1> armed{};  // player has a group in one of `owners`
    uint32_t pairs = 0, grouped = 0, owner_count = 0;
    bool any() const { return !owners.empty(); }
    bool is_armed(uint32_t p) const { return is_player(p) && armed[p] != 0; }
    bool hostile(uint32_t a, uint32_t b) const {
        if (!is_player(a) || !is_player(b) || a == b || !armed[a] || !armed[b]) return false;
        for (const auto& o : owners) {
            const uint32_t ga = o.group[a], gb = o.group[b];
            if (ga && gb && std::binary_search(o.pairs.begin(), o.pairs.end(), pair_key(ga, gb))) return true;
        }
        return false;
    }
};

// --------------------------------------------------------------------------------------------- snapshot store ----
// The published snapshot and the ones it replaced. The attachments read step_view() inside the step on the impact's
// thread and take no lock: the tick thread frees nothing while a step runs (reclaim is in Post). Any-thread readers
// (is_hostile, status: a mod's worker, a timer) use read(), which holds the lock reclaim() frees under.
class SnapStore {
public:
    SnapStore() : cur_(new Snap) {}
    ~SnapStore() {
        reclaim();
        delete cur_.load();
    }
    SnapStore(const SnapStore&) = delete;
    SnapStore& operator=(const SnapStore&) = delete;

    const Snap* step_view() const { return cur_.load(std::memory_order_acquire); }  // inside the step, or the tick thread
    template <class F>
    auto read(F f) const {  // any thread
        std::lock_guard lock(mu_);
        return f(*cur_.load(std::memory_order_acquire));
    }
    void publish(std::unique_ptr<Snap> s) {  // tick thread
        const Snap* old = cur_.exchange(s.release(), std::memory_order_acq_rel);
        if (old) retired_.push_back(old);
    }
    void reclaim() {  // tick thread, Post (no step runs)
        if (retired_.empty()) return;
        std::lock_guard lock(mu_);
        for (const Snap* s : retired_) delete s;
        retired_.clear();
    }
    size_t retired() const { return retired_.size(); }
    std::mutex& lock() const { return mu_; }  // also guards the service's attachment handles for status

private:
    std::atomic<const Snap*> cur_;
    std::vector<const Snap*> retired_;
    mutable std::mutex mu_;
};

// ------------------------------------------------------------------------------------------------- registry ----
// Tick-thread master copy. Every change is followed by publish() by the service.
class Registry {
public:
    enum Result { Ok = 0, BadArgument = 1 };

    Result set_group(uint64_t owner, uint32_t player, uint32_t group) {
        if (!is_player(player) || group > kMaxGroup) return BadArgument;
        auto& o = owners_[owner];
        if (group) o.groups[player] = static_cast<uint16_t>(group);
        else o.groups.erase(player);
        tidy(owner);
        return Ok;
    }
    Result set_hostile(uint64_t owner, uint32_t a, uint32_t b, bool on) {
        if (a < 1 || a > kMaxGroup || b < 1 || b > kMaxGroup) return BadArgument;
        auto& o = owners_[owner];
        if (on) o.pairs.insert(pair_key(a, b));
        else o.pairs.erase(pair_key(a, b));
        tidy(owner);
        return Ok;
    }
    uint32_t group_of(uint64_t owner, uint32_t player) const {
        const auto it = owners_.find(owner);
        if (it == owners_.end()) return 0;
        const auto g = it->second.groups.find(player);
        return g == it->second.groups.end() ? 0 : g->second;
    }
    bool has_pair(uint64_t owner, uint32_t a, uint32_t b) const {
        const auto it = owners_.find(owner);
        return it != owners_.end() && it->second.pairs.count(pair_key(a, b)) != 0;
    }
    // An owner unloading. Returns whether it had anything.
    bool clear_owner(uint64_t owner) { return owners_.erase(owner) != 0; }
    // A player left (or a new player has the entity): every owner forgets the entity.
    bool clear_player(uint32_t player) {
        bool any = false;
        for (auto it = owners_.begin(); it != owners_.end();) {
            any |= it->second.groups.erase(player) != 0;
            if (it->second.groups.empty() && it->second.pairs.empty()) it = owners_.erase(it);
            else ++it;
        }
        return any;
    }
    void clear_all() { owners_.clear(); }
    // The server world ends (a hosted game closes): its player entities mean nothing in the next world. Every owner's
    // groups go, its pairs (the mod's own declarations) stay. Returns whether any group went.
    bool clear_groups() {
        bool any = false;
        for (auto it = owners_.begin(); it != owners_.end();) {
            any |= !it->second.groups.empty();
            it->second.groups.clear();
            if (it->second.pairs.empty()) it = owners_.erase(it);
            else ++it;
        }
        return any;
    }

    std::unique_ptr<Snap> build() const {
        auto s = std::make_unique<Snap>();
        s->owner_count = static_cast<uint32_t>(owners_.size());
        for (const auto& [owner, o] : owners_) {
            s->pairs += static_cast<uint32_t>(o.pairs.size());
            s->grouped += static_cast<uint32_t>(o.groups.size());
            if (o.pairs.empty() || o.groups.empty()) continue;  // can make nobody hostile
            OwnerSnap os;
            os.owner = owner;
            os.group.assign(kMaxPlayer + 1, 0);
            for (const auto& [p, g] : o.groups) {
                os.group[p] = g;
                s->armed[p] = 1;
            }
            os.pairs.assign(o.pairs.begin(), o.pairs.end());  // std::set: sorted
            s->owners.push_back(std::move(os));
        }
        return s;
    }

private:
    struct Owner {
        std::map<uint32_t, uint16_t> groups;
        std::set<uint32_t> pairs;
    };
    void tidy(uint64_t owner) {
        auto it = owners_.find(owner);
        if (it != owners_.end() && it->second.groups.empty() && it->second.pairs.empty()) owners_.erase(it);
    }
    std::map<uint64_t, Owner> owners_;
};

// -------------------------------------------------------------------------------------------------- census ----
struct CensusRow {
    uint32_t native, program, site, calls, players, reserved;
};

class Census {
public:
    void start() {
        std::lock_guard lock(mu_);
        rows_.clear();
        on_.store(true, std::memory_order_release);
    }
    void stop() { on_.store(false, std::memory_order_release); }
    bool on() const { return on_.load(std::memory_order_relaxed); }
    void note(uint32_t native, uint32_t program, uint32_t site, bool player) {
        if (!on()) return;
        std::lock_guard lock(mu_);
        for (auto& r : rows_)
            if (r.native == native && r.program == program && r.site == site) {
                ++r.calls;
                r.players += player ? 1u : 0u;
                return;
            }
        if (rows_.size() < 512) rows_.push_back({native, program, site, 1, player ? 1u : 0u, 0});
    }
    std::vector<CensusRow> rows() const {
        std::lock_guard lock(mu_);
        return rows_;
    }

private:
    std::atomic<bool> on_{false};
    mutable std::mutex mu_;
    std::vector<CensusRow> rows_;
};

// ------------------------------------------------------------------------------------------------ variables ----
// The call's view of the instance's variables (KilnNativeCall's args / layout / data).
struct Vars {
    const uint32_t* args = nullptr;
    uint32_t argc = 0;
    const uint8_t* layout = nullptr;  // ImpactVariable[layout_count], 24 bytes each (kiln_abilities.h)
    uint64_t layout_count = 0;
    uint8_t* data = nullptr;
    uint64_t data_size = 0;
    // ImpactVariable.offsetInBytes (a u16 in the entry): since 0.2.0-dev.32.14 the build's own, captured from isEnemy's
    // argument read (sigdb combat/pvp.var_offset; the same pattern pins the 24-byte entry). -1: not captured, and no
    // variable is read (every native then runs as the game's).
    int64_t var_offset = -1;

    uint32_t arg(uint32_t i) const { return i < argc && args ? args[i] : 0; }
    bool connected(uint32_t i) const { return arg(i) != 0; }
    // The variable behind argument i, with at least `size` bytes inside the instance's data; null when not connected
    // or out of bounds.
    uint8_t* var(uint32_t i, uint32_t size) const {
        const uint32_t h = arg(i);
        if (!h || !layout || !data || var_offset < 0 || var_offset > 24 - 2) return nullptr;
        const uint32_t idx = h & 0xFFFFu;  // the interpreter's own index (movzx of the low word)
        if (idx >= layout_count) return nullptr;
        uint16_t off;
        std::memcpy(&off, layout + static_cast<size_t>(idx) * 24 + static_cast<size_t>(var_offset), 2);
        if (static_cast<uint64_t>(off) + size > data_size) return nullptr;
        return data + off;
    }
    template <typename T>
    bool read(uint32_t i, T* out) const {
        const uint8_t* p = var(i, sizeof(T));
        if (!p) return false;
        std::memcpy(out, p, sizeof(T));
        return true;
    }
};

// A decision: `decided` = the native is answered here (error/value), else the game's native runs as it is.
struct Answer {
    bool decided = false;
    uint8_t error = 0;
    uint8_t value = 0;
    bool hit = false;  // the answer differs from the game's for a hostile pair (Status.HitsMade)
};
inline Answer pass() { return {}; }
inline Answer answer(uint8_t value, bool hit) { return {true, 0, value, hit}; }

// The player an entity stands for: itself, or its ImpactHierarchy root. 0 = none.
template <class Game>
uint32_t player_of(Game& g, uint32_t e) {
    if (!e) return 0;
    if (is_player(e)) return e;
    const uint32_t r = g.root(e);
    return is_player(r) ? r : 0;
}

// isEnemy (value 1 for a hostile pair) and isFriend (value 0 for it).
template <class Game>
Answer decide_pair(const Snap& s, const Vars& v, Game& g, Native native, Census* census) {
    uint32_t a = 0, b = 0;
    if (!v.connected(1) || !v.read(1, &b)) return pass();  // the game's own path (it needs b)
    if (v.connected(0)) {
        if (!v.read(0, &a)) return pass();
    } else {
        a = g.self();
    }
    const uint32_t pa = player_of(g, a);
    if (!s.is_armed(pa)) return pass();
    const uint32_t pb = player_of(g, b);
    if (census) census->note(native, g.program(), g.site(), pb != 0);
    if (!s.hostile(pa, pb)) return pass();
    return answer(native == IsEnemy ? 1 : 0, true);
}

// Is any element of the list a hostile player for `pa`? (read-only pre-scan: the game's own native runs otherwise)
template <class Game>
bool list_has_hostile(const Snap& s, Game& g, uint64_t list, uint32_t self, uint32_t pa, bool* any_player) {
    const uint32_t n = g.list_count(list);
    bool found = false;
    for (uint32_t i = 0; i < n && i < 4096; ++i) {
        const uint32_t pe = player_of(g, g.list_element(list, i, self));
        if (pe) *any_player = true;
        if (s.hostile(pa, pe)) found = true;
    }
    return found;
}

// filterFriends: the game's loop with one change, a hostile player is "not a friend" and "an enemy".
template <class Game>
Answer decide_filter_friends(const Snap& s, const Vars& v, Game& g, Census* census) {
    uint8_t enemies = 0;
    uint64_t in = 0;
    if (!v.read(1, &enemies) || !v.read(2, &in)) return pass();
    const uint32_t self = g.self();
    const uint32_t pa = player_of(g, self);
    if (!s.is_armed(pa)) return pass();
    bool any_player = false;
    const bool found = list_has_hostile(s, g, in, self, pa, &any_player);
    if (census) census->note(FilterFriends, g.program(), g.site(), any_player);
    if (!found) return pass();
    // From here on exactly what the native does (S 0x183122..0x183207), with the hostile pair answered.
    if (v.connected(0)) {
        uint8_t* out = v.var(0, 8);
        if (!out) return pass();
        std::memcpy(out, &in, 8);
    }
    if (v.connected(3)) {
        uint8_t enabled = 0;
        if (!v.read(3, &enabled)) return pass();
        if (!enabled) return answer(1, false);
    }
    const uint8_t fs = g.faction(self);
    bool hit = false;
    for (uint32_t i = 0; i < g.list_count(in);) {
        const uint32_t e = g.list_element(in, i, self);
        bool keep;
        if (s.hostile(pa, player_of(g, e))) {
            keep = enemies != 0;
            hit = true;
        } else {
            const uint8_t fe = g.faction(e);
            keep = enemies ? g.is_enemy_faction(fs, fe) : g.is_friend_faction(fs, fe);
        }
        if (keep) ++i;
        else g.list_remove(in, i);
    }
    return answer(1, hit);
}

// filterFaction: a hostile player is kept when the mask holds a faction the game makes an enemy of players.
template <class Game>
Answer decide_filter_faction(const Snap& s, const Vars& v, Game& g, uint16_t enemy_mask, Census* census) {
    uint16_t mask = 0;
    uint64_t in = 0;
    if (!v.read(1, &mask) || !v.read(2, &in)) return pass();
    if (v.connected(4) && !v.read(4, &mask)) return pass();
    const uint32_t self = g.self();
    const uint32_t pa = player_of(g, self);
    if (!s.is_armed(pa)) return pass();
    bool any_player = false;
    const bool found = (mask & enemy_mask) && list_has_hostile(s, g, in, self, pa, &any_player);
    if (census) census->note(FilterFaction, g.program(), g.site(), any_player);
    if (!found) return pass();
    // the native's loop (S 0x182f88..0x183036) with the hostile pair kept
    if (v.connected(0)) {
        uint8_t* out = v.var(0, 8);
        if (!out) return pass();
        std::memcpy(out, &in, 8);
    }
    if (v.connected(3)) {
        uint8_t enabled = 0;
        if (!v.read(3, &enabled)) return pass();
        if (!enabled) return answer(1, false);
    }
    bool hit = false;
    for (uint32_t i = 0; i < g.list_count(in);) {
        const uint32_t e = g.list_element(in, i, self);
        bool keep = s.hostile(pa, player_of(g, e));
        if (keep) hit |= !((mask >> (g.faction(e) & 15)) & 1);
        else keep = (mask >> (g.faction(e) & 15)) & 1;
        if (keep) ++i;
        else g.list_remove(in, i);
    }
    return answer(1, hit);
}

// hasFaction: true for a hostile player when the mask holds a faction the game makes an enemy of players.
template <class Game>
Answer decide_has_faction(const Snap& s, const Vars& v, Game& g, uint16_t enemy_mask, Census* census) {
    uint16_t mask = 0;
    uint32_t e = 0;
    if (!v.read(0, &mask) || !v.read(1, &e)) return pass();
    if (v.connected(2) && !v.read(2, &mask)) return pass();
    if (!(mask & enemy_mask)) return pass();
    const uint32_t pa = player_of(g, g.self());
    if (!s.is_armed(pa)) return pass();
    const uint32_t pe = player_of(g, e);
    if (census) census->note(HasFaction, g.program(), g.site(), pe != 0);
    if (!s.hostile(pa, pe)) return pass();
    return answer(1, true);
}

// The enemy mask of the player faction from the game's own leaf (Environment left out, as for masks).
template <class Leaf>
uint16_t enemy_mask_from(Leaf is_enemy_faction) {
    uint16_t m = 0;
    for (uint32_t f = 1; f < 16; ++f)
        if (is_enemy_faction(static_cast<uint8_t>(kFactionPlayer), static_cast<uint8_t>(f))) m |= static_cast<uint16_t>(1u << f);
    return m;
}

}  // namespace kc::hostility
