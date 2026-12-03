// SPDX-License-Identifier: MIT
// The Gate's per-frame binder over kiln.world (lane G10; DESIGN 4.1, 4.2; owner decisions D3, Q4, Q6): the "frame" kind
// of kiln.gate (space FRAME, entity keys, the server world), its typed fields, the teleport action, and the notes of the
// old write paths. Game memory is touched only through the FrameWorld the production file (gate_frame.cpp) gives over
// kiln.world's component lookup, tracked writes and teleport; the host test (tests/gate_frame_test.cpp) gives a fake.
//
//  - reads: frame leases (kiln.gate frame_open / frame_component) go to kiln.world's component lookup through the frame
//    back-end (register_frame); the typed fields read CurrentTransform (position in metres from 32.32 fixed point,
//    scale) live on the world's thread;
//  - writes: a Gate write of a frame field is a tracked write of CurrentTransform (kiln.world's write program, inside the
//    next step, after the game's programs, marked for the save and replication): PENDING at the turn, then complete()
//    from the write's result in the next Pre (APPLIED with before/after, or REFUSED/DROPPED with a gate: token);
//  - holds: the kind's hold point is AFTER_PROGRAMS: kiln.world's Pre calls run_holds, and each hold write is a tracked
//    write that lands in the coming step after the game's programs (as kiln.items' refills);
//  - old paths (World.Write*, SetTransformScale, a native write_submit) keep their behaviour and are told to the Gate
//    with note() under the writer's owner for the typed fields they changed (owner rule of work-69, 11-28);
//  - a mod's declared ECS program is its write slot (Q6): its writes inside its update are applied by construction and
//    counted per program (frame[world].programSlots), never queued again;
//  - teleport is an action (kiln.world teleport): pending, its receipt the position reached.
// gate: binder frame (logic only: the FrameWorld's calls are the game access)
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <memory>
#include <string>
#include <vector>

#include "../../core/src/entity_stamp.h"
#include "../../core/src/gate_actions.h"
#include "services/kiln_registry.h"
#include "services/kiln_world.h"
#include "transform_layout.h"

namespace kw::gateframe {

// Frame generations reserve 0 for absent. Offset ALL game generations, not just 0: otherwise the first two
// lifetimes of one id alias, including the cached Spawn stamp. UINT32_MAX cannot be represented without wrapping;
// fail closed for that entity (after 2^32-1 generations), never reuse an old key or stamp-cache token.
inline uint32_t entity_generation(uint32_t raw) { return raw == UINT32_MAX ? 0u : raw + 1u; }

constexpr uint32_t kCurrentTransform = 0x027ac564u;  // FNV-1a("keen::ecs::CurrentTransform")
constexpr uint32_t kTransformSize = 52;              // position i64 x3 at 0, rotation float4 at 0x18, scale float3 at 0x28

// the kind's fields (kind-local indexes)
enum : uint32_t {
    kPosX = 0, kPosY, kPosZ,        // transform.position.x/y/z (metres)
    kScaleX, kScaleY, kScaleZ,      // transform.scale.x/y/z
    kProgramSlots,                  // programSlots (read-only list: the declared programs' write slots)
    kTrackedWrites,                 // trackedWrites (read-only list: the old paths' tracked writes per mod and component)
    kTeleport,                      // teleport (an action)
    kAiTarget = 9,                   // ai.target (owned creature target selection/preference)
    kFieldCount
};
enum : uint32_t { kActTeleport = 0, kActionCount };

inline bool is_value_field(uint32_t f) { return f <= kScaleZ; }

// The binder's share of kiln.world's tracked writes: the frame writes it keeps in the Gate's own tracked-write queue at once
// (writes.cpp g_gate_queue, run after the old paths' requests with what is left of an update: write_queue.h take_update).
// One update's worth (kWritePerUpdate, 512): that queue refuses past 4,096 open and answers a request without an entity
// generation DROPPED when 512 wait, so past the share the writes wait in the binder, in order, and go in as their results
// come back (carried over, never refused or dropped for room).
constexpr uint32_t kTrackedShare = 512;
constexpr size_t kBacklogMax = 65536;  // frame writes waiting in the binder (the Gate's per-world queue bound); past it gate:queue_full

// An unresolved field has no byte address; each position/scale field is gated independently.
inline int64_t field_offset(uint32_t f) {
    if (f <= kPosZ) return g_transform_source.position[f];
    if (f <= kScaleZ && g_transform_source.scale >= 0) return g_transform_source.scale + 4 * (f - kScaleX);
    return -1;
}

// one field of a CurrentTransform's bytes
inline bool field_get(const uint8_t* p, uint32_t size, uint32_t f, double* out) {
    const int64_t at = field_offset(f);
    if (!p || !out || !is_value_field(f) || !g_transform_source.fits(at, f <= kPosZ ? 8 : 4, size)) return false;
    if (f <= kPosZ) {
        int64_t v;
        std::memcpy(&v, p + at, 8);
        *out = static_cast<double>(v) / 4294967296.0;
    } else {
        float v;
        std::memcpy(&v, p + at, 4);
        *out = v;
    }
    return true;
}
inline bool field_set(uint8_t* p, uint32_t size, uint32_t f, double v) {
    const int64_t at = field_offset(f);
    if (!p || !is_value_field(f) || !std::isfinite(v) || !g_transform_source.fits(at, f <= kPosZ ? 8 : 4, size)) return false;
    if (f <= kPosZ) {
        const int64_t x = static_cast<int64_t>(std::llround(v * 4294967296.0));
        std::memcpy(p + at, &x, 8);
    } else {
        const float x = static_cast<float>(v);
        std::memcpy(p + at, &x, 4);
    }
    return true;
}

inline KilnContentValue fval(double v) {
    KilnContentValue c{};
    c.type = KILN_CV_FLOAT;
    c.f = v;
    return c;
}

// "e:4711" or "e:4711.3" -> a = id, b = generation (0: the entity alive under the id now); "e:4711.<serial>" -> b = a Kiln
// identity stamp (GateKey.Of(EntityRef)'s text: the entity while it carries that stamp, ../../core/src/entity_stamp.h)
inline bool parse_key(std::string_view t, KilnGateKey* out) {
    if (t == "world") {  // the kind's world-wide fields (programSlots)
        *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_WORLD, 0, 0};
        return true;
    }
    if (t.size() < 3 || t.substr(0, 2) != "e:") return false;
    uint64_t a = 0, b = 0;
    size_t i = 2;
    bool digits = false;
    for (; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i) a = a * 10 + static_cast<uint64_t>(t[i] - '0'), digits = true;
    if (!digits || a == 0 || a > 0xffffffffull) return false;
    if (i < t.size()) {
        if (t[i] != '.') return false;
        bool d2 = false;
        for (++i; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i) {
            const uint64_t d = static_cast<uint64_t>(t[i] - '0');
            if (b > (UINT64_MAX - d) / 10) return false;
            b = b * 10 + d, d2 = true;
        }
        const uint32_t place = kiln::entitystamp::place_of(b);
        if (!d2 || i != t.size() || (b > 0xffffffffull && place != kiln::entitystamp::kPlayers && place != kiln::entitystamp::kSpawn))
            return false;
    }
    *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, a, b};
    return true;
}
inline std::string key_text(const KilnGateKey& k) {
    if (k.kind == KILN_GATE_KEY_WORLD) return "world";
    char b[48];
    if (k.b) std::snprintf(b, sizeof b, "e:%llu.%llu", (unsigned long long)k.a, (unsigned long long)k.b);
    else std::snprintf(b, sizeof b, "e:%llu", (unsigned long long)k.a);
    return b;
}

using FrameFieldDoneFn = void (*)(const KilnGateResult* result, void* ctx);

struct FrameFieldOps {
    uint32_t field;
    void* user;
    KilnResult (*read)(void*, const KilnGateKey*, KilnContentValue*);
    // Prepare owned work, without mutating live components. Null work on success means metadata-only completion.
    KilnResult (*prepare)(void*, const KilnGateKey*, const KilnGateBindWrite*, const KilnGateBindEffect*,
                          void** work, KilnGateResult* out);
    KilnResult (*submit)(void*, void* work, FrameFieldDoneFn done, void* ctx);
    // False: outside the tracked-write update; submit instead.
    bool (*write_now)(void*, void* work, KilnGateResult* out);
    void (*destroy)(void*, void* work);
    // Any thread: epoch invalidation only, never game memory.
    void (*world_changing)(void*);
    KilnResult (*journal_json)(void*, const KilnGateKey*, char*, size_t, size_t*);
};

// Boot-time declaration state, retained for the later target backend; independent of transform availability.
struct AiTargetDeclaration {
    bool attempted = false;
    KilnResult result = KILN_ERR_UNAVAILABLE;
    static std::string refusal(KilnResult rc) {
        return "gate:unmapped: ai.target: kiln.world could not declare DynamicAggro and SelectedTargets for tracked writes (rc " +
               std::to_string(rc) + ")";
    }
    std::string reason = refusal(result);
    using DeclareFn = KilnResult(KILN_CALL*)(KilnOwner, KilnStr, const KilnStr*, uint32_t);
    bool run(KilnOwner owner, DeclareFn declare) {
        if (attempted) return false;
        attempted = true;
        const KilnStr names[] = {{"DynamicAggro", 12}, {"SelectedTargets", 15}};
        result = declare(owner, KilnStr{"kiln.world", 10}, names, 2);
        reason = result == KILN_OK ? std::string() : refusal(result);
        return true;
    }
};

// What the binder needs of kiln.world (gate_frame.cpp: the engine; the test: a fake). Every call on the world's thread
// unless it says otherwise.
struct FrameWorld {
    void* user = nullptr;
    // the entity's CurrentTransform bytes now (NULL: none); valid until the callback returns
    const uint8_t* (*transform)(void* user, uint32_t entity, uint32_t* size) = nullptr;
    // the entity id's generation now (0: no such entity); asked only of a key that names a generation
    uint32_t (*generation)(void* user, uint32_t entity) = nullptr;
    // does an entity live under the id now (cheap: the key "e:<id>" of any generation)
    bool (*exists)(void* user, uint32_t entity) = nullptr;
    // the Kiln identity stamp the entity carries now in `place` (../../core/src/entity_stamp.h: kPlayers, kSpawn; what
    // GateKey.Of(EntityRef) sends in b); false: none. Optional (none: a key with a stamp names nothing). World's thread
    bool (*stamp)(void* user, uint32_t entity, uint32_t place, uint64_t* out) = nullptr;
    // whether generation() is kiln.world's verified read now (a Spawn stamp is then asked once per generation, else at every
    // check). Optional (none: every check)
    bool (*generation_known)(void* user) = nullptr;
    // can CurrentTransform be written through tracked writes now? why: what is missing
    bool (*writable)(void* user, std::string* why) = nullptr;
    // a tracked read-modify-write of CurrentTransform (kiln.world write_submit with a change callback); the result
    // comes once through done (status KILN_WORLD_WRITE_*, the whole component before and after)
    KilnResult (*submit)(void* user, uint32_t entity, KilnWorldChangeFn change, KilnWorldWriteFn done, void* ctx) = nullptr;
    // inside kiln.world's write program (after the game's programs of the step): the same read-modify-write applied
    // now through the update's tracked path; false: not inside it (the caller submits instead). *status:
    // KILN_WORLD_WRITE_*
    bool (*write_now)(void* user, uint32_t entity, KilnWorldChangeFn change, void* ctx, uint32_t* status) = nullptr;
    // kiln.world teleport (the result once through its callback)
    KilnResult (*teleport)(void* user, const KilnTeleportRequest* r, uint64_t* id) = nullptr;
    // the declared programs' write slots as JSON (read_json of programSlots); any thread
    std::string (*slots_json)(void* user) = nullptr;
    // the old paths' tracked writes per (mod, component) as JSON (read_json of trackedWrites); any thread
    std::string (*tracked_json)(void* user) = nullptr;
    // a component of an entity: the frame back-end itself (kiln.gate's frame_component calls it straight, with `user`, no
    // hop through the binder: a frame read is the Gate's lease counter plus this lookup). world_kind: KILN_WORLD_*;
    // *out the component's memory (NULL and KILN_ERR_NOT_FOUND: none), *size (may be NULL) its bytes
    KilnResult(KILN_CALL* component)(void* user, uint32_t world_kind, KilnEntity entity, uint32_t hash, const void** out,
                                     uint32_t* size) = nullptr;
    std::vector<FrameFieldOps> value_fields;
    // a note of a Kiln service's own write is KEEP on removal (its service ends the claim itself): the Gate's set_removal
    // for (owner, field, key). Optional (none: the note's removal stays the Gate's default)
    KilnResult (*keep)(void* user, KilnOwner owner, uint32_t field, const KilnGateKey* key) = nullptr;
};

inline const KilnGateActionArg kTeleportArgs[] = {
    {{"to", 2}, KILN_GATE_ARG_VEC3, 0, 1, 0, {nullptr, 0}, {"the target in metres (x, y up, z); or spawnPoint", 49}},
    {{"spawnPoint", 10}, KILN_GATE_ARG_KEY, 0, 1, 0, {nullptr, 0}, {"an entity with PlayerSpawnPoint (altar, spire)", 46}},
    {{"yaw", 3}, KILN_GATE_ARG_NUMBER, 0, -360, 360, {nullptr, 0}, {"degrees about +Y to face", 24}},
    {{"findGround", 10}, KILN_GATE_ARG_BOOL, 0, 1, 0, {nullptr, 0}, {"the game's ground search (default true)", 39}},
    {{"checkpoint", 10}, KILN_GATE_ARG_BOOL, 0, 1, 0, {nullptr, 0}, {"players: a replication checkpoint too", 37}},
};
inline const KilnGateActionDesc kActions[] = {
    {sizeof(KilnGateActionDesc), kTeleport, {"teleport", 8},
     {"Moves an entity (player, creature, animal) through the game's own teleport: the target, or a spawn point's pads", 112},
     {R"({"position":"vec3","distance":"number","offTarget":"bool"})", 58}, kTeleportArgs, 5,
     KILN_GATE_ACTION_F_PENDING | KILN_GATE_ACTION_F_RECEIPT},
};

// The binder: one per process (the server world's frame kind).
class Binder {
public:
    explicit Binder(const FrameWorld& w, KilnResult declaration = KILN_OK, const std::string& declaration_reason = {})
        : w_(w), table_(kActions, kActionCount) {
        // Core adds the mapping token to descriptor reasons. Retain the declaration's explanation, not a second token.
        ai_target_reason_ = declaration_reason;
        constexpr char kUnmapped[] = "gate:unmapped: ";
        if (ai_target_reason_.rfind(kUnmapped, 0) == 0) ai_target_reason_.erase(0, sizeof(kUnmapped) - 1);
        if (declaration != KILN_OK && ai_target_reason_.empty()) {
            ai_target_reason_ = AiTargetDeclaration::refusal(declaration);
            ai_target_reason_.erase(0, sizeof(kUnmapped) - 1);
        }
        constexpr uint32_t kAll = (1u << KILN_GATE_PIN) | (1u << KILN_GATE_MIN) | (1u << KILN_GATE_MAX) | (1u << KILN_GATE_RANGE);
        static const char kPosWhy[] =
            "gate:unproven: a tracked write of CurrentTransform's position is not proven to move an entity on this build "
            "(the game's movement keeps its own); use the teleport action";
        auto fd = [](const char* name, uint32_t type, uint32_t holds, uint32_t flags, uint32_t mapping, double lo, double hi,
                     const char* why) {
            KilnGateFieldDesc d{};
            d.name = KilnStr{name, std::strlen(name)};
            d.type = type, d.applies = KILN_REGISTRY_APPLIES_NOW, d.holds = holds;
            d.cadence = holds ? KILN_GATE_CADENCE_STEP : KILN_GATE_CADENCE_DEFAULT;
            d.flags = flags, d.save = KILN_GATE_SAVE_SESSION, d.mapping = mapping, d.min = lo, d.max = hi;
            d.reason = why ? KilnStr{why, std::strlen(why)} : KilnStr{nullptr, 0};
            return d;
        };
        fields_ = {
            fd("transform.position.x", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_UNPROVEN, 1, 0, kPosWhy),
            fd("transform.position.y", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_UNPROVEN, 1, 0, kPosWhy),
            fd("transform.position.z", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_UNPROVEN, 1, 0, kPosWhy),
            // the scale's tracked write is World.SetTransformScale's (proven in dev.28, chapter 13b)
            fd("transform.scale.x", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_MAPPED, 1e-6, 1e6, nullptr),
            fd("transform.scale.y", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_MAPPED, 1e-6, 1e6, nullptr),
            fd("transform.scale.z", KILN_REGISTRY_TYPE_FLOAT, kAll, 0, KILN_REGISTRY_MAPPED, 1e-6, 1e6, nullptr),
            fd("programSlots", KILN_REGISTRY_TYPE_LIST, 0, KILN_GATE_F_READ_ONLY | KILN_GATE_F_LIST, KILN_REGISTRY_MAPPED, 1, 0, nullptr),
            fd("trackedWrites", KILN_REGISTRY_TYPE_LIST, 0, KILN_GATE_F_READ_ONLY | KILN_GATE_F_LIST, KILN_REGISTRY_MAPPED, 1, 0, nullptr),
            fd("teleport", KILN_REGISTRY_TYPE_INT, 0, KILN_GATE_F_ACTION, KILN_REGISTRY_MAPPED, 1, 0, nullptr),
            fd("ai.target", KILN_REGISTRY_TYPE_INT, 1u << KILN_GATE_PIN,
               KILN_GATE_FIELD_SET_ONLY | KILN_GATE_FIELD_OWNED_EFFECTS | KILN_GATE_F_HOLD_STEP_LIMIT,
               declaration == KILN_OK ? KILN_REGISTRY_MAPPED : KILN_REGISTRY_UNMAPPED, 0, 4294967295.0,
               declaration == KILN_OK ? nullptr : ai_target_reason_.c_str()),
        };
        desc_ = KilnGateKindDesc{};
        desc_.size = sizeof desc_;
        desc_.space = KILN_GATE_SPACE_FRAME;
        desc_.registry = KilnStr{"frame", 5};
        desc_.fields = fields_.data();
        desc_.field_count = kFieldCount;
        desc_.key_kind = KILN_GATE_KEY_ENTITY;
        desc_.world_kind = KILN_WORLD_SERVER;
        desc_.side = KILN_SIDE_SERVER;
        desc_.hold_point = KILN_GATE_POINT_AFTER_PROGRAMS;
        desc_.flags = KILN_GATE_KIND_NO_SAVE;
        desc_.user = this;
        desc_.resolve_key = &s_resolve_key;
        desc_.format_key = &s_format_key;
        desc_.key_alive = &s_key_alive;
        desc_.read = &s_read;
        desc_.read_json = &s_read_json;
        desc_.write = &s_write;
        desc_.owned_effect = &s_owned_effect;
        desc_.journal_json = &s_journal_json;
        desc_.action = &s_action;
        table_.on(kActTeleport, &s_teleport, this);
        backend_ = w_.component ? KilnGateFrameBackend{sizeof(KilnGateFrameBackend), 0, w_.user, w_.component}
                                : KilnGateFrameBackend{sizeof(KilnGateFrameBackend), 0, this, &s_no_component};
    }

    // register the kind, the frame back-end and the actions; false (with why) when the Gate is not there
    bool attach(const KilnGateInternalApi* gate, const KilnGateActionsInternalApi* actions, KilnOwner service, std::string* why) {
        if (!gate || gate->header.version != KILN_GATE_INTERNAL_VERSION || gate->kind_desc_size != sizeof(KilnGateKindDesc) ||
            gate->bind_write_size != sizeof(KilnGateBindWrite)) {
            if (why) *why = "kiln.internal.gate is not this build's";
            return false;
        }
        gate_ = gate;
        service_ = service;
        if (gate->register_kind(service, &desc_, &kind_, &first_) != KILN_OK) {
            if (why) *why = "the Gate did not take the frame kind";
            return false;
        }
        if (gate->register_frame(service, &backend_) != KILN_OK) {
            if (why) *why = "the Gate did not take the frame back-end";
            return false;
        }
        if (table_.attach(actions, service, desc_, first_) != KILN_OK && why) *why = "no actions catalog (teleport still runs)";
        return true;
    }

    uint32_t kind() const { return kind_; }
    uint32_t field(uint32_t local) const { return first_ ? first_ + local : 0; }
    const KilnGateKindDesc& desc() const { return desc_; }
    kiln::gate::actions::Table& table() { return table_; }

    ~Binder() {
        for (Pending* p : backlog_) delete p;
    }

    // Pre (kiln.world's, after its tracked writes' results came back, before the Gate's turn): the waiting frame writes
    // that fit the binder's share go to kiln.world, then the holds when the write program runs off the world's thread.
    void pre(uint64_t step) {
        pump();
        pre_holds(step);
    }
    // A new server world (kiln.world's writes_world_changing, on the thread that sets the world up): the waiting writes
    // name the old world's entities. They are dropped on the world's thread, before the binder touches its backlog again
    void world_changing() {
        world_changes_.fetch_add(1, std::memory_order_acq_rel);
        stamps_.clear();
        for (const auto& extra : w_.value_fields)
            if (extra.world_changing) extra.world_changing(extra.user);
    }
    size_t waiting() const { return backlog_.size(); }
    uint32_t inflight() const { return inflight_; }

private:
    void settle_world() {
        const uint64_t n = world_changes_.load(std::memory_order_acquire);
        if (n == seen_world_) return;
        seen_world_ = n;
        std::deque<Pending*> gone;
        gone.swap(backlog_);  // (the ones in kiln.world's queue: its drop_stale answers them, s_done frees their share)
        for (Pending* p : gone) {
            if (p->ticket && gate_) {
                KilnGateResult g{};
                g.size = sizeof g;
                g.ticket = p->ticket;
                g.step = p->step;
                g.field = field(p->field);
                refuse(&g, KILN_GATE_DROPPED, "gate:stale_key: " + key_text(p->key) + ": the server world changed before it ran");
                gate_->complete(p->ticket, &g);
            }
            delete p;
        }
    }

public:

    // The AFTER_PROGRAMS hold point: kiln.world's write program calls it in every update, after the game's programs of
    // the step; each hold that the game moved is written back there and then (write_now). KILN_ERR_WRONG_THREAD: the
    // program runs off the world's thread (a client host's worker): the holds are checked from Pre instead (pre_holds),
    // one step behind a game that writes the field every step.
    KilnResult after_programs(uint64_t step) {
        if (!gate_ || !kind_) return KILN_ERR_UNAVAILABLE;
        const KilnResult rc = gate_->run_holds(kind_, step);
        if (rc == KILN_ERR_WRONG_THREAD) pre_fallback_.store(true, std::memory_order_relaxed);
        return rc;
    }
    void pre_holds(uint64_t step) {  // (pre() calls it)
        if (gate_ && kind_ && pre_fallback_.load(std::memory_order_relaxed)) gate_->run_holds(kind_, step);
    }
    bool pre_fallback() const { return pre_fallback_.load(std::memory_order_relaxed); }

    // An old path's tracked write of CurrentTransform finished (World.Write*, SetTransformScale, write_submit of a mod):
    // the typed fields it changed are told to the Gate under the writer's owner (one ONCE note per field that changed).
    // offset/length: the bytes of the component the write named (before and after hold those bytes only)
    void note_old_write(KilnOwner owner, uint32_t entity, uint32_t offset, const uint8_t* before, const uint8_t* after,
                        uint32_t length, std::string_view source) {
        if (!gate_ || !first_ || !owner || owner == service_ || !before || !after || !length) return;
        const KilnGateKey key{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, entity, 0};
        uint8_t wb[kTransformSize] = {}, wa[kTransformSize] = {};
        for (uint32_t f = kPosX; f <= kScaleZ; ++f) {
            const int64_t field_at = field_offset(f);
            const uint32_t n = f <= kPosZ ? 8 : 4;
            if (!g_transform_source.fits(field_at, n, kTransformSize)) continue;
            const uint32_t at = static_cast<uint32_t>(field_at);
            if (at < offset || at + n > offset + length) continue;  // the write did not name this field's bytes
            std::memcpy(wb + at, before + (at - offset), n);
            std::memcpy(wa + at, after + (at - offset), n);
            double b = 0, a = 0;
            field_get(wb, kTransformSize, f, &b);
            field_get(wa, kTransformSize, f, &a);
            if (b == a) continue;
            const KilnContentValue vb = fval(b), va = fval(a);
            gate_->note(owner, first_ + f, &key, &vb, &va, KILN_GATE_ONCE, KilnStr{source.data(), source.size()});
            notes_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    // An old path's teleport (World.Teleport, kiln.world teleport() of a mod): recorded as a noted action of its mod
    void note_old_teleport(KilnOwner owner, const KilnTeleportRequest& r, uint64_t step, std::string_view source) {
        if (!owner || owner == service_) return;
        char args[160];
        if (r.spawn_point) std::snprintf(args, sizeof args, R"({"spawnPoint":"e:%u"})", r.spawn_point);
        else std::snprintf(args, sizeof args, R"({"to":[%.17g,%.17g,%.17g]})", r.target.x, r.target.y, r.target.z);
        const KilnGateKey key{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, r.entity, 0};
        table_.noted(owner, kActTeleport, key, step, args, {}, source);
    }
    // Kiln's own writers of a typed frame field (kiln.internal.world.aitarget: kiln.combat's shelter): the change one of
    // their binder-internal operations applied, told under the claim's owner as a ONCE note of the field (the cell of
    // "e:<entity>"), removal KEEP: its service ends the claim itself, and an ended claim restores nothing. Any thread.
    void note_owned(uint32_t local, KilnOwner owner, uint32_t entity, const KilnContentValue& before,
                    const KilnContentValue& after, std::string_view source) {
        if (!gate_ || !first_ || !owner || owner == service_) return;
        const KilnGateKey key{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, entity, 0};
        if (gate_->note(owner, first_ + local, &key, &before, &after, KILN_GATE_ONCE, KilnStr{source.data(), source.size()}) != KILN_OK)
            return;
        if (w_.keep) w_.keep(w_.user, owner, first_ + local, &key);
        notes_.fetch_add(1, std::memory_order_relaxed);
    }
    // Kiln's own writers: prepared binder-internal work of a typed field (its backend's, e.g. a forget) runs through the
    // same backlog, share and per-cell order as a Gate write of the cell "e:<entity>", without a ticket (the backend
    // reports what applied). World thread. The work is the binder's from here on (run, queued, or destroyed).
    KilnResult internal(uint32_t local, const KilnGateKey& key, void* work) {
        const FrameFieldOps* extra = field_ops(local);
        if (!work) return KILN_ERR_INVALID_ARGUMENT;
        if (!extra || !extra->submit || !extra->destroy) {
            if (extra && extra->destroy) extra->destroy(extra->user, work);
            return KILN_ERR_UNAVAILABLE;
        }
        settle_world();
        std::unique_ptr<Pending> p(new Pending{this, local, 0, 0, 0, key, 0, 0, extra, work});
        if (!cell_waiting(*p)) {
            KilnGateResult now{};
            now.size = sizeof now;
            if (extra->write_now && extra->write_now(extra->user, p->work, &now)) {
                writes_.fetch_add(1, std::memory_order_relaxed);
                return KILN_OK;
            }
        }
        KilnGateResult out{};
        out.size = sizeof out;
        enqueue(p.release(), &out);
        return out.outcome == KILN_GATE_REFUSED ? KILN_ERR_BUFFER_TOO_SMALL : KILN_OK;
    }
    uint64_t notes() const { return notes_.load(std::memory_order_relaxed); }
    uint64_t gate_writes() const { return writes_.load(std::memory_order_relaxed); }

private:
    struct Pending {
        Binder* self;
        uint32_t field;
        double value;
        uint64_t ticket, step;
        KilnGateKey key;
        KilnOwner owner;
        uint32_t gen;  // the generation the key named (0: any)
        const FrameFieldOps* extra = nullptr;
        void* work = nullptr;
        ~Pending() { if (extra && work && extra->destroy) extra->destroy(extra->user, work); }
    };
    struct Teleport {
        Binder* self;
        uint64_t ticket, step;
        KilnOwner owner;
        KilnGateKey key;
    };

    static Binder* me(void* u) { return static_cast<Binder*>(u); }

    static KilnResult KILN_CALL s_resolve_key(void*, KilnStr t, KilnGateKey* out) {
        return parse_key(std::string_view(t.ptr ? t.ptr : "", t.len), out) ? KILN_OK : KILN_ERR_NOT_FOUND;
    }
    static KilnResult KILN_CALL s_format_key(void*, const KilnGateKey* k, char* buf, size_t cap, size_t* len) {
        const std::string s = key_text(*k);
        if (len) *len = s.size();
        if (!cap) return KILN_ERR_BUFFER_TOO_SMALL;
        std::snprintf(buf, cap, "%s", s.c_str());
        return s.size() < cap ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
    }
    bool alive(const KilnGateKey& k) const {
        if (k.kind == KILN_GATE_KEY_WORLD) return true;
        if (k.a == 0 || k.a > 0xffffffffull) return false;
        if (k.b == 0 && w_.exists) return w_.exists(w_.user, static_cast<uint32_t>(k.a));
        if (!w_.generation) return false;
        const uint32_t e = static_cast<uint32_t>(k.a);
        const uint32_t g = w_.generation(w_.user, e);
        if (g == 0) return false;
        if (k.b <= 0xffffffffull) return k.b == 0 || g == k.b;
        // a Kiln identity stamp (GateKey.Of(EntityRef)): the entity's while it carries it now (fix-entityref-key)
        if (!w_.stamp) return false;
        const uint32_t keep = w_.generation_known && w_.generation_known(w_.user) ? g : 0;
        return stamps_.matches(e, keep, k.b, [this](uint32_t x, uint32_t place, uint64_t* out) { return w_.stamp(w_.user, x, place, out); });
    }
    // can CurrentTransform be written now: asked once per step (the turn writes many fields in one step)
    bool writable(uint64_t step, std::string* why) {
        if (step != writable_step_ || !step) {
            writable_step_ = step;
            writable_why_.clear();
            writable_ok_ = w_.writable(w_.user, &writable_why_);
        }
        if (!writable_ok_ && why) *why = writable_why_;
        return writable_ok_;
    }
    static int32_t KILN_CALL s_key_alive(void* u, const KilnGateKey* k) { return k && me(u)->alive(*k) ? 1 : 0; }

    const FrameFieldOps* field_ops(uint32_t field) const {
        for (const auto& extra : w_.value_fields) if (extra.field == field) return &extra;
        return nullptr;
    }
    static KilnResult KILN_CALL s_read(void* u, const KilnGateKey* k, uint32_t f, KilnContentValue* out) {
        Binder* b = me(u);
        if (!k || !out) return KILN_ERR_INVALID_ARGUMENT;
        if (!is_value_field(f)) {
            const auto* extra = b->field_ops(f);
            if (!extra) return KILN_ERR_INVALID_ARGUMENT;
            if (k->kind != KILN_GATE_KEY_ENTITY || !b->alive(*k)) return KILN_ERR_NOT_FOUND;
            return extra->read ? extra->read(extra->user, k, out) : KILN_ERR_UNAVAILABLE;
        }
        if (!g_transform_source.fits(field_offset(f), f <= kPosZ ? 8 : 4, kTransformSize)) return KILN_ERR_UNAVAILABLE;
        if (k->kind != KILN_GATE_KEY_ENTITY || !b->alive(*k)) return KILN_ERR_NOT_FOUND;
        uint32_t size = 0;
        const uint8_t* p = b->w_.transform(b->w_.user, static_cast<uint32_t>(k->a), &size);
        double v = 0;
        if (!field_get(p, size, f, &v)) return KILN_ERR_NOT_FOUND;
        *out = fval(v);
        return KILN_OK;
    }
    static KilnResult KILN_CALL s_read_json(void* u, const KilnGateKey*, uint32_t f, char* buf, size_t cap, size_t* len) {
        Binder* b = me(u);
        const auto fn = f == kProgramSlots ? b->w_.slots_json : f == kTrackedWrites ? b->w_.tracked_json : nullptr;
        if (!fn) return KILN_ERR_NOT_FOUND;
        const std::string s = fn(b->w_.user);
        if (len) *len = s.size();
        if (!cap) return KILN_ERR_BUFFER_TOO_SMALL;
        std::snprintf(buf, cap, "%s", s.c_str());
        return s.size() < cap ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
    }

    static void refuse(KilnGateResult* out, uint32_t outcome, const std::string& why) {
        out->outcome = outcome;
        std::snprintf(out->reason, sizeof out->reason, "%s", why.c_str());
    }

    static KilnResult KILN_CALL s_owned_effect(void* u, const KilnGateKey* k, const KilnGateBindWrite* w,
                                              const KilnGateBindEffect* effect, KilnGateResult* out) {
        if (!k || !w || !effect || !out) return KILN_ERR_INVALID_ARGUMENT;
        return me(u)->write_extra(k, w, effect, out);
    }
    static KilnResult KILN_CALL s_journal_json(void* u, const KilnGateKey* key, uint32_t field,
                                              char* buf, size_t cap, size_t* len) {
        const auto* extra = me(u)->field_ops(field);
        return extra && extra->journal_json ? extra->journal_json(extra->user, key, buf, cap, len) : KILN_ERR_NOT_FOUND;
    }
    KilnResult write_extra(const KilnGateKey* key, const KilnGateBindWrite* w, const KilnGateBindEffect* effect,
                          KilnGateResult* out) {
        const auto* extra = field_ops(w->field);
        if (!extra || !extra->prepare || !extra->destroy)
            return refuse(out, KILN_GATE_REFUSED, "gate:read_only: not a writable frame field"), KILN_OK;
        if (w->bind != KILN_GATE_BIND_ONCE && w->bind != KILN_GATE_BIND_HOLD && w->bind != KILN_GATE_BIND_REVERT)
            return refuse(out, KILN_GATE_REFUSED, "gate:read_only: a frame field takes values (no layers, no inline holds)"), KILN_OK;
        const bool no_memory = effect && (effect->flags & KILN_GATE_EFFECT_F_NO_MEMORY);
        if (key->kind != KILN_GATE_KEY_ENTITY || (!no_memory && !alive(*key)))
            return refuse(out, KILN_GATE_DROPPED, "gate:stale_key: " + key_text(*key) + " names no entity now"), KILN_OK;
        // NO_MEMORY can arrive at a world boundary: backend metadata only, never drain the world-thread backlog here.
        if (!no_memory) settle_world();
        std::unique_ptr<Pending> p(new Pending{this, w->field, 0, w->ticket, w->step, *key, w->owner,
                                               static_cast<uint32_t>(key->b), extra, nullptr});
        const KilnResult rc = extra->prepare(extra->user, key, w, effect, &p->work, out);
        if (rc != KILN_OK) {
            if (out->outcome != KILN_GATE_REFUSED && out->outcome != KILN_GATE_DROPPED)
                refuse(out, KILN_GATE_REFUSED, "gate:refused: frame field preparation failed (rc " + std::to_string(rc) + ")");
            return KILN_OK;
        }
        if (!p->work || out->outcome == KILN_GATE_REFUSED || out->outcome == KILN_GATE_DROPPED) return KILN_OK;
        if (no_memory)
            return refuse(out, KILN_GATE_REFUSED, "gate:refused: frame invalidation cannot queue memory work"), KILN_OK;
        // A newer revision must not run ahead of this cell's work still waiting for tracked-queue room.
        // Other cells keep their synchronous path; this cell joins the shared FIFO until its older work runs.
        if (!cell_waiting(*p) && extra->write_now && extra->write_now(extra->user, p->work, out)) {
            writes_.fetch_add(1, std::memory_order_relaxed);
            return KILN_OK;
        }
        return enqueue(p.release(), out);
    }

    // The cell still has older work waiting. All ai.target keys of one creature (internal b=0, generation, stamp)
    // name the same physical selection/timer; other frame fields retain their original keyed-cell scheduling.
    bool cell_waiting(const Pending& p) const {
        for (const Pending* waiting : backlog_)
            if (waiting->field == p.field && waiting->key.kind == p.key.kind && waiting->key.a == p.key.a &&
                (p.field == kAiTarget || waiting->key.b == p.key.b))
                return true;
        return false;
    }

    // ONCE (the turn's composed value), HOLD (a hold re-applied), REVERT (a removal): one tracked write of the field
    static KilnResult KILN_CALL s_write(void* u, const KilnGateKey* k, const KilnGateBindWrite* w, KilnGateResult* out) {
        Binder* b = me(u);
        if (!k || !w || !out) return KILN_ERR_INVALID_ARGUMENT;
        if (!is_value_field(w->field)) return b->write_extra(k, w, nullptr, out);
        if (!g_transform_source.fits(field_offset(w->field), w->field <= kPosZ ? 8 : 4, kTransformSize))
            return refuse(out, KILN_GATE_REFUSED, "gate:unmapped: transform field is not reflected on this build"), KILN_OK;
        if (w->bind != KILN_GATE_BIND_ONCE && w->bind != KILN_GATE_BIND_HOLD && w->bind != KILN_GATE_BIND_REVERT)
            return refuse(out, KILN_GATE_REFUSED, "gate:read_only: a frame field takes values (no layers, no inline holds)"), KILN_OK;
        if (k->kind != KILN_GATE_KEY_ENTITY) return refuse(out, KILN_GATE_REFUSED, "gate:no_key: a frame value is an entity's (e:<id>)"), KILN_OK;
        // the key's liveness is the core's (key_alive before every write); the tracked write checks the entity again
        std::string why;
        if (!b->writable(w->step, &why)) return refuse(out, KILN_GATE_REFUSED, "gate:unmapped: " + why), KILN_OK;
        const double v = w->value.type == KILN_CV_FLOAT || w->value.type == KILN_CV_TIME ? w->value.f : static_cast<double>(w->value.i);
        // inside the write program (a hold re-applied at the after-programs point): written now
        if (!w->ticket && b->w_.write_now) {
            Pending now{b, w->field, v, 0, w->step, *k, w->owner, static_cast<uint32_t>(k->b)};
            uint32_t status = 0;
            if (b->w_.write_now(b->w_.user, static_cast<uint32_t>(k->a), &s_change, &now, &status)) {
                b->writes_.fetch_add(1, std::memory_order_relaxed);
                if (status == KILN_WORLD_WRITE_DONE || status == KILN_WORLD_WRITE_UNCHANGED || status == KILN_WORLD_WRITE_REFUSED)
                    out->outcome = KILN_GATE_APPLIED;  // REFUSED here: the change found the value already there
                else
                    refuse(out, KILN_GATE_REFUSED, "gate:refused: the tracked write did not run (status " + std::to_string(status) + ")");
                return KILN_OK;
            }
        }
        auto* p = new Pending{b, w->field, v, w->ticket, w->step, *k, w->owner, static_cast<uint32_t>(k->b)};
        return b->enqueue(p, out);
    }
    // Both field kinds use exactly the same backlog, share and FIFO.
    KilnResult enqueue(Pending* p, KilnGateResult* out) {
        const uint64_t ticket = p->ticket;
        // in order behind writes that wait for room, and within the binder's share of kiln.world's tracked writes
        settle_world();
        KilnResult rc = KILN_ERR_BUFFER_TOO_SMALL;
        if (backlog_.empty() && inflight_ < kTrackedShare) rc = submit(p);
        if (rc == KILN_ERR_BUFFER_TOO_SMALL) {
            if (backlog_.size() >= kBacklogMax) {
                delete p;
                return refuse(out, KILN_GATE_REFUSED, "gate:queue_full: 65,536 frame writes wait for kiln.world's tracked writes"), KILN_OK;
            }
            backlog_.push_back(p);
        } else if (rc != KILN_OK) {
            delete p;
            return refuse(out, KILN_GATE_REFUSED, "gate:refused: kiln.world took no tracked write now (rc " + std::to_string(rc) + ")"), KILN_OK;
        }
        // a write with a ticket answers when the write ran (a later Pre); a hold's or a removal's own has none
        out->outcome = ticket ? KILN_GATE_PENDING : KILN_GATE_APPLIED;
        return KILN_OK;
    }
    // one tracked write to kiln.world (world thread); KILN_ERR_BUFFER_TOO_SMALL: no room now (it stays the caller's)
    KilnResult submit(Pending* p) {
        if (p->extra) {
            const auto* extra = p->extra;
            if (!extra->submit) return KILN_ERR_UNAVAILABLE;
            // Count before submission: an additional backend may deliver its typed receipt inline.
            ++inflight_;
            const KilnResult rc = extra->submit(extra->user, p->work, &s_field_done, p);
            if (rc != KILN_OK) --inflight_;
            else writes_.fetch_add(1, std::memory_order_relaxed);
            return rc;
        }
        const KilnResult rc = w_.submit(w_.user, static_cast<uint32_t>(p->key.a), &s_change, &s_done, p);
        if (rc == KILN_OK) {
            ++inflight_;
            writes_.fetch_add(1, std::memory_order_relaxed);
        }
        return rc;
    }
    // the waiting writes, oldest first, while the share has room (Pre, after the results freed it)
    void pump() {
        settle_world();
        while (!backlog_.empty() && inflight_ < kTrackedShare) {
            Pending* p = backlog_.front();
            const KilnResult rc = submit(p);
            if (rc == KILN_ERR_BUFFER_TOO_SMALL) return;  // kiln.world is full (other writers): the next Pre
            backlog_.pop_front();
            if (rc == KILN_OK) continue;
            if (p->ticket && gate_) {
                KilnGateResult g{};
                g.size = sizeof g;
                g.ticket = p->ticket;
                g.step = p->step;
                g.field = field(p->field);
                refuse(&g, KILN_GATE_REFUSED, "gate:refused: kiln.world took no tracked write now (rc " + std::to_string(rc) + ")");
                gate_->complete(p->ticket, &g);
            }
            delete p;
        }
    }
    // inside kiln.world's write program (maybe a worker thread): the component's copy only
    static bool KILN_CALL s_change(KilnEntity, void* data, uint32_t size, void* user) {
        auto* p = static_cast<Pending*>(user);
        double now = 0;
        if (!field_get(static_cast<const uint8_t*>(data), size, p->field, &now)) return false;
        if (now == p->value) return false;  // nothing to change (UNCHANGED/REFUSED is answered APPLIED below)
        return field_set(static_cast<uint8_t*>(data), size, p->field, p->value);
    }
    // the tracked write's result: once, on the tick thread in Pre
    static void KILN_CALL s_done(const KilnWorldWriteResult* r, void* user) {
        auto* p = static_cast<Pending*>(user);
        Binder* b = p->self;
        if (b->inflight_) --b->inflight_;
        if (p->ticket && b->gate_) {
            KilnGateResult g{};
            g.size = sizeof g;
            g.ticket = p->ticket;
            g.step = p->step;
            g.field = b->field(p->field);
            double vb = 0, va = 0;
            const bool read = r && r->before && r->after && r->length >= kTransformSize;
            if (read) {
                field_get(static_cast<const uint8_t*>(r->before), r->length, p->field, &vb);
                field_get(static_cast<const uint8_t*>(r->after), r->length, p->field, &va);
                g.before = fval(vb), g.after = fval(va);
            }
            const uint32_t st = r ? r->status : static_cast<uint32_t>(KILN_WORLD_WRITE_DROPPED);
            const std::string why = r && r->reason.len ? std::string(r->reason.ptr, r->reason.len) : std::string();
            if (st == KILN_WORLD_WRITE_DONE || st == KILN_WORLD_WRITE_UNCHANGED ||
                (st == KILN_WORLD_WRITE_REFUSED && read && va == p->value)) {
                g.outcome = KILN_GATE_APPLIED;
                if (!read) g.after = fval(p->value);
            } else if (st == KILN_WORLD_WRITE_NO_COMPONENT || st == KILN_WORLD_WRITE_DROPPED) {
                refuse(&g, KILN_GATE_DROPPED, "gate:stale_key: " + key_text(p->key) + ": " + why);
            } else if (st == KILN_WORLD_WRITE_NOT_DECLARED) {
                refuse(&g, KILN_GATE_REFUSED, "gate:unmapped: " + why);
            } else {
                refuse(&g, KILN_GATE_REFUSED, "gate:refused: the tracked write did not run (" + why + ")");
            }
            b->gate_->complete(p->ticket, &g);
        }
        delete p;
    }

    // Extra fields deliver typed Gate receipts, not whole CurrentTransform bytes. Never pass identity through double.
    static void s_field_done(const KilnGateResult* result, void* user) {
        auto* p = static_cast<Pending*>(user);
        Binder* b = p->self;
        if (b->inflight_) --b->inflight_;
        if (p->ticket && b->gate_) {
            KilnGateResult g{};
            if (result) g = *result;
            else refuse(&g, KILN_GATE_DROPPED, "gate:stale_key: the frame field work was dropped");
            g.size = sizeof g, g.ticket = p->ticket, g.step = p->step, g.field = b->field(p->field);
            b->gate_->complete(p->ticket, &g);
        }
        delete p;
    }

    static KilnResult KILN_CALL s_action(void* u, const KilnGateKey* k, const KilnGateBindWrite* w, KilnGateResult* out) {
        return me(u)->table_.dispatch(k, w, out);
    }
    static void s_teleport(void* u, kiln::gate::actions::Call& c) {
        Binder* b = me(u);
        if (!b->alive(c.key)) return c.drop("gate:stale_key: " + key_text(c.key) + " names no entity now");
        KilnTeleportRequest r{};
        r.size = sizeof r;
        r.entity = static_cast<KilnEntity>(c.key.a);
        if (c.args.has("spawnPoint")) {
            KilnGateKey sp{};
            if (!parse_key(c.args.text("spawnPoint"), &sp)) return c.refuse("gate:range: teleport: \"spawnPoint\" is an entity key (e:<id>)");
            r.spawn_point = static_cast<KilnEntity>(sp.a);
        } else if (c.args.has("to")) {
            const auto v = c.args.vec3("to");
            r.target = KilnVec3{v.x, v.y, v.z};
            if (v.x < -1000 || v.x > 12000 || v.z < -1000 || v.z > 12000 || v.y < -1000 || v.y > 5000)
                return c.refuse("gate:range: teleport: \"to\" is inside the world (x, z -1000..12000, y -1000..5000)");
        } else {
            return c.refuse("gate:range: teleport: \"to\" or \"spawnPoint\" is required");
        }
        if (c.args.flag("findGround", true)) r.flags |= KILN_TELEPORT_FIND_GROUND;
        if (c.args.flag("checkpoint")) r.flags |= KILN_TELEPORT_CHECKPOINT;
        if (c.args.has("yaw")) r.flags |= KILN_TELEPORT_FACE_YAW, r.yaw_deg = static_cast<float>(c.args.number("yaw"));
        auto* t = new Teleport{b, c.w.ticket, c.w.step, c.w.owner, c.key};
        r.callback = &s_teleported;
        r.user = t;
        uint64_t id = 0;
        const KilnResult rc = b->w_.teleport(b->w_.user, &r, &id);
        if (rc != KILN_OK) {
            delete t;
            return c.refuse("gate:refused: kiln.world took no teleport now (rc " + std::to_string(rc) + ")");
        }
        c.pending();
    }
    static void KILN_CALL s_teleported(const KilnTeleportResult* r, void* user) {
        auto* t = static_cast<Teleport*>(user);
        Binder* b = t->self;
        if (t->ticket && b->gate_) {
            char receipt[200] = "";
            std::string reason;
            uint32_t outcome = KILN_GATE_APPLIED;
            if (r && r->status == KILN_TELEPORT_MOVED) {
                std::snprintf(receipt, sizeof receipt, R"({"position":[%.6f,%.6f,%.6f],"distance":%.3f,"offTarget":%s})",
                              r->position.x, r->position.y, r->position.z, r->distance,
                              (r->flags & KILN_TELEPORT_OFF_TARGET) ? "true" : "false");
            } else {
                outcome = KILN_GATE_REFUSED;
                reason = "gate:refused: teleport: " + (r && r->reason.len ? std::string(r->reason.ptr, r->reason.len) : std::string("failed"));
            }
            b->table_.complete(b->gate_, t->ticket, kActTeleport, t->owner, t->key, t->step + (r ? r->steps : 0), outcome, receipt, reason);
        }
        delete t;
    }

    static KilnResult KILN_CALL s_no_component(void*, uint32_t, KilnEntity, uint32_t, const void** out, uint32_t* size) {
        *out = nullptr;
        if (size) *size = 0;
        return KILN_ERR_UNAVAILABLE;
    }

    FrameWorld w_;
    kiln::gate::actions::Table table_;
    std::string ai_target_reason_;  // descriptor storage: must outlive registration
    std::vector<KilnGateFieldDesc> fields_;
    KilnGateKindDesc desc_{};
    KilnGateFrameBackend backend_{};
    const KilnGateInternalApi* gate_ = nullptr;
    KilnOwner service_ = 0;
    uint32_t kind_ = 0, first_ = 0;
    std::atomic<uint64_t> notes_{0}, writes_{0};
    std::atomic<bool> pre_fallback_{false};
    uint64_t writable_step_ = 0;  // the world thread's (the turn and the hold point)
    std::deque<Pending*> backlog_;  // frame writes waiting for room in kiln.world's tracked writes (world thread)
    uint32_t inflight_ = 0;         // the binder's tracked writes not yet answered (world thread)
    std::atomic<uint64_t> world_changes_{0};  // new server worlds (any thread); seen_world_: the backlog's (world thread)
    mutable kiln::entitystamp::Checker stamps_;  // stamped keys' matches (any thread: its own leaf mutex)
    uint64_t seen_world_ = 0;
    bool writable_ok_ = false;
    std::string writable_why_;
};

}  // namespace kw::gateframe
