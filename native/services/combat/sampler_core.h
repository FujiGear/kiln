// SPDX-License-Identifier: MIT
// kiln.combat.speed's melee contact sampler, the part without the game (header-only; tests/speed_test.cpp and
// tests/sampler_test.cpp). Bound to the game by sampler_bind.h and action_speed.cpp since 0.2.0-dev.31.31 (sites 11-18,
// sigdb combat-speed.json feature combat.melee_sampling; evidence docs/re/action-speed.md).
//
// What it decides, per melee impact collider and step, with fixed storage only (no allocation, a capped sample count):
//  - which part of the impact's window this step covers: the step's sequence interval [lo, hi] (after the rate)
//    intersected with the impact window [t, t + duration]. A window that starts and ends inside one step is sampled
//    whole; one that crosses steps is sampled in parts; a collider that appears late (a step after its window opened,
//    or after it closed) samples, on its first sweep, the window from its start, from the hand's pose history;
//  - when to sample: evenly over that interval, at most kMaxSamples, never fewer than one;
//  - the pose at a sample time: from the actor's hand pose history (one pose per step), position and scale lerped,
//    rotation slerped (estimated poses between measured frames), and the collider's pose as the hand's pose composed
//    with the collider's offset in the hand's frame (so a blade swings round the hand, not along the chord);
//  - which contacts to hand to the original impact: distinct targets not already in its stream (also as the reversed
//    impact/target pair), within the stream's capacity, so block and repeat-hit rules apply as for the game's own.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kc::sampler {

constexpr uint32_t kMaxSamples = 10;    // intermediate shape casts per collider and step (CATT's cap)
constexpr uint32_t kHistory = 6;        // hand poses kept per actor (one per step): covers a collider 4 steps late
constexpr uint32_t kMaxContacts = 32;   // contacts one cast may return into Kiln's bounded list

struct Interval {
    int64_t lo = 0, hi = 0;  // sequence time, ns
    bool empty() const { return hi <= lo; }
    int64_t length() const { return hi > lo ? hi - lo : 0; }
};

// The part of an impact window [t, t + duration] a step covers. step = [lo, hi] (the sequence time before and after this
// step's advance). first: the collider's first sweep (it may have appeared late): its interval starts at the window's
// start even when that lies in an earlier step. Empty: nothing to sample this step.
inline Interval window_part(Interval step, int64_t t, int64_t duration, bool first) {
    if (duration <= 0 || step.hi <= step.lo) return {};
    const int64_t end = t + duration;
    Interval r{first ? t : (std::max)(step.lo, t), (std::min)(step.hi, end)};
    if (r.lo < t) r.lo = t;
    return r.hi > r.lo ? r : Interval{};
}

// Sample times over `part`, evenly: the interval's midpoints of n equal pieces, n = ceil(length / spacing) clamped to
// [1, cap]. Returns n; times are written to out[0..n).
inline uint32_t sample_times(Interval part, int64_t spacing, uint32_t cap, int64_t* out) {
    if (part.empty() || cap == 0) return 0;
    cap = (std::min)(cap, kMaxSamples);
    const int64_t len = part.length();
    uint64_t n = spacing > 0 ? static_cast<uint64_t>((len + spacing - 1) / spacing) : cap;
    n = std::clamp<uint64_t>(n, 1, cap);
    for (uint64_t i = 0; i < n; ++i)
        out[i] = part.lo + static_cast<int64_t>((static_cast<double>(len) * (2.0 * static_cast<double>(i) + 1.0)) / (2.0 * static_cast<double>(n)));
    return static_cast<uint32_t>(n);
}

// ---- poses ----
struct Pose {
    double pos[3] = {0, 0, 0};  // world metres (the game's 32.32 fixed point, converted)
    float rot[4] = {0, 0, 0, 1}; // quaternion x, y, z, w
    float scale[3] = {1, 1, 1};
};

inline void slerp(const float a[4], const float b0[4], float f, float out[4]) {
    float b[4] = {b0[0], b0[1], b0[2], b0[3]};
    double dot = double(a[0]) * b[0] + double(a[1]) * b[1] + double(a[2]) * b[2] + double(a[3]) * b[3];
    if (dot < 0) {  // the shorter way round
        for (float& x : b) x = -x;
        dot = -dot;
    }
    double wa, wb;
    if (dot > 0.9995) {
        wa = 1.0 - f, wb = f;  // nearly the same: lerp (normalised below)
    } else {
        const double th = std::acos(std::clamp(dot, -1.0, 1.0)), s = std::sin(th);
        wa = std::sin((1.0 - f) * th) / s, wb = std::sin(f * th) / s;
    }
    double q[4], n = 0;
    for (int i = 0; i < 4; ++i) q[i] = wa * a[i] + wb * b[i], n += q[i] * q[i];
    n = n > 0 ? std::sqrt(n) : 1.0;
    for (int i = 0; i < 4; ++i) out[i] = static_cast<float>(q[i] / n);
}

inline Pose interpolate(const Pose& a, const Pose& b, float f) {
    Pose p;
    for (int i = 0; i < 3; ++i) {
        p.pos[i] = a.pos[i] + (b.pos[i] - a.pos[i]) * f;
        p.scale[i] = a.scale[i] + (b.scale[i] - a.scale[i]) * f;
    }
    slerp(a.rot, b.rot, f, p.rot);
    return p;
}

// ---- frames: the collider's pose relative to its hand, and back ----
inline void qmul(const float a[4], const float b[4], float out[4]) {  // Hamilton product a * b (x, y, z, w)
    const double ax = a[0], ay = a[1], az = a[2], aw = a[3], bx = b[0], by = b[1], bz = b[2], bw = b[3];
    double q[4] = {aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                   aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz};
    double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 0)) n = 1;
    for (int i = 0; i < 4; ++i) out[i] = static_cast<float>(q[i] / n);
}
inline void qrotate(const float q[4], const double v[3], double out[3]) {  // v rotated by the unit quaternion q
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}
// The pose of `child` in `parent`'s frame: position in the parent's rotated and scaled axes, rotation relative to the
// parent's; the child's own scale is kept as it is.
inline Pose relative(const Pose& parent, const Pose& child) {
    Pose r;
    const float inv[4] = {-parent.rot[0], -parent.rot[1], -parent.rot[2], parent.rot[3]};
    const double d[3] = {child.pos[0] - parent.pos[0], child.pos[1] - parent.pos[1], child.pos[2] - parent.pos[2]};
    qrotate(inv, d, r.pos);
    for (int i = 0; i < 3; ++i) {
        r.pos[i] = parent.scale[i] != 0 ? r.pos[i] / parent.scale[i] : r.pos[i];
        r.scale[i] = child.scale[i];
    }
    qmul(inv, child.rot, r.rot);
    return r;
}
// The inverse of relative(): `local` placed in `parent`'s frame.
inline Pose compose(const Pose& parent, const Pose& local) {
    Pose r;
    const double s[3] = {local.pos[0] * parent.scale[0], local.pos[1] * parent.scale[1], local.pos[2] * parent.scale[2]};
    qrotate(parent.rot, s, r.pos);
    for (int i = 0; i < 3; ++i) r.pos[i] += parent.pos[i], r.scale[i] = local.scale[i];
    qmul(parent.rot, local.rot, r.rot);
    return r;
}
inline double distance(const Pose& a, const Pose& b) {
    const double dx = a.pos[0] - b.pos[0], dy = a.pos[1] - b.pos[1], dz = a.pos[2] - b.pos[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// One actor's measured hand poses, one per step, keyed by the step's sequence time (fixed ring, no allocation).
class PoseHistory {
public:
    void push(int64_t time, const Pose& p) {
        if (count_ && time <= at_[(head_ + count_ - 1) % kHistory]) {  // a repeat or a rewind: start over
            count_ = 0;
        }
        const uint32_t i = (head_ + count_) % kHistory;
        if (count_ == kHistory) head_ = (head_ + 1) % kHistory;
        else ++count_;
        at_[i] = time;
        pose_[i] = p;
    }
    uint32_t size() const { return count_; }
    int64_t latest() const { return count_ ? at_[(head_ + count_ - 1) % kHistory] : 0; }  // the newest pose's time
    // The pose at `time`: interpolated between the two measured poses around it, the nearest one outside them.
    bool at(int64_t time, Pose* out) const {
        if (!count_) return false;
        const uint32_t first = head_, last = (head_ + count_ - 1) % kHistory;
        if (time <= at_[first]) return *out = pose_[first], true;
        if (time >= at_[last]) return *out = pose_[last], true;
        for (uint32_t k = 0; k + 1 < count_; ++k) {
            const uint32_t i = (head_ + k) % kHistory, j = (head_ + k + 1) % kHistory;
            if (time <= at_[j]) {
                const double f = double(time - at_[i]) / double(at_[j] - at_[i]);
                *out = interpolate(pose_[i], pose_[j], static_cast<float>(f));
                return true;
            }
        }
        return *out = pose_[last], true;
    }
    void clear() { count_ = 0, head_ = 0; }

private:
    int64_t at_[kHistory] = {};
    Pose pose_[kHistory];
    uint32_t head_ = 0, count_ = 0;
};

// ---- contacts ----
// Kiln's view of a keen::ecs::CollisionEvent, the records the shape cast writes and the impact's contact stream holds.
// Since 0.2.0-dev.32.14 checked against the build's reflection at on_ready (action_speed.cpp, reflected_view.h): its size
// and the fields the merge reads (entityA, entityB, queryId, position, normal, colliderFlagsB); a build where one differs
// turns the sampler off.
struct CollisionEvent {
    uint32_t entity_a, entity_b, query_id;
    float position[3], normal[3];
    float sqr_distance, normalized_move_delta, overlap;
    uint32_t collider_flags_a, collider_flags_b, material_id_a, material_id_b;
};
constexpr uint32_t kEventSize = sizeof(CollisionEvent);
struct Contact {
    uint32_t impact = 0, target = 0, query = 0;
    float pos[3] = {0, 0, 0}, normal[3] = {0, 0, 0};
    uint32_t target_flags = 0;
    uint8_t raw[kEventSize] = {};  // the record as the game wrote it (empty for contacts made up by tests)
};
inline Contact contact_of(const uint8_t* rec) {
    Contact c;
    std::memcpy(c.raw, rec, kEventSize);
    std::memcpy(&c.impact, rec + offsetof(CollisionEvent, entity_a), sizeof c.impact);
    std::memcpy(&c.target, rec + offsetof(CollisionEvent, entity_b), sizeof c.target);
    std::memcpy(&c.query, rec + offsetof(CollisionEvent, query_id), sizeof c.query);
    std::memcpy(c.pos, rec + offsetof(CollisionEvent, position), sizeof c.pos);
    std::memcpy(c.normal, rec + offsetof(CollisionEvent, normal), sizeof c.normal);
    std::memcpy(&c.target_flags, rec + offsetof(CollisionEvent, collider_flags_b), sizeof c.target_flags);
    return c;
}

inline bool same_pair(const Contact& a, uint32_t impact, uint32_t target) {
    return (a.impact == impact && a.target == target) || (a.impact == target && a.target == impact);
}

// Appends the pending contacts whose target the stream (and the earlier pending ones) does not name yet, as the
// impact/target pair or reversed, while there is room: count grows up to capacity, nothing is reallocated. Returns how
// many were appended.
inline uint32_t merge(Contact* stream, uint32_t* count, uint32_t capacity, const Contact* pending, uint32_t n) {
    uint32_t added = 0;
    for (uint32_t i = 0; i < n && *count < capacity; ++i) {
        const Contact& c = pending[i];
        if (!c.impact || !c.target) continue;
        bool known = false;
        for (uint32_t k = 0; k < *count && !known; ++k) known = same_pair(stream[k], c.impact, c.target);
        if (known) continue;
        stream[(*count)++] = c;
        ++added;
    }
    return added;
}

// Contacts a cast found for one impact, kept until the impact's preparation takes them (fixed storage).
// Threads: add runs in sequence_event_collider, take in impact_prepare. The two never overlap (the first writes the
// ColliderSystem, the second reads it, so the scheduler orders them), but impact_prepare runs its slices in parallel on
// workers: take on different impacts at once is safe (atomic keys and counts; a slot is only touched by its impact).
class Pending {
public:
    static constexpr uint32_t kImpacts = 64, kPerImpact = 16;
    static constexpr uint32_t kStaleMs = 1000;  // an impact whose preparation never came (it ended): its slot is reused
    // false: no room (the contact is dropped; the game's own contacts still count). now_ms: 0 = never reuse a slot.
    // *fresh (optional): the contact was new (not already there).
    bool add(const Contact& c, uint32_t now_ms = 0, bool* fresh = nullptr) {
        if (fresh) *fresh = false;
        Slot* s = find(c.impact);
        if (!s) s = claim(c.impact, now_ms);
        if (!s) return false;
        const uint32_t n = s->n.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; ++i)
            if (same_pair(s->c[i], c.impact, c.target)) return true;  // already there
        if (n >= kPerImpact) return false;
        if (fresh) *fresh = true;
        s->c[n] = c;
        s->stamp.store(now_ms, std::memory_order_relaxed);
        s->n.store(n + 1, std::memory_order_release);
        return true;
    }
    // Hands the impact's contacts to `fn(const Contact*, uint32_t)` and forgets them.
    template <class Fn>
    void take(uint32_t impact, Fn&& fn) {
        Slot* s = find(impact);
        if (!s) return;
        const uint32_t n = s->n.load(std::memory_order_acquire);
        fn(static_cast<const Contact*>(s->c), n);
        s->n.store(0, std::memory_order_relaxed);
        s->impact.store(0, std::memory_order_release);
    }
    bool has(uint32_t impact) const {
        if (!impact) return false;
        for (const Slot& s : slots_)
            if (s.impact.load(std::memory_order_acquire) == impact) return true;
        return false;
    }
    uint32_t impacts() const {
        uint32_t n = 0;
        for (const Slot& s : slots_) n += s.impact.load(std::memory_order_relaxed) != 0;
        return n;
    }
    void clear() {
        for (Slot& s : slots_) s.n.store(0, std::memory_order_relaxed), s.impact.store(0, std::memory_order_release);
    }

private:
    struct Slot {
        std::atomic<uint32_t> impact{0}, n{0}, stamp{0};
        Contact c[kPerImpact];
    };
    Slot* find(uint32_t impact) {
        if (!impact) return nullptr;
        for (Slot& s : slots_)
            if (s.impact.load(std::memory_order_acquire) == impact) return &s;
        return nullptr;
    }
    Slot* claim(uint32_t impact, uint32_t now_ms) {
        if (!impact) return nullptr;
        for (Slot& s : slots_) {
            uint32_t free = 0;
            if (s.impact.load(std::memory_order_relaxed) == 0 &&
                s.impact.compare_exchange_strong(free, impact, std::memory_order_acq_rel)) {
                s.n.store(0, std::memory_order_relaxed);
                s.stamp.store(now_ms, std::memory_order_relaxed);
                return &s;
            }
        }
        if (!now_ms) return nullptr;
        for (Slot& s : slots_) {
            uint32_t old = s.impact.load(std::memory_order_acquire);
            if (old && now_ms - s.stamp.load(std::memory_order_relaxed) > kStaleMs &&
                s.impact.compare_exchange_strong(old, impact, std::memory_order_acq_rel)) {
                s.n.store(0, std::memory_order_relaxed);
                s.stamp.store(now_ms, std::memory_order_relaxed);
                return &s;
            }
        }
        return nullptr;
    }
    Slot slots_[kImpacts];
};

}  // namespace kc::sampler
