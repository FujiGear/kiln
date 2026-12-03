// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.speed's melee contact sampler: hooks for behaviour, D7)
// kiln.combat.speed's melee contact sampler bound to the game's sites (header-only, so tests/sampler_test.cpp runs the
// same hook bodies over fakes on the host). action_speed.cpp installs the links and supplies the native calls through
// SEnv (SEH-guarded there). Sites and evidence: docs/re/action-speed.md (sites 11-18); layouts: sigdb combat-speed.json.
//
// Per step of the server world, for every player whose effective melee rate is above kAbove (2.0, MeleeSamplingAbove):
//  01/02 the sequence clock (speed_core.h's seq_clock) records the step's sequence interval [lo, hi] of the player's
//        classified action with its sequence and sub-sequence ids (record_step);
//  11    at the end of the player's row in server_update_animation_graph_slots_2, both hand slots are converted to world
//        space with the game's SlotToWorld (12) and kept in a pose history keyed by hi (hand_slots);
//  13/14 before sequence_event_collider creates or moves an impact's collider, the impact's window (its event's start
//        and duration) is intersected with the part of the swing not sampled yet; at up to kMaxSamples times in it the
//        collider's pose is the hand's pose at that time composed with the collider's offset from the hand, and each
//        box shape of the event is cast there with the game's CastShape (15) as an overlap (both endpoints equal);
//  16    while that cast runs on this thread, its contact writer is pointed at a thread-local list of kMaxContacts
//        records (no grow callback: no allocation), so the stock collision event list is never touched;
//  17    in the impact's preparation, after the game rebuilt the impact's contact stream, the kept contacts are appended
//        (distinct pairs only, also reversed, within the stream's capacity, never grown) before filtering and damage.
// The game's collider order (static, registration order): sequence_event_collider runs before the slots program and the
// slot attachments in a step, so a collider's current pose is the hand pose of the previous step. A history whose last
// pose is not from the previous step is out of step and that collider is not sampled.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>
#include <type_traits>

#include "sampler_core.h"
#include "speed_core.h"

namespace kc::sampler {

constexpr float kAbove = kc::speed::kSamplingAbove;  // Kiln.ActionSpeed.MeleeSamplingAbove (2.0)
constexpr int64_t kSpacingNs = 20'000'000;   // one sample per 20 ms of sequence time (a 41 ms tick at 1x: twice as dense)
constexpr uint32_t kBoxSize = 0x60;          // the box shape's data
constexpr uint32_t kMaxShapes = 4;           // box shapes cast per collider and sample
constexpr uint32_t kStepBudget = 64;         // casts per world step, every collider together
constexpr uint32_t kMaxStream = 1024;        // contact stream entries read for the dedupe
constexpr double kFixed = 4294967296.0;      // keen::WorldPosition: signed 32.32 fixed point metres
constexpr double kMaxArm = 4.0;              // metres: a collider further from its hand is not held by it
constexpr int64_t kMaxWindow = INT64_C(10'000'000'000);  // a window longer than 10 s is not a melee swing

// ---- the game's layout, as sigdb resolved it (fixed values the captures must equal; checked at install) ----
struct SLayout {
    int64_t hand_buffer = 0x48, hand_origin = 0x8, hand_slots = 0x20, hand_stride = 0x30, hand_end = 0x6C0;
    int64_t col_event = -0x30;                         // rbp-relative: the SequenceEventCollider component
    int64_t event_colliders = 0x19C, event_start = 0, event_duration = 8, event_slot = 0x91;
    int64_t cast_list = 0x5D8, cast_physics = 0x1A0;
    uint32_t box_type = 0x88154C34u;
    int64_t impact_entity = -0x69, impact_flags = 0x1F3, impact_done = 0x1F4, impact_stream = 0xC0;
    int64_t seq_id = 0, seq_sub = 0x170, seq_time = 0x180;  // ActionSequence (reflection)
    // keen::AttachmentSlot HandR and HandL: since 0.2.0-dev.32.14 the build's numbers by name (action_speed.cpp on_ready;
    // a slot index into the hand slots, below hand_end / hand_stride and the mask's 64 bits). -1: no hand is read.
    int64_t hand_r = -1, hand_l = -1;
};

// The sigdb values a build must have (sigdb/symbols/*.d/combat-speed.json), by name: layout() refuses anything else.
struct SigValues {
    int64_t hand_buffer, hand_origin, hand_slots, hand_stride, hand_end, col_event, col_collider, event_colliders,
        event_duration_entry, event_slot, cast_list, cast_physics, cast_box, impact_entity, impact_flags, impact_done,
        impact_stream;
};
inline int64_t sdisp8(int64_t v) { return v >= 0x80 ? v - 0x100 : v; }
// The layout from the resolved values, or nothing (with the first bad name) when one is not the reviewed value.
inline std::optional<SLayout> layout_of(const SigValues& v, const char** bad) {
    struct Want { int64_t got, want; const char* name; };
    const Want w[] = {{v.hand_buffer, 0x48, "speed/hand.buffer"}, {v.hand_origin, 8, "speed/hand.origin"},
                      {v.hand_slots, 0x20, "speed/hand.slots"}, {v.hand_stride, 0x30, "speed/hand.stride"},
                      {v.hand_end, 0x6C0, "speed/hand.end"}, {v.col_event, 0xD0, "speed/col.event"},
                      {v.col_collider, 0xD8, "speed/col.collider"}, {v.event_colliders, 0x19C, "speed/event.colliders"},
                      {v.event_duration_entry, 0x0C, "speed/event.duration_entry"}, {v.event_slot, 0x91, "speed/event.slot"},
                      {v.cast_list, 0x5D8, "speed/cast.list"}, {v.cast_physics, 0x1A0, "speed/cast.physics"},
                      {v.cast_box, 0x88154C34, "speed/cast.box"}, {v.impact_entity, 0x97, "speed/impact.entity"},
                      {v.impact_flags, 0x1F3, "speed/impact.flags"}, {v.impact_done, 0x1F4, "speed/impact.done"},
                      {v.impact_stream, 0xC0, "speed/impact.stream"}};
    for (const Want& x : w)
        if (x.got != x.want) return *bad = x.name, std::nullopt;
    SLayout L;
    L.hand_buffer = v.hand_buffer, L.hand_origin = v.hand_origin, L.hand_slots = v.hand_slots;
    L.hand_stride = v.hand_stride, L.hand_end = v.hand_end, L.col_event = sdisp8(v.col_event);
    L.event_colliders = v.event_colliders, L.event_duration = v.event_duration_entry - 4, L.event_slot = v.event_slot;
    L.cast_list = v.cast_list, L.cast_physics = v.cast_physics, L.box_type = static_cast<uint32_t>(v.cast_box);
    L.impact_entity = sdisp8(v.impact_entity), L.impact_flags = v.impact_flags, L.impact_done = v.impact_done;
    L.impact_stream = v.impact_stream;
    return L;
}

// kiln/config/combat.json: {"meleeSampling": false} switches the sampler off (a server admin's kill switch). Returns the
// value when the file says it, nothing otherwise (no file, another shape, a typo: the default, on).
inline std::optional<bool> melee_sampling_setting(std::string_view text) {
    // a tiny reader for one boolean key: whitespace-tolerant, no comments, the first "meleeSampling" key wins
    const std::string_view key = "\"meleeSampling\"";
    const size_t k = text.find(key);
    if (k == std::string_view::npos) return std::nullopt;
    size_t i = k + key.size();
    auto ws = [&] { while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) ++i; };
    ws();
    if (i >= text.size() || text[i] != ':') return std::nullopt;
    ++i, ws();
    if (text.substr(i, 4) == "true") return true;
    if (text.substr(i, 5) == "false") return false;
    return std::nullopt;
}

// ---- what the hooks call (action_speed.cpp: SEH-guarded native calls and reads; the tests: fakes) ----
// Kiln's view of keen::WorldTransform (position 3 x sint64 32.32, orientation, scale); since 0.2.0-dev.32.14 checked
// against the build's reflection at on_ready (action_speed.cpp): a build where it differs turns the sampler off.
struct WorldXform {
    int64_t pos[3];
    float rot[4];
    float scale[3];
    float pad;
};
struct ShapeRef {               // the shape cast's 5th argument: the shape's data and its size
    const void* data;
    uint64_t size;
};
struct CastPose {               // a pose as the shape cast reads it: position and scale (x), then the rotation
    float pos[3];
    float scale;
    float rot[4];
};
struct CastPair {               // the 6th argument: End, then Start (equal: an overlap at that pose)
    CastPose end, start;
};
static_assert(sizeof(CastPair) == 0x40);
struct NativeList {             // the collision event list: records, count, capacity, grow callback
    void* data;
    uint64_t count;
    uint64_t capacity;
    void* grow;
};
static_assert(sizeof(NativeList) == 0x20);

struct SEnv {
    const kc::speed::RateTable* rates = nullptr;
    kc::speed::Mark mark{};
    uint32_t now_ms = 0;
    bool (*read)(uintptr_t at, void* out, size_t n) = nullptr;
    bool (*write)(uintptr_t at, const void* in, size_t n) = nullptr;
    uint32_t (*entity_of)(uintptr_t accessor) = nullptr;                                   // world/CurrentEntityId
    bool (*slot_to_world)(WorldXform* out, const void* slot, const void* origin) = nullptr; // speed/SlotToWorld
    bool (*cast)(uintptr_t system, uint32_t impact, uint32_t source, uint32_t type, const ShapeRef* shape,
                 const CastPair* poses) = nullptr;                                          // speed/CastShape
    bool (*jolt)() = nullptr;                                                               // speed/CollisionBackend
};

template <class T>
inline bool rd(const SEnv& e, uintptr_t at, T* out) {
    return at >= 0x10000 && e.read(at, out, sizeof(T));
}

inline Pose pose_of(const WorldXform& w) {
    Pose p;
    for (int i = 0; i < 3; ++i) p.pos[i] = static_cast<double>(w.pos[i]) / kFixed, p.scale[i] = w.scale[i];
    std::memcpy(p.rot, w.rot, sizeof p.rot);
    return p;
}
inline Pose pose_of(const CastPose& c) {
    Pose p;
    for (int i = 0; i < 3; ++i) p.pos[i] = c.pos[i], p.scale[i] = c.scale;
    std::memcpy(p.rot, c.rot, sizeof p.rot);
    return p;
}
// A pose the physics may be asked about: finite, inside the world's range, a unit rotation, a positive scale.
inline bool castable(const CastPose& c) {
    double n = 0;
    for (float q : c.rot) n += static_cast<double>(q) * q;
    if (!std::isfinite(c.scale) || !(c.scale > 0.0f) || !(std::fabs(n - 1.0) < 1e-3)) return false;
    for (float v : c.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1e7f) return false;
    return true;
}
inline CastPose cast_pose_of(const Pose& p) {
    CastPose c;
    for (int i = 0; i < 3; ++i) c.pos[i] = static_cast<float>(p.pos[i]);
    c.scale = p.scale[0];
    std::memcpy(c.rot, p.rot, sizeof c.rot);
    return c;
}

// ---- per-player state, written and read on different threads without locks (fixed storage, seqlocks) ----
// A seqlock over a trivially copyable T held in relaxed atomic words: one writer at a time (a second one skips its
// write), readers retry a few times and give up rather than wait.
template <class T>
class Seq {
    static_assert(std::is_trivially_copyable_v<T>, "a seqlocked record is copied word by word");

public:
    static constexpr size_t kWords = (sizeof(T) + 7) / 8;
    bool store(const T& v) {
        uint32_t s = seq_.load(std::memory_order_relaxed);
        if ((s & 1) || !seq_.compare_exchange_strong(s, s + 1, std::memory_order_acquire)) return false;
        uint64_t w[kWords] = {};
        std::memcpy(w, &v, sizeof(T));
        // release on every word: a reader that sees a new word also sees the odd count stored before it, and retries
        for (size_t i = 0; i < kWords; ++i) words_[i].store(w[i], std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
        return true;
    }
    bool load(T* out) const {
        for (int tries = 0; tries < 4; ++tries) {
            const uint32_t s0 = seq_.load(std::memory_order_acquire);
            if (s0 == 0 || (s0 & 1)) {
                if (s0 == 0) return false;  // never written
                continue;
            }
            uint64_t w[kWords];
            for (size_t i = 0; i < kWords; ++i) w[i] = words_[i].load(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == s0) {
                std::memcpy(out, w, sizeof(T));
                return true;
            }
        }
        return false;
    }

private:
    std::atomic<uint32_t> seq_{0};
    std::atomic<uint64_t> words_[kWords] = {};
};

// The sequence interval of a player's classified action in one step of the server world (the clock's record).
struct StepRec {
    int64_t lo = 0, hi = 0;      // sequence time before and after this step's advance (ns, after the rate)
    uint32_t step = 0;           // the world's step (the wrap's mark)
    uint32_t seq = 0, sub = 0;   // the ActionSequence's sequence id and sub-sequence index
    int32_t kind = -1;           // KILN_ACTION_*
    float rate = 1.0f;
};
// A hand's measured poses and the action they belong to.
struct HandRec {
    PoseHistory history;         // this action's poses, keyed by sequence time
    uint32_t step = 0;           // the step of the history's last pose
    uint32_t seq = 0, sub = 0;   // the action the history belongs to
    Pose last;                   // the last measured pose, whatever the action (seeds a new action's history)
    uint32_t last_step = 0;
};
// Per impact (the collider program only): who swings it, and how far its window was sampled.
struct ImpactRec {
    uint32_t impact = 0, source = 0, seq = 0, sub = 0, slot = 0, stamp = 0;
    int64_t covered = 0;         // sequence time up to which the window was sampled
};

struct Counters {
    std::atomic<uint64_t> poses{0}, colliders{0}, casts{0}, contacts{0}, merged{0}, full{0}, out_of_step{0}, far_from_hand{0},
        budget{0}, faults{0};
};

class State {
public:
    static constexpr uint32_t kImpactSlots = 64;
    Seq<StepRec>& step_of(uint32_t e) { return steps_[e]; }
    Seq<HandRec>& hand_seq(uint32_t e, bool left) { return hands_[e][left ? 1 : 0]; }
    Pending pending;
    Counters counters;
    std::atomic<uint32_t> budget_step{0}, budget_used{0};
    std::atomic<bool> off{false};  // the kill switch or a failed install: every hook returns at once

    // impacts: touched by sequence_event_collider only (its slices never overlap: it writes the ColliderSystem)
    ImpactRec* impact(uint32_t id, bool create, uint32_t now_ms) {
        ImpactRec* free = nullptr;
        ImpactRec* stale = nullptr;
        for (ImpactRec& r : impacts_) {
            if (r.impact == id) return &r;
            if (!r.impact && !free) free = &r;
            if (r.impact && now_ms - r.stamp > 2000 && !stale) stale = &r;
        }
        if (!create) return nullptr;
        ImpactRec* r = free ? free : stale;
        if (r) *r = ImpactRec{}, r->impact = id, r->stamp = now_ms;
        return r;
    }
    // one cast of the step's budget (any thread)
    bool spend(uint32_t step) {
        uint32_t s = budget_step.load(std::memory_order_relaxed);
        if (s != step && budget_step.compare_exchange_strong(s, step, std::memory_order_relaxed))
            budget_used.store(0, std::memory_order_relaxed);
        return budget_used.fetch_add(1, std::memory_order_relaxed) < kStepBudget;
    }

private:
    Seq<StepRec> steps_[kc::speed::kPlayerMax + 1];
    Seq<HandRec> hands_[kc::speed::kPlayerMax + 1][2];
    ImpactRec impacts_[kImpactSlots];
};

// Whether this player's swing may be sampled now: its effective melee rate is above kAbove (with a weapon class layer,
// since 0.2.0-dev.32.9, the highest of its classes: the clock's record of the step, record_step, has the exact rate).
inline bool sampled(const kc::speed::RateTable& rates, uint32_t entity) {
    return kc::speed::is_player(entity) && rates.melee_max(entity) > kAbove;
}

// ---- 01/02: the clock's record (speed_core.h's seq_clock reports what it classified) ----
inline void record_step(State& st, const kc::speed::SeqSeen& seen, const kc::speed::Mark& mark) {
    if (st.off.load(std::memory_order_relaxed) || mark.scope != kc::speed::kAuthority || seen.kind != KILN_ACTION_MELEE ||
        !(seen.rate > kAbove) || !kc::speed::is_player(seen.entity))
        return;
    StepRec r;
    r.lo = seen.before, r.hi = seen.after, r.step = mark.step, r.seq = seen.seq, r.sub = seen.sub, r.kind = seen.kind;
    r.rate = seen.rate;
    st.step_of(seen.entity).store(r);
}

// ---- 11: the hand slots at the end of a row of server_update_animation_graph_slots_2 ----
// r15 = the row accessor, [rsp + hand_buffer] = the row's ServerAnimationGraphSlotComponent (mask +0, origin +8,
// float3x4 slots from +0x20).
inline void hand_slots(const KilnRegisters& r, const SLayout& L, const SEnv& env, State& st) {
    if (st.off.load(std::memory_order_relaxed) || env.mark.scope != kc::speed::kAuthority ||
        env.mark.program != kc::speed::kProgSlots)
        return;
    const uint32_t e = env.entity_of(r.r15);
    if (!sampled(*env.rates, e)) return;
    StepRec step;
    const bool melee = st.step_of(e).load(&step) && step.step == env.mark.step;  // a melee action in this step
    uintptr_t comp = 0;
    uint64_t mask = 0;
    if (!rd(env, r.rsp + static_cast<uintptr_t>(L.hand_buffer), &comp) || !rd(env, comp, &mask)) return;
    uint8_t origin[24];
    if (!env.read(comp + static_cast<uintptr_t>(L.hand_origin), origin, sizeof origin)) return;
    for (const int64_t hand : {L.hand_r, L.hand_l}) {
        if (hand < 0 || hand >= 64 || !(mask >> hand & 1) || (hand + 1) * L.hand_stride > L.hand_end) continue;
        const bool left = hand == L.hand_l;
        uint8_t slot[48];
        if (!env.read(comp + static_cast<uintptr_t>(L.hand_slots + hand * L.hand_stride), slot, sizeof slot)) continue;
        WorldXform w{};
        if (!env.slot_to_world(&w, slot, origin)) continue;
        const Pose pose = pose_of(w);
        HandRec h;
        if (!st.hand_seq(e, left).load(&h)) h = HandRec{};
        if (melee) {
            if (h.seq != step.seq || h.sub != step.sub || !h.history.size() || h.step + 1 != step.step) {
                // a new action (or a gap): its history starts with the pose the previous step ended on, at this
                // step's start
                h.history.clear();
                if (h.last_step + 1 == step.step && step.lo < step.hi) h.history.push(step.lo, h.last);
            }
            h.history.push(step.hi, pose);
            h.step = step.step, h.seq = step.seq, h.sub = step.sub;
        }
        h.last = pose, h.last_step = env.mark.step;
        if (st.hand_seq(e, left).store(h)) st.counters.poses.fetch_add(1, std::memory_order_relaxed);
    }
}

// ---- 15/16: one cast into this thread's list ----
struct CastScratch {
    bool active = false;
    uintptr_t expected = 0;   // the stock list's address (physics + cast_list): the only one redirected
    NativeList list{};
    uint8_t buf[kMaxContacts * kEventSize];
};

// 16: the contact writer's loop head. r13 = the list it is about to append to.
inline void contact_writer(KilnRegisters& r, CastScratch& t) {
    if (!t.active || r.r13 != t.expected) return;
    r.r13 = reinterpret_cast<uintptr_t>(&t.list);
}

// ---- 13/14: before sequence_event_collider creates (create = true) or moves an impact's collider ----
// Both: rcx = the ColliderSystem, r14 = the event's collider shapes (event + event_colliders), rsi = the row accessor,
// [rbp + col_event] = the SequenceEventCollider. Create: edx = the impact, r8d = the source actor (the root of its
// DespawnLinks), r9 = the pose pair (End = the collider's current pose). Move: r8 = the collider's current pose.
inline void collider(const KilnRegisters& r, const SLayout& L, const SEnv& env, State& st, CastScratch& t, bool create) {
    if (st.off.load(std::memory_order_relaxed) || env.mark.scope != kc::speed::kAuthority ||
        env.mark.program != kc::speed::kProgCollider || !env.rates->scaling())
        return;
    const uint32_t impact = create ? static_cast<uint32_t>(r.rdx) : env.entity_of(r.rsi);
    if (!impact) return;
    ImpactRec* rec = st.impact(impact, false, env.now_ms);
    const uint32_t source = create ? static_cast<uint32_t>(r.r8) : rec ? rec->source : 0;
    if (!sampled(*env.rates, source)) return;
    if (!env.jolt || !env.jolt()) return;
    // the event: its window and its attachment slot
    const uintptr_t colliders = r.r14, event = colliders - static_cast<uintptr_t>(L.event_colliders);
    int64_t start = 0, duration = 0;
    uint8_t slot = 0xFF;
    uintptr_t sec = 0;
    uint32_t seq = 0;
    uint8_t sub = 0;
    if (!rd(env, event + static_cast<uintptr_t>(L.event_start), &start) || !rd(env, event + static_cast<uintptr_t>(L.event_duration), &duration) ||
        !rd(env, event + static_cast<uintptr_t>(L.event_slot), &slot) || !rd(env, r.rbp + static_cast<uintptr_t>(L.col_event), &sec) ||
        !rd(env, sec, &seq) || !rd(env, sec + 4, &sub))
        return st.counters.faults.fetch_add(1, std::memory_order_relaxed), void();
    if (duration <= 0 || duration > kMaxWindow || start < 0 || start >= kc::speed::kTimeLimit || (slot != L.hand_r && slot != L.hand_l)) return;
    if (create) {
        rec = st.impact(impact, true, env.now_ms);
        if (!rec) return;
        rec->source = source, rec->seq = seq, rec->sub = sub, rec->slot = slot, rec->covered = start;
    } else if (!rec || rec->seq != seq || rec->sub != sub) {
        return;
    }
    rec->stamp = env.now_ms;
    // the collider's current pose, and the hand it hangs on (the previous step's pose: see the header)
    CastPose cur{};
    if (!rd(env, create ? r.r9 : r.r8, &cur)) return st.counters.faults.fetch_add(1, std::memory_order_relaxed), void();
    HandRec hand;
    if (!st.hand_seq(source, slot == L.hand_l).load(&hand) || hand.seq != seq || hand.sub != sub || !hand.history.size()) return;
    if (hand.step + 1 != env.mark.step) return st.counters.out_of_step.fetch_add(1, std::memory_order_relaxed), void();
    const int64_t now = hand.history.latest();
    Pose held;
    hand.history.at(now, &held);
    const Pose collider_now = pose_of(cur);
    if (distance(held, collider_now) > kMaxArm) return st.counters.far_from_hand.fetch_add(1, std::memory_order_relaxed), void();
    const Pose offset = relative(held, collider_now);
    // the part of the window not sampled yet, up to the collider's current time
    const Interval part{(std::max)(rec->covered, start), (std::min)(start + duration, now)};
    rec->covered = (std::max)(rec->covered, part.hi);
    int64_t times[kMaxSamples];
    const uint32_t n = sample_times(part, kSpacingNs, kMaxSamples, times);
    if (!n) return;
    // the box shapes of the event (rel offset +0, count +4; entries of 12: type, rel from entry + 4, size)
    int32_t rel = 0;
    uint32_t count = 0;
    if (!rd(env, colliders, &rel) || !rd(env, colliders + 4, &count) || !rel || !count) return;
    ShapeRef shapes[kMaxShapes];
    uint32_t types[kMaxShapes], ns = 0;
    const uintptr_t entries = colliders + static_cast<uintptr_t>(static_cast<int64_t>(rel));
    for (uint32_t i = 0; i < count && i < 16 && ns < kMaxShapes; ++i) {
        uint32_t type = 0, size = 0;
        int32_t off = 0;
        const uintptr_t at = entries + i * 12;
        if (!rd(env, at, &type) || !rd(env, at + 4, &off) || !rd(env, at + 8, &size)) break;
        if (type != L.box_type || size != kBoxSize || !off) continue;
        shapes[ns] = ShapeRef{reinterpret_cast<const void*>(at + 4 + static_cast<uintptr_t>(static_cast<int64_t>(off))), size};
        types[ns++] = type;
    }
    if (!ns) return;
    uintptr_t physics = 0;
    if (!rd(env, r.rcx + static_cast<uintptr_t>(L.cast_physics), &physics) || !physics) return;
    st.counters.colliders.fetch_add(1, std::memory_order_relaxed);
    for (uint32_t k = 0; k < n; ++k) {
        Pose h;
        hand.history.at(times[k], &h);
        CastPair pair;
        pair.end = pair.start = cast_pose_of(compose(h, offset));
        if (!castable(pair.end)) continue;
        for (uint32_t s = 0; s < ns; ++s) {
            if (!st.spend(env.mark.step)) return st.counters.budget.fetch_add(1, std::memory_order_relaxed), void();
            t.list = NativeList{t.buf, 0, kMaxContacts, nullptr};
            t.expected = physics + static_cast<uintptr_t>(L.cast_list);
            t.active = true;
            const bool ok = env.cast(r.rcx, impact, source, types[s], &shapes[s], &pair);
            t.active = false;
            st.counters.casts.fetch_add(1, std::memory_order_relaxed);
            if (!ok) {  // the game's cast faulted: never again in this process (its locks may be in any state)
                st.counters.faults.fetch_add(1, std::memory_order_relaxed);
                st.off.store(true, std::memory_order_relaxed);
                return;
            }
            const uint64_t got = std::min<uint64_t>(t.list.count, kMaxContacts);
            for (uint64_t i = 0; i < got; ++i) {
                const Contact c = contact_of(t.buf + i * kEventSize);
                const uint32_t other = c.impact == impact ? c.target : c.target == impact ? c.impact : 0;
                if (!other || other == source || c.query != 0) continue;
                bool fresh = false;
                st.pending.add(c, env.now_ms ? env.now_ms : 1, &fresh);
                if (fresh) st.counters.contacts.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
}

// ---- 17: the impact's preparation, after its contact stream was rebuilt ----
// rsi = the impact; bit 0 of [rsi + impact_flags] set and of [rsi + impact_done] clear: the stream at
// [rsi + impact_stream] (records, count, capacity, grow) holds this step's contacts; [rbp + impact_entity] = the impact.
inline void impact_contacts(const KilnRegisters& r, const SLayout& L, const SEnv& env, State& st) {
    if (st.off.load(std::memory_order_relaxed) || env.mark.scope != kc::speed::kAuthority ||
        env.mark.program != kc::speed::kProgImpact)
        return;
    uint32_t impact = 0;
    if (!rd(env, r.rbp + static_cast<uintptr_t>(L.impact_entity), &impact) || !st.pending.has(impact)) return;
    uint8_t ready = 0, done = 0;
    NativeList stream{};
    const bool readable = rd(env, r.rsi + static_cast<uintptr_t>(L.impact_flags), &ready) &&
                          rd(env, r.rsi + static_cast<uintptr_t>(L.impact_done), &done) &&
                          rd(env, r.rsi + static_cast<uintptr_t>(L.impact_stream), &stream);
    st.pending.take(impact, [&](const Contact* c, uint32_t n) {
        if (!readable || !(ready & 1) || (done & 1) || !stream.data || stream.count > stream.capacity) return;
        const uintptr_t base = reinterpret_cast<uintptr_t>(stream.data);
        uint64_t count = stream.count;
        const uint64_t known = std::min<uint64_t>(count, kMaxStream);
        uint32_t added = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (count >= stream.capacity) {
                st.counters.full.fetch_add(n - i, std::memory_order_relaxed);
                break;
            }
            bool seen = false;
            for (uint64_t k = 0; k < known && !seen; ++k) {
                uint32_t ab[2];
                if (!env.read(base + k * kEventSize, ab, sizeof ab)) return;
                seen = (ab[0] == c[i].impact && ab[1] == c[i].target) || (ab[0] == c[i].target && ab[1] == c[i].impact);
            }
            for (uint32_t k = 0; k < i && !seen; ++k) seen = same_pair(c[k], c[i].impact, c[i].target);
            if (seen) continue;
            if (!env.write(base + count * kEventSize, c[i].raw, kEventSize)) return;
            ++count, ++added;
        }
        if (added && env.write(r.rsi + static_cast<uintptr_t>(L.impact_stream) + 8, &count, sizeof count))
            st.counters.merged.fetch_add(added, std::memory_order_relaxed);
    });
}

}  // namespace kc::sampler
