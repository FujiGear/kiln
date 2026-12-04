// SPDX-License-Identifier: MIT
// kiln.combat.speed's melee sampler bound to its sites (sampler_bind.h) on the host, over fakes of the hook contexts:
// the clock's record, the hand slots (11) through a fake SlotToWorld (12), the collider calls (13, 14) casting through a
// fake CastShape (15) whose contact writer runs the real link body (16) on the stock list, and the merge into the
// impact's contact stream (17). Also: swings shorter than one tick, a collider that appears late, a full stream, the
// dedupe against the game's own contacts (reversed pairs too), the kill switch, a non-Jolt backend, nothing below 2x,
// threads (run under TSan by run.sh) and the cost of a 10x step with four players.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "../sampler_bind.h"

namespace ks = kc::sampler;
namespace sp = kc::speed;

// keen::AttachmentSlot HandR, HandL as all 7 builds reflect them; since 0.2.0-dev.32.16 the DLL reads them by name at
// on_ready (action_speed.cpp, SLayout.hand_r / hand_l)
constexpr uint32_t kHandR = 8, kHandL = 9;

static int g_fail = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            ++g_fail;                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

constexpr int64_t kMs = 1'000'000;
constexpr uint32_t kPlayer = 3, kImpact = 5000, kSeq = 0xABCD1234;

// ---- the fake game ----
struct FakeSlot {      // what the fake SlotToWorld reads from a slot entry: the hand's world pose, encoded
    float rot[4];
    float pos[3];      // metres relative to the origin
    float pad[5];
};
static_assert(sizeof(FakeSlot) == 48);

struct Target {
    uint32_t entity;
    double pos[3];
};
static std::vector<Target> g_targets;
static ks::CastScratch* g_scratch = nullptr;  // the thread's scratch (the binding's thread_local)
static ks::NativeList g_stock{};              // the physics object's collision event list (must stay untouched)
static uint8_t g_stock_buf[8 * ks::kEventSize];
static uint8_t g_physics[0x600];              // the physics object: the list lives at +0x5D8
static uint8_t g_system[0x200];               // the ColliderSystem: the physics pointer at +0x1A0
static bool g_jolt = true;
static uint32_t g_casts = 0;
static double g_reach = 0.3;                  // the fake box's reach around its centre

static bool f_read(uintptr_t at, void* out, size_t n) {
    if (at < 0x10000) return false;
    std::memcpy(out, reinterpret_cast<const void*>(at), n);
    return true;
}
static bool f_write(uintptr_t at, const void* in, size_t n) {
    if (at < 0x10000) return false;
    std::memcpy(reinterpret_cast<void*>(at), in, n);
    return true;
}
static uint32_t f_entity(uintptr_t accessor) { return accessor >= 0x100000 ? static_cast<uint32_t>(accessor - 0x100000) : 0; }
static bool f_slot_to_world(ks::WorldXform* out, const void* slot, const void* origin) {
    FakeSlot s;
    std::memcpy(&s, slot, sizeof s);
    int64_t o[3];
    std::memcpy(o, origin, sizeof o);
    for (int i = 0; i < 3; ++i) out->pos[i] = o[i] + static_cast<int64_t>(std::llround(s.pos[i] * ks::kFixed)), out->scale[i] = 1;
    std::memcpy(out->rot, s.rot, sizeof s.rot);
    return true;
}
// The game's writer, as the cast's contact loop does it: r13 = the list (the link may redirect it); count + 1 over the
// capacity with no grow callback stops the loop.
static void write_contact(uint32_t impact, uint32_t target, const float pos[3]) {
    KilnRegisters r{};
    r.r13 = reinterpret_cast<uintptr_t>(g_physics) + 0x5D8;
    ks::contact_writer(r, *g_scratch);
    auto* list = reinterpret_cast<ks::NativeList*>(r.r13);
    if (list->count + 1 > list->capacity) return;
    uint8_t* rec = static_cast<uint8_t*>(list->data) + list->count * ks::kEventSize;
    std::memset(rec, 0, ks::kEventSize);
    std::memcpy(rec, &impact, 4);
    std::memcpy(rec + 4, &target, 4);
    std::memcpy(rec + 0x0C, pos, 12);
    const uint32_t flags = 0x200;
    std::memcpy(rec + 0x30, &flags, 4);
    ++list->count;
}
static bool f_cast(uintptr_t system, uint32_t impact, uint32_t source, uint32_t type, const ks::ShapeRef* shape,
                   const ks::CastPair* pair) {
    (void)source;  // the real cast skips nothing either: Kiln drops the swinger itself
    ++g_casts;
    if (system != reinterpret_cast<uintptr_t>(g_system) || type != 0x88154C34u || !shape || shape->size != 0x60) return false;
    if (std::memcmp(&pair->end, &pair->start, sizeof pair->end) != 0) return false;  // Kiln asks for overlaps only
    for (const Target& t : g_targets) {
        const double dx = pair->end.pos[0] - t.pos[0], dy = pair->end.pos[1] - t.pos[1], dz = pair->end.pos[2] - t.pos[2];
        if (dx * dx + dy * dy + dz * dz < g_reach * g_reach) write_contact(impact, t.entity, pair->end.pos);  // the swinger too: Kiln drops it
    }
    return true;
}
static bool f_jolt() { return g_jolt; }
static bool f_cast_faults(uintptr_t, uint32_t, uint32_t, uint32_t, const ks::ShapeRef*, const ks::CastPair*) {
    ++g_casts;
    return false;  // what the binding's SEH wrapper answers when the game's cast faulted
}

// ---- a swing: the hand turns a quarter circle round the player (radius 0.5 m) over [0, 680 ms] of sequence time; the
// blade's box sits 0.8 m out along the hand's x axis. Its endpoints at the step boundaries miss a target in the middle.
static ks::Pose hand_at(int64_t t) {
    const double f = std::clamp(static_cast<double>(t) / (680.0 * kMs), 0.0, 1.0);
    const double a = f * 1.5707963267948966;
    ks::Pose p;
    p.pos[0] = 0.5 * std::cos(a), p.pos[1] = 1.0, p.pos[2] = 0.5 * std::sin(a);
    // rotation about y by -a (x axis points outward along the radius)
    p.rot[1] = static_cast<float>(std::sin(-a / 2)), p.rot[3] = static_cast<float>(std::cos(-a / 2));
    return p;
}
static ks::Pose blade_at(int64_t t) {
    ks::Pose off;
    off.pos[0] = 0.8;
    return ks::compose(hand_at(t), off);
}

struct Game {
    sp::RateTable rates;
    ks::State* st = new ks::State;
    ks::SLayout L;
    ks::CastScratch scratch;
    // the slots component of the player's row
    alignas(16) uint8_t slots[0x6E0] = {};
    uint8_t frame[0x400] = {};      // a stack frame: [rsp + 0x48] = the slots component
    // the event: start +0, duration +8, slot +0x91, colliders +0x19C (rel +0, count +4) -> one box entry -> box data
    alignas(16) uint8_t event[0x300] = {};
    uint8_t sec[24] = {};           // SequenceEventCollider: sequenceId +0, subSequenceId +4
    uint8_t cframe[0x200] = {};     // the collider program's frame: [rbp - 0x30] = the SequenceEventCollider
    ks::CastPair create_pair{};     // r9 at the create call
    ks::CastPose move_pose{};       // r8 at the move call
    // the impact: flags +0x1F3, done +0x1F4, stream +0xC0
    alignas(16) uint8_t impact[0x300] = {};
    uint8_t stream_buf[16 * ks::kEventSize] = {};
    uint8_t pframe[0x200] = {};     // the preparation's frame: [rbp - 0x69] = the impact entity

    Game() {
        L.hand_r = kHandR, L.hand_l = kHandL;
        g_scratch = &scratch;
        g_stock = ks::NativeList{g_stock_buf, 0, 8, nullptr};
        std::memcpy(g_physics + 0x5D8, &g_stock, sizeof g_stock);
        const uintptr_t phys = reinterpret_cast<uintptr_t>(g_physics);
        std::memcpy(g_system + 0x1A0, &phys, 8);
        const uintptr_t comp = reinterpret_cast<uintptr_t>(slots);
        std::memcpy(frame + 0x48, &comp, 8);
        const uint64_t mask = (1ull << kHandR) | (1ull << kHandL);
        std::memcpy(slots, &mask, 8);
        set_window(180 * kMs, 150 * kMs);
        event[0x91] = kHandR;
        const int32_t rel = 0x20;            // entries at colliders + 0x20
        const uint32_t one = 1;
        std::memcpy(event + 0x19C, &rel, 4);
        std::memcpy(event + 0x1A0, &one, 4);
        uint8_t* entry = event + 0x19C + 0x20;
        const uint32_t box = 0x88154C34u, size = 0x60;
        const int32_t data = 0x10;           // data at entry + 4 + 0x10
        std::memcpy(entry, &box, 4);
        std::memcpy(entry + 4, &data, 4);
        std::memcpy(entry + 8, &size, 4);
        std::memcpy(sec, &kSeq, 4);
        const uintptr_t s = reinterpret_cast<uintptr_t>(sec);
        std::memcpy(cframe + 0x100 - 0x30, &s, 8);
        impact[0x1F3] = 1;
        set_stream(0, 16);
        std::memcpy(pframe + 0x100 - 0x69, &kImpact, 4);
    }
    ~Game() { delete st; }
    void set_window(int64_t start, int64_t duration) {
        std::memcpy(event, &start, 8);
        std::memcpy(event + 8, &duration, 8);
    }
    void set_stream(uint64_t count, uint64_t capacity) {
        ks::NativeList l{stream_buf, count, capacity, nullptr};
        std::memcpy(impact + 0xC0, &l, sizeof l);
    }
    uint64_t stream_count() const {
        ks::NativeList l;
        std::memcpy(&l, impact + 0xC0, sizeof l);
        return l.count;
    }
    uint32_t stream_target(uint64_t i) const {
        uint32_t b;
        std::memcpy(&b, stream_buf + i * ks::kEventSize + 4, 4);
        return b;
    }
    void set_rate(float melee) {
        const float d[3] = {melee, 1.0f, 1.0f};
        bool any = false;
        rates.set(d, nullptr, 0, &any);
    }
    ks::SEnv env(uint8_t program, uint32_t step) {
        ks::SEnv e;
        e.rates = &rates;
        e.mark = sp::Mark{sp::kAuthority, program, step};
        e.now_ms = 1000 + step * 41;
        e.read = &f_read, e.write = &f_write, e.entity_of = &f_entity, e.slot_to_world = &f_slot_to_world;
        e.cast = &f_cast, e.jolt = &f_jolt;
        return e;
    }
    // one server step of the player's swing: the clock (actor_simulation_start), then sequence_event_collider (create
    // or move), then the slots program, then impact_prepare, in the game's order
    void clock(uint32_t step, int64_t lo, int64_t hi, uint32_t player = kPlayer) {
        sp::SeqSeen seen;
        seen.entity = player, seen.kind = KILN_ACTION_MELEE, seen.rate = rates.rate(player, KILN_ACTION_MELEE);
        seen.before = lo, seen.after = hi, seen.seq = kSeq, seen.sub = 0;
        ks::record_step(*st, seen, sp::Mark{sp::kAuthority, sp::kProgSim, step});
    }
    void slots_row(uint32_t step, int64_t t, uint32_t player = kPlayer) {
        const ks::Pose h = hand_at(t);
        FakeSlot s{};
        std::memcpy(s.rot, h.rot, sizeof s.rot);
        for (int i = 0; i < 3; ++i) s.pos[i] = static_cast<float>(h.pos[i]);
        const int64_t at = L.hand_r >= 0 ? L.hand_r : kHandR;  // the build's right hand (none read: the old slot)
        std::memcpy(slots + 0x20 + at * 0x30, &s, sizeof s);
        KilnRegisters r{};
        r.r15 = 0x100000 + player;
        r.rsp = reinterpret_cast<uintptr_t>(frame);
        ks::hand_slots(r, L, env(sp::kProgSlots, step), *st);
    }
    void collide(uint32_t step, int64_t t_pose, bool create) {
        g_scratch = &scratch;
        const ks::CastPose c = ks::cast_pose_of(blade_at(t_pose));
        KilnRegisters r{};
        r.rcx = reinterpret_cast<uintptr_t>(g_system);
        r.r14 = reinterpret_cast<uintptr_t>(event) + 0x19C;
        r.rbp = reinterpret_cast<uintptr_t>(cframe) + 0x100;
        r.rsi = 0x100000 + kImpact;
        if (create) {
            create_pair.end = create_pair.start = c;
            r.rdx = kImpact, r.r8 = kPlayer, r.r9 = reinterpret_cast<uintptr_t>(&create_pair);
        } else {
            move_pose = c;
            r.r8 = reinterpret_cast<uintptr_t>(&move_pose);
        }
        ks::collider(r, L, env(sp::kProgCollider, step), *st, scratch, create);
    }
    void prepare(uint32_t step) {
        KilnRegisters r{};
        r.rsi = reinterpret_cast<uintptr_t>(impact);
        r.rbp = reinterpret_cast<uintptr_t>(pframe) + 0x100;
        ks::impact_contacts(r, L, env(sp::kProgImpact, step), *st);
    }
};

// the target sits on the blade's arc at the window's middle (255 ms), out of the reach of the step-boundary poses
static Target target_mid() {
    const ks::Pose b = blade_at(255 * kMs);
    return Target{17, {b.pos[0], b.pos[1], b.pos[2]}};
}

// ---- capture -> sweep -> merge, at 10x: a 41 ms tick is 410 ms of sequence ----
static void capture_sweep_merge() {
    Game g;
    g.set_rate(10.0f);
    g_targets = {target_mid()};
    g_casts = 0;
    // the endpoints the game itself sweeps (0 and 410 ms) miss the target: that is the bug this fixes
    CHECK(ks::distance(blade_at(0), ks::Pose{}) > 0 && ks::distance(ks::Pose{}, ks::Pose{}) == 0);
    for (int64_t t : {int64_t{0}, 410 * kMs}) {
        const ks::Pose b = blade_at(t);
        const double dx = b.pos[0] - g_targets[0].pos[0], dz = b.pos[2] - g_targets[0].pos[2];
        CHECK(std::sqrt(dx * dx + dz * dz) > g_reach);
    }
    // step 99: the player stands (no melee action): its hand pose is kept all the same
    g.slots_row(99, 0);
    // step 100: the swing starts (sequence 0 -> 410 ms); the event fires at 180 ms, its impact is spawned
    g.clock(100, 0, 410 * kMs);
    g.slots_row(100, 410 * kMs);
    // step 101: sequence_event_collider creates the collider at the previous step's pose, before this step's slots
    g.clock(101, 410 * kMs, 820 * kMs);
    g.collide(101, 410 * kMs, true);
    CHECK(g_casts >= 1 && g_casts <= ks::kMaxSamples);
    CHECK(g.st->pending.has(kImpact));
    CHECK(g_stock.count == 0);
    ks::NativeList stock;
    std::memcpy(&stock, g_physics + 0x5D8, sizeof stock);
    CHECK(stock.count == 0);  // the stock collision event list never saw Kiln's casts
    g.slots_row(101, 820 * kMs);
    // impact_prepare: the game rebuilt the stream (empty here); Kiln appends the contact
    g.prepare(101);
    CHECK(g.stream_count() == 1 && g.stream_target(0) == 17);
    CHECK(!g.st->pending.has(kImpact));
    // step 102: the move; the window [180, 330] ms was sampled once: nothing more
    const uint32_t before = g_casts;
    g.clock(102, 820 * kMs, 1230 * kMs);
    g.collide(102, 820 * kMs, false);
    CHECK(g_casts == before);
    CHECK(g.st->counters.merged == 1);
}

// ---- since 0.2.0-dev.32.16 the hands are the build's (keen::AttachmentSlot by name): none read, nothing sampled ----
static void hands_by_name() {
    {
        Game g;
        g.L.hand_r = g.L.hand_l = -1;  // a build without HandR / HandL (on_ready also turns the sampler off then)
        g.set_rate(10.0f);
        g_targets = {target_mid()};
        g_casts = 0;
        g.slots_row(99, 0);
        g.clock(100, 0, 410 * kMs);
        g.slots_row(100, 410 * kMs);
        g.clock(101, 410 * kMs, 820 * kMs);
        g.collide(101, 410 * kMs, true);
        g.prepare(101);
        CHECK(g.st->counters.poses == 0 && g_casts == 0 && !g.st->pending.has(kImpact) && g.stream_count() == 0);
        ks::NativeList stock;
        std::memcpy(&stock, g_physics + 0x5D8, sizeof stock);
        CHECK(stock.count == 0 && g_stock.count == 0);
    }
    {
        // a build that renumbers the slots: the event's slot byte and the hand buffer follow the names
        Game g;
        g.L.hand_r = 12, g.L.hand_l = 13;
        const uint64_t mask = (1ull << 12) | (1ull << 13);
        std::memcpy(g.slots, &mask, 8);
        g.event[0x91] = 12;
        g.set_rate(10.0f);
        g_targets = {target_mid()};
        g_casts = 0;
        g.slots_row(99, 0);  // the player stands, then swings, as in capture_sweep_merge
        g.clock(100, 0, 410 * kMs);
        g.slots_row(100, 410 * kMs);  // the hand pose at that build's right-hand slot
        g.clock(101, 410 * kMs, 820 * kMs);
        g.collide(101, 410 * kMs, true);
        CHECK(g_casts >= 1 && g.st->pending.has(kImpact));
        g.slots_row(101, 820 * kMs);
        g.prepare(101);
        CHECK(g.stream_count() == 1 && g.stream_target(0) == 17);
    }
}

// ---- a swing shorter than a tick: the whole window inside one step, sampled at evenly spaced times ----
static void sub_tick_swing() {
    Game g;
    g.set_rate(10.0f);
    g.set_window(200 * kMs, 68 * kMs);  // 68 ms of sequence: 6.8 ms of real time at 10x, far below one 41 ms tick
    const ks::Pose b = blade_at(234 * kMs);
    g_targets = {Target{21, {b.pos[0], b.pos[1], b.pos[2]}}};
    g_casts = 0;
    g.slots_row(99, 0);
    g.clock(100, 0, 410 * kMs);
    g.slots_row(100, 410 * kMs);
    g.clock(101, 410 * kMs, 820 * kMs);
    g.collide(101, 410 * kMs, true);
    CHECK(g_casts == 4);  // ceil(68 / 20)
    g.prepare(101);
    CHECK(g.stream_count() == 1 && g.stream_target(0) == 21);
    // two ticks at 3x (123 ms of sequence each): a window across the step boundary is sampled in two parts
    Game h;
    h.set_rate(3.0f);
    h.set_window(100 * kMs, 68 * kMs);
    g_targets.clear();
    g_casts = 0;
    h.slots_row(99, 0);
    h.clock(100, 0, 123 * kMs);
    h.slots_row(100, 123 * kMs);
    h.clock(101, 123 * kMs, 246 * kMs);
    h.collide(101, 123 * kMs, true);   // [100, 123]: 2 samples
    CHECK(g_casts == 2);
    h.slots_row(101, 246 * kMs);
    h.clock(102, 246 * kMs, 369 * kMs);
    h.collide(102, 246 * kMs, false);  // [123, 168]: 3 samples
    CHECK(g_casts == 5);
}

// ---- a collider that appears two steps after its window closed: its first sweep samples the window from the history ----
static void late_collider() {
    Game g;
    g.set_rate(10.0f);
    g.set_window(30 * kMs, 60 * kMs);
    const ks::Pose b = blade_at(60 * kMs);
    g_targets = {Target{23, {b.pos[0], b.pos[1], b.pos[2]}}};
    g_casts = 0;
    g.slots_row(99, 0);
    for (uint32_t s = 100; s <= 102; ++s) {
        g.clock(s, (s - 100) * 410 * kMs, (s - 99) * 410 * kMs);
        g.slots_row(s, (s - 99) * 410 * kMs);
    }
    g.clock(103, 1230 * kMs, 1640 * kMs);
    g.collide(103, 1230 * kMs, true);
    CHECK(g_casts == 3);
    g.prepare(103);
    CHECK(g.stream_count() == 1 && g.stream_target(0) == 23);
    // out of step: a history whose last pose is not from the previous step is not used
    Game h;
    h.set_rate(10.0f);
    g_casts = 0;
    h.slots_row(99, 0);
    h.clock(100, 0, 410 * kMs);
    h.slots_row(100, 410 * kMs);
    h.collide(103, 410 * kMs, true);
    CHECK(g_casts == 0 && h.st->counters.out_of_step == 1);
    // a collider far from the hand it names (another slot's, or a teleport) is left to the game
    Game f;
    f.set_rate(10.0f);
    f.slots_row(99, 0);
    f.clock(100, 0, 410 * kMs);
    f.slots_row(100, 410 * kMs);
    f.clock(101, 410 * kMs, 820 * kMs);
    KilnRegisters r{};
    ks::CastPose away = ks::cast_pose_of(blade_at(410 * kMs));
    away.pos[0] += 10.0f;
    f.create_pair.end = f.create_pair.start = away;
    r.rcx = reinterpret_cast<uintptr_t>(g_system), r.r14 = reinterpret_cast<uintptr_t>(f.event) + 0x19C;
    r.rbp = reinterpret_cast<uintptr_t>(f.cframe) + 0x100, r.rdx = kImpact, r.r8 = kPlayer;
    r.r9 = reinterpret_cast<uintptr_t>(&f.create_pair);
    ks::collider(r, f.L, f.env(sp::kProgCollider, 101), *f.st, f.scratch, true);
    CHECK(g_casts == 0 && f.st->counters.far_from_hand == 1);
}

// ---- capacity: the thread-local list (32, no grow) and the impact's stream (never grown) ----
static void capacity_full() {
    Game g;
    g.set_rate(10.0f);
    g_targets.clear();
    const ks::Pose b = blade_at(255 * kMs);
    for (uint32_t i = 0; i < 40; ++i) g_targets.push_back(Target{100 + i, {b.pos[0], b.pos[1], b.pos[2]}});
    g_casts = 0;
    g.set_stream(14, 16);  // two free entries
    for (uint32_t i = 0; i < 14; ++i) {
        const uint32_t a = 9000 + i, t = 1;
        std::memcpy(g.stream_buf + i * ks::kEventSize, &a, 4);
        std::memcpy(g.stream_buf + i * ks::kEventSize + 4, &t, 4);
    }
    g.slots_row(99, 0);
    g.clock(100, 0, 410 * kMs);
    g.slots_row(100, 410 * kMs);
    g.clock(101, 410 * kMs, 820 * kMs);
    g.collide(101, 410 * kMs, true);
    g.prepare(101);
    CHECK(g.stream_count() == 16);  // filled to the capacity, not past it
    CHECK(g.st->counters.full >= 1);
    CHECK(g.st->counters.contacts == ks::Pending::kPerImpact);  // 40 targets, 32 per cast, 16 kept per impact
}

// ---- dedupe against the game's own stream, the pair and the reversed pair ----
static void dedupe_with_the_stream() {
    Game g;
    g.set_rate(10.0f);
    const ks::Pose b = blade_at(255 * kMs);
    g_targets = {Target{17, {b.pos[0], b.pos[1], b.pos[2]}}, Target{18, {b.pos[0], b.pos[1], b.pos[2]}},
                 Target{19, {b.pos[0], b.pos[1], b.pos[2]}}, Target{kPlayer, {b.pos[0], b.pos[1], b.pos[2]}}};
    g.set_stream(2, 16);
    const uint32_t pairs[2][2] = {{kImpact, 17}, {18, kImpact}};  // the game's own: (impact, 17) and (18, impact)
    for (int i = 0; i < 2; ++i) std::memcpy(g.stream_buf + i * ks::kEventSize, pairs[i], 8);
    g.slots_row(99, 0);
    g.clock(100, 0, 410 * kMs);
    g.slots_row(100, 410 * kMs);
    g.clock(101, 410 * kMs, 820 * kMs);
    g.collide(101, 410 * kMs, true);
    g.prepare(101);
    CHECK(g.stream_count() == 3 && g.stream_target(2) == 19);  // 17 and 18 known; the player itself never a target
    // a stream the game did not rebuild this step (block A did not run) gets nothing; the contacts are dropped
    Game h;
    h.set_rate(10.0f);
    h.impact[0x1F3] = 0;
    h.slots_row(99, 0);
    h.clock(100, 0, 410 * kMs);
    h.slots_row(100, 410 * kMs);
    h.clock(101, 410 * kMs, 820 * kMs);
    h.collide(101, 410 * kMs, true);
    h.prepare(101);
    CHECK(h.stream_count() == 0 && !h.st->pending.has(kImpact));
}

// ---- the kill switch, a non-Jolt backend, nothing at or below 2x, other runs ----
static void switches() {
    CHECK(ks::melee_sampling_setting("{\"meleeSampling\": false}") == false);
    CHECK(ks::melee_sampling_setting("{\n  \"meleeSampling\" :true }") == true);
    CHECK(!ks::melee_sampling_setting("{}").has_value() && !ks::melee_sampling_setting("{\"meleeSampling\": 0}").has_value());
    CHECK(!ks::melee_sampling_setting("not json").has_value());
    const ks::Pose b = blade_at(255 * kMs);
    auto run = [&](Game& g, uint32_t& casts) {
        g_targets = {Target{17, {b.pos[0], b.pos[1], b.pos[2]}}};
        g_casts = 0;
        g.slots_row(99, 0);
        g.clock(100, 0, 410 * kMs);
        g.slots_row(100, 410 * kMs);
        g.clock(101, 410 * kMs, 820 * kMs);
        g.collide(101, 410 * kMs, true);
        g.prepare(101);
        casts = g_casts;
    };
    uint32_t casts = 0;
    {
        Game g;  // the kill switch: kiln/config/combat.json {"meleeSampling": false} sets State.off
        g.set_rate(10.0f);
        g.st->off = true;
        run(g, casts);
        CHECK(casts == 0 && g.stream_count() == 0 && g.st->counters.poses == 0);
    }
    {
        Game g;  // the legacy collision backend: the getter says no
        g.set_rate(10.0f);
        g_jolt = false;
        run(g, casts);
        g_jolt = true;
        CHECK(casts == 0 && g.stream_count() == 0);
    }
    {
        Game g;  // 2.0 exactly is not above MeleeSamplingAbove: nothing is captured or cast
        g.set_rate(2.0f);
        CHECK(!g.rates.melee_fast());
        run(g, casts);
        CHECK(casts == 0 && g.st->counters.poses == 0);
        g.set_rate(2.5f);
        CHECK(g.rates.melee_fast());
        const float d[3] = {1.0f, 1.0f, 1.0f};
        KilnActionRate one[1] = {{kPlayer, {3.0f, 1.0f, 1.0f}}};
        bool any = false;
        g.rates.set(d, one, 1, &any);
        CHECK(g.rates.melee_fast() && ks::sampled(g.rates, kPlayer) && !ks::sampled(g.rates, 4));
        KilnActionRate bow[1] = {{kPlayer, {1.0f, 5.0f, 1.0f}}};
        g.rates.set(d, bow, 1, &any);
        CHECK(!g.rates.melee_fast());  // a fast bow is no reason to sample melee
    }
    {
        Game g;  // the prediction world's runs and unmarked runs: left alone
        g.set_rate(10.0f);
        KilnRegisters r{};
        r.r15 = 0x100000 + kPlayer, r.rsp = reinterpret_cast<uintptr_t>(g.frame);
        ks::SEnv e = g.env(sp::kProgSlots, 100);
        e.mark.scope = sp::kPrediction;
        ks::hand_slots(r, g.L, e, *g.st);
        e.mark = sp::Mark{};
        ks::hand_slots(r, g.L, e, *g.st);
        CHECK(g.st->counters.poses == 0);
        sp::SeqSeen seen;
        seen.entity = kPlayer, seen.kind = KILN_ACTION_MELEE, seen.rate = 10, seen.after = 1;
        ks::record_step(*g.st, seen, sp::Mark{sp::kPrediction, sp::kProgSim, 100});
        ks::StepRec rec;
        CHECK(!g.st->step_of(kPlayer).load(&rec));
    }
    // the layout check: the reviewed values pass, any other is named
    ks::SigValues v{0x48, 8, 0x20, 0x30, 0x6C0, 0xD0, 0xD8, 0x19C, 0x0C, 0x91, 0x5D8, 0x1A0, 0x88154C34, 0x97, 0x1F3, 0x1F4, 0xC0};
    const char* bad = nullptr;
    auto L = ks::layout_of(v, &bad);
    CHECK(L && L->col_event == -0x30 && L->impact_entity == -0x69 && L->event_duration == 8);
    v.impact_stream = 0xC8;
    CHECK(!ks::layout_of(v, &bad) && std::strcmp(bad, "speed/impact.stream") == 0);
}

// ---- a cast that faults switches the sampler off; a pose that is not finite is never cast ----
static void faults_and_bad_poses() {
    Game g;
    g.set_rate(10.0f);
    g_targets = {target_mid()};
    g.slots_row(99, 0);
    g.clock(100, 0, 410 * kMs);
    g.slots_row(100, 410 * kMs);
    g.clock(101, 410 * kMs, 820 * kMs);
    g_casts = 0;
    KilnRegisters r{};
    g.create_pair.end = g.create_pair.start = ks::cast_pose_of(blade_at(410 * kMs));
    r.rcx = reinterpret_cast<uintptr_t>(g_system), r.r14 = reinterpret_cast<uintptr_t>(g.event) + 0x19C;
    r.rbp = reinterpret_cast<uintptr_t>(g.cframe) + 0x100, r.rdx = kImpact, r.r8 = kPlayer;
    r.r9 = reinterpret_cast<uintptr_t>(&g.create_pair);
    ks::SEnv e = g.env(sp::kProgCollider, 101);
    e.cast = &f_cast_faults;
    ks::collider(r, g.L, e, *g.st, g.scratch, true);
    CHECK(g_casts == 1 && g.st->off && g.st->counters.faults == 1 && !g.scratch.active);
    ks::collider(r, g.L, e, *g.st, g.scratch, true);
    CHECK(g_casts == 1);  // off for good
    ks::CastPose bad = ks::cast_pose_of(blade_at(0));
    CHECK(ks::castable(bad));
    bad.pos[1] = std::nanf("");
    CHECK(!ks::castable(bad));
    bad = ks::cast_pose_of(blade_at(0)), bad.rot[3] = 3.0f;
    CHECK(!ks::castable(bad));
    bad = ks::cast_pose_of(blade_at(0)), bad.scale = 0.0f;
    CHECK(!ks::castable(bad));
}

// ---- the contact writer link alone: only Kiln's own cast on this thread is redirected ----
static void writer_link() {
    ks::CastScratch t;
    KilnRegisters r{};
    r.r13 = 0x5000;
    ks::contact_writer(r, t);
    CHECK(r.r13 == 0x5000);  // not in Kiln's cast: the game's casts write where they always do
    t.active = true, t.expected = 0x6000;
    ks::contact_writer(r, t);
    CHECK(r.r13 == 0x5000);  // another list (not the physics object's): untouched
    t.expected = 0x5000;
    ks::contact_writer(r, t);
    CHECK(r.r13 == reinterpret_cast<uintptr_t>(&t.list));
    ks::contact_writer(r, t);  // the loop's next record: still Kiln's
    CHECK(r.r13 == reinterpret_cast<uintptr_t>(&t.list));
}

// ---- threads: hand captures of several players on workers while the collider reads; parallel preparations ----
static void threads() {
    static ks::State st;
    sp::RateTable rates;
    const float d[3] = {10.0f, 1.0f, 1.0f};
    bool any = false;
    rates.set(d, nullptr, 0, &any);
    std::atomic<bool> stop{false};
    std::vector<std::thread> writers;
    for (uint32_t p = 1; p <= 4; ++p)
        writers.emplace_back([&, p] {
            for (uint32_t step = 1; !stop.load(std::memory_order_relaxed) && step < 200000; ++step) {
                ks::StepRec r;
                r.lo = step * 10, r.hi = step * 10 + 10, r.step = step, r.seq = 1, r.kind = KILN_ACTION_MELEE, r.rate = 10;
                st.step_of(p).store(r);
                ks::HandRec h;
                if (!st.hand_seq(p, false).load(&h)) h = ks::HandRec{};
                h.history.push(r.hi, hand_at(r.hi));
                h.step = step, h.seq = 1;
                st.hand_seq(p, false).store(h);
            }
        });
    uint64_t reads = 0, torn = 0;
    std::thread reader([&] {
        for (int i = 0; i < 20000; ++i)
            for (uint32_t p = 1; p <= 4; ++p) {
                ks::HandRec h;
                if (st.hand_seq(p, false).load(&h)) {
                    ++reads;
                    torn += h.history.size() && h.history.latest() != static_cast<int64_t>(h.step) * 10 + 10;
                }
            }
        stop = true;
    });
    reader.join();
    for (auto& w : writers) w.join();
    CHECK(reads > 0 && torn == 0);
    // impact_prepare's slices on workers: each takes its own impact's contacts at the same time
    for (uint32_t i = 0; i < 32; ++i) {
        ks::Contact c;
        c.impact = 7000 + i, c.target = 1;
        st.pending.add(c, 5);
    }
    std::atomic<uint32_t> taken{0};
    std::vector<std::thread> preps;
    for (uint32_t w = 0; w < 4; ++w)
        preps.emplace_back([&, w] {
            for (uint32_t i = w; i < 32; i += 4)
                st.pending.take(7000 + i, [&](const ks::Contact*, uint32_t n) { taken += n; });
        });
    for (auto& t : preps) t.join();
    CHECK(taken == 32 && st.pending.impacts() == 0);
}

// ---- cost: one server step at 10x with 4 players swinging (Kiln's part; the game's casts are fakes here) ----
static void cost() {
    std::vector<Game*> games;
    for (int i = 0; i < 4; ++i) games.push_back(new Game), games.back()->set_rate(10.0f);
    g_targets = {target_mid()};
    constexpr int kSwings = 20000;
    uint64_t casts = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int s = 0; s < kSwings; ++s) {
        const uint32_t base = 100 + s * 4;
        for (Game* g : games) {
            g->st->pending.clear();
            g->set_stream(0, 16);
            g->slots_row(base - 1, 0);
            g->clock(base, 0, 410 * kMs);
            g->slots_row(base, 410 * kMs);
            g->clock(base + 1, 410 * kMs, 820 * kMs);
            g_casts = 0;
            g->collide(base + 1, 410 * kMs, true);
            casts += g_casts;
            g->slots_row(base + 1, 820 * kMs);
            g->prepare(base + 1);
        }
    }
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / kSwings;
    std::printf("sampler: one 10x step with 4 swinging players (per player: 2 clock records, 3 hand captures, a collider "
                "update, a merge; %.1f fake casts in all): %.0f ns\n", static_cast<double>(casts) / kSwings, ns);
    CHECK(casts >= static_cast<uint64_t>(kSwings) * 4 * 4);
#if defined(__SANITIZE_THREAD__)
    const double bound = 5'000'000;  // TSan: correctness only
#else
    const double bound = 200'000;    // a generous bound for an ASan/UBSan build; the -O2 run prints the real figure
#endif
    CHECK(ns < bound);
    for (Game* g : games) delete g;
}

int main() {
    capture_sweep_merge();
    hands_by_name();
    sub_tick_swing();
    late_collider();
    capacity_full();
    dedupe_with_the_stream();
    switches();
    faults_and_bad_poses();
    writer_link();
    threads();
    cost();
    if (g_fail) {
        std::printf("sampler: %d check(s) failed\n", g_fail);
        return 1;
    }
    std::printf("sampler: all checks passed\n");
    return 0;
}
