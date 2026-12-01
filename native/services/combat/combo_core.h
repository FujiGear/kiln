// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.speed's combo read: the game's own sequence data, read-only)
// kiln.combat.speed's read of the game's own combo speed (since 0.2.0-dev.32.9, kiln#172): how much a player's skills
// shorten a weapon's light-attack combo, from the weapon's own data. Portable (no Windows headers), so
// tests/speed_test.cpp runs the same code on synthetic bytes and, with KILN_COMBO_DIR, on the real resources.
//
// The game has no attack speed factor for its speed skills (Heavy Hitter, Swift Blades; docs/re/action-speed.md, "Skill
// speed nodes and the greatsword gap"): a weapon's light attack is a chain of sequences, each handing over to the next at a
// SetActionOportunity's followUpTime, and a skill node gives its own, earlier opportunity (requiredSkill). The game takes
// the first opportunity registered for the input (the event switch, S27 0x77ED9: override 0 -> the first free follow-up
// slot; the input takes the first slot of its trigger), so of two the one listed first wins. This file follows the chain
// with the attack input held (every registered opportunity of the trigger is taken at once, so a later override of that
// trigger finds it triggered and is skipped; events after the hand-over never run) for a player's unlocked nodes, and
// gives the default chain's time per attack over the player's: the combo's speed factor as the game plays it.
//
// Layouts (offsets, sizes, the event type's hash, the trigger's number) come from kiln.types at run time; zero layouts
// are refused.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace kc::combo {

struct Guid {
    uint8_t b[16] = {};
    bool empty() const {
        for (uint8_t x : b)
            if (x) return false;
        return true;
    }
    bool operator==(const Guid& o) const { return std::memcmp(b, o.b, 16) == 0; }
};

inline uint32_t fnv1a(const uint8_t* p, size_t n) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x01000193u;
    return h;
}
// A skill node's id: FNV-1a-32 of its GUID bytes (0: no node).
inline uint32_t node_id(const Guid& g) { return g.empty() ? 0 : fnv1a(g.b, 16); }

// keen::ItemInfo.sequences (BlobArray<keen::ItemSequence>) and the ItemSequence fields
struct ItemLayout {
    uint32_t sequences = 0, elem = 0;                     // field offset in ItemInfo, ItemSequence size
    uint32_t sequence = 0, trigger = 0, requirements = 0; // ItemSequence.sequence (GUID), .triggeredBy (u16), .requirements (u16)
    uint32_t required = 0, forbidden = 0;                 // .requiredSkill, .forbiddenSkill (GUIDs)
};

// keen::actor::ActorSequenceResource.subSequences[0].events and the SetActionOportunity fields
struct SeqLayout {
    uint32_t subs = 0, sub_elem = 0, events = 0;   // ActorSequenceResource.subSequences, its element size, .events in it
    uint32_t event_type = 0;                       // the type hash of keen::actor::SetActionOportunity
    uint32_t time = 0, trigger = 0, required = 0, forbidden = 0, follow_time = 0, override_ = 0, follow_up = 0;
    uint32_t event_size = 0;                       // its size (the variant's value must hold it)
};

struct Opportunity {
    int64_t time = 0;          // when the event runs (sequence ns)
    uint16_t trigger = 0;
    uint32_t required = 0, forbidden = 0;  // node ids (0: none)
    int64_t follow_time = 0;   // the hand-over (sequence ns)
    bool override_ = false;
    Guid follow_up;            // the next sequence (empty: none, e.g. an evade window)
};

namespace detail {
template <class T>
inline bool rd(const uint8_t* d, size_t n, size_t off, T* out) {
    if (off > n || n - off < sizeof(T)) return false;
    std::memcpy(out, d + off, sizeof(T));
    return true;
}
inline bool guid(const uint8_t* d, size_t n, size_t off, Guid* g) {
    if (off > n || n - off < 16) return false;
    std::memcpy(g->b, d + off, 16);
    return true;
}
// a BlobArray at `field`: {s32 offset from the field, u32 count}
inline bool blob(const uint8_t* d, size_t n, size_t field, uint32_t elem, size_t* start, uint32_t* count) {
    int32_t rel = 0;
    uint32_t c = 0;
    if (!rd(d, n, field, &rel) || !rd(d, n, field + 4, &c)) return false;
    if (!c) return *start = 0, *count = 0, true;
    const int64_t at = static_cast<int64_t>(field) + rel;
    if (at < 0 || static_cast<uint64_t>(at) > n || !elem || c > (n - static_cast<size_t>(at)) / elem) return false;
    return *start = static_cast<size_t>(at), *count = c, true;
}
}  // namespace detail

// The item's light-attack opener: its first sequence triggered by `primary` with no requirements and no skill gate.
inline bool opener(const uint8_t* d, size_t n, const ItemLayout& L, uint16_t primary, Guid* out) {
    if (!L.elem || L.sequence + 16 > L.elem || L.trigger + 2 > L.elem || L.requirements + 2 > L.elem || L.required + 16 > L.elem ||
        L.forbidden + 16 > L.elem)
        return false;
    size_t at = 0;
    uint32_t count = 0;
    if (!detail::blob(d, n, L.sequences, L.elem, &at, &count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t e = at + static_cast<size_t>(i) * L.elem;
        uint16_t trig = 0, req = 0;
        Guid seq, rs, fs;
        if (!detail::rd(d, n, e + L.trigger, &trig) || !detail::rd(d, n, e + L.requirements, &req) ||
            !detail::guid(d, n, e + L.sequence, &seq) || !detail::guid(d, n, e + L.required, &rs) || !detail::guid(d, n, e + L.forbidden, &fs))
            return false;
        if (trig == primary && req == 0 && rs.empty() && fs.empty() && !seq.empty()) return *out = seq, true;
    }
    return false;
}

// The SetActionOportunity events of a sequence's first sub-sequence, in list order. false: a shape this does not know.
inline bool opportunities(const uint8_t* d, size_t n, const SeqLayout& L, std::vector<Opportunity>* out) {
    out->clear();
    if (!L.sub_elem || !L.event_type || !L.event_size || L.events + 8 > L.sub_elem || L.follow_up + 16 > L.event_size ||
        L.required + 16 > L.event_size || L.forbidden + 16 > L.event_size || L.follow_time + 8 > L.event_size ||
        L.time + 8 > L.event_size || L.trigger + 2 > L.event_size || L.override_ + 1 > L.event_size)
        return false;
    size_t subs = 0, events = 0;
    uint32_t nsub = 0, nev = 0;
    if (!detail::blob(d, n, L.subs, L.sub_elem, &subs, &nsub) || !nsub) return false;
    if (!detail::blob(d, n, subs + L.events, 12, &events, &nev)) return false;
    for (uint32_t i = 0; i < nev; ++i) {
        // a BlobVariant: {u32 type hash, s32 offset from the offset field, u32 size}
        const size_t v = events + static_cast<size_t>(i) * 12;
        uint32_t hash = 0, size = 0;
        int32_t rel = 0;
        if (!detail::rd(d, n, v, &hash) || !detail::rd(d, n, v + 4, &rel) || !detail::rd(d, n, v + 8, &size)) return false;
        if (hash != L.event_type) continue;
        const int64_t at = static_cast<int64_t>(v + 4) + rel;
        if (at < 0 || static_cast<uint64_t>(at) > n || n - static_cast<size_t>(at) < L.event_size || size < L.event_size) return false;
        const size_t e = static_cast<size_t>(at);
        Opportunity o;
        uint8_t ov = 0;
        Guid rs, fs;
        detail::rd(d, n, e + L.time, &o.time);
        detail::rd(d, n, e + L.trigger, &o.trigger);
        detail::guid(d, n, e + L.required, &rs);
        detail::guid(d, n, e + L.forbidden, &fs);
        detail::rd(d, n, e + L.follow_time, &o.follow_time);
        detail::rd(d, n, e + L.override_, &ov);
        detail::guid(d, n, e + L.follow_up, &o.follow_up);
        o.required = node_id(rs), o.forbidden = node_id(fs), o.override_ = ov != 0;
        out->push_back(o);
    }
    return true;
}

using Unlocked = std::function<bool(uint32_t node)>;

// The opportunity the held input takes in one link (null: none, or one without a follow-up).
inline const Opportunity* choose(const std::vector<Opportunity>& ops, uint16_t trigger, const Unlocked& unlocked) {
    // events in time order, list order at equal times (the game's lists are sorted by time)
    std::vector<const Opportunity*> order;
    for (const auto& o : ops) order.push_back(&o);
    std::stable_sort(order.begin(), order.end(), [](const Opportunity* a, const Opportunity* b) { return a->time < b->time; });
    const Opportunity* chosen = nullptr;
    for (const Opportunity* o : order) {
        if (chosen && o->time >= chosen->follow_time) break;  // handed over before this event runs
        if (o->trigger != trigger) continue;
        if (o->required && !unlocked(o->required)) continue;
        if (o->forbidden && unlocked(o->forbidden)) continue;
        if (!chosen) chosen = o;  // the first registered slot of the trigger; it is triggered at once (input held), so a
                                  // later override of the trigger is skipped
    }
    return chosen && !chosen->follow_up.empty() ? chosen : nullptr;
}

struct Chain {
    uint32_t links = 0;
    int64_t total_ns = 0;
    std::vector<uint32_t> skills;  // nodes whose opportunity was taken (requiredSkill of a chosen one)
};

// Follows the chain from `start` until a sequence repeats (the combo's cycle), at most `max_links`. `events_of` gives a
// sequence's opportunities (false: not found or unreadable: the chain ends there).
inline Chain follow(const Guid& start, uint16_t trigger, const Unlocked& unlocked,
                    const std::function<bool(const Guid&, std::vector<Opportunity>*)>& events_of, uint32_t max_links = 8) {
    Chain c;
    std::vector<Guid> seen;
    Guid at = start;
    std::vector<Opportunity> ops;
    while (c.links < max_links && !at.empty()) {
        for (const Guid& s : seen)
            if (s == at) return c;
        seen.push_back(at);
        if (!events_of(at, &ops)) break;
        const Opportunity* o = choose(ops, trigger, unlocked);
        if (!o) break;
        ++c.links;
        c.total_ns += o->follow_time;
        if (o->required) c.skills.push_back(o->required);
        at = o->follow_up;
    }
    return c;
}

// The speed factor of the player's chain against the default one (no node unlocked): the default time per attack over
// the player's. 1 when no skill changes it; 0 when there is no chain.
inline double factor(const Chain& def, const Chain& player) {
    if (!def.links || !player.links || def.total_ns <= 0 || player.total_ns <= 0) return 0.0;
    return (static_cast<double>(def.total_ns) / def.links) / (static_cast<double>(player.total_ns) / player.links);
}

}  // namespace kc::combo
