// SPDX-License-Identifier: MIT
// The Gate's per-frame binder in kiln.world (lane G10; gate_frame.h has the logic and the rules): the production
// FrameWorld over kiln.world's component lookup (entities.cpp), tracked writes (writes.cpp), teleport (teleport.cpp) and
// the declared programs' write slots (programs.cpp), registered with kiln.internal.gate at on_ready.
// gate: binder frame (the Gate's frame back-end, the frame kind and the teleport action over kiln.world)
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "gate_frame.h"
#include "gate_ai_target.h"
#include "transform_layout.h"
#include "world_internal.h"

namespace kw {
namespace {

gateframe::AiTargetDeclaration g_ai_target_declaration;
std::unique_ptr<gatetarget::Backend> g_ai_target;  // copied ops stay alive until after the binder is destroyed
std::unique_ptr<gateframe::Binder> g_binder;

const uint8_t* f_transform(void*, uint32_t entity, uint32_t* size) {
    return static_cast<const uint8_t*>(component(entity, kCurrentTransformHash, size));
}
// the entity id's generation (kiln.world's verified reads); without them, 1 for an entity that exists now
uint32_t f_generation(void*, uint32_t entity) {
    if (!entity) return 0;
    if (ecs_prod_available()) {
        KilnObjectRef ref{};
        ref.size = sizeof ref;
        if (t_entity_open(g_owner, 0, KILN_WORLD_SERVER, 0, entity, &ref) == KILN_OK) return ref.generation ? ref.generation : 1;
        return 0;
    }
    return exists(entity) ? 1 : 0;
}
bool f_exists(void*, uint32_t entity) { return exists(entity); }
// the Kiln identity stamp an entity carries now (GateKey.Of(EntityRef)'s keys: kiln.players' session, kiln.spawn's SpawnTime
// or tracker serial; core/src/entity_stamp.h), and whether f_generation is the verified read (a stamp asked once per generation)
kiln::entitystamp::Source g_stamps;
bool f_stamp(void*, uint32_t entity, uint32_t place, uint64_t* out) { return g_stamps.now(entity, place, out); }
bool f_generation_known(void*) { return ecs_prod_available(); }
bool f_writable(void*, std::string* why) {
    KilnWorldWriteInfo info{};
    info.size = sizeof info;
    if (write_info(KilnStr{nullptr, 0}, kCurrentTransformHash, &info) == KILN_OK && info.state == KILN_WORLD_WRITES_READY) return true;
    if (why)
        *why = info.state == KILN_WORLD_WRITES_PENDING ? "the write program waits for a server world"
               : info.state == KILN_WORLD_WRITES_OFF   ? "tracked writes are off on this build"
                                                        : "no loaded mod lists CurrentTransform in its kiln.mod.json \"writes\" "
                                                          "(the frame fields are tracked writes of it)";
    return false;
}
KilnResult f_submit(void*, uint32_t entity, KilnWorldChangeFn change, KilnWorldWriteFn done, void* ctx) {
    KilnWorldWriteRequest r{};
    r.size = sizeof r;
    r.entity = entity;
    r.component = kCurrentTransformHash;
    r.change = change;
    r.callback = done;
    r.user = ctx;
    uint64_t ticket = 0;
    return gate_write_submit(&r, &ticket);  // the Gate's own queue: old paths keep their places (writes.cpp)
}
bool f_write_now(void*, uint32_t entity, KilnWorldChangeFn change, void* ctx, uint32_t* status) {
    return writes_now(entity, kCurrentTransformHash, change, ctx, status);
}
KilnResult f_teleport(void*, const KilnTeleportRequest* r, uint64_t* id) { return teleport(g_owner, r, id); }
// [{"program", "mod", "who", "writes", "updates", "state"}]: who is the Gate's label of the program's owner
const KilnGateInternalApi* g_gate = nullptr;
std::string jq(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o + "\"";
}
std::string f_slots(void*) {
    std::string j = "[";
    bool first = true;
    for (const ProgramSlotRow& r : programs_slots()) {
        KilnGateOwnerInfo info{};
        info.size = sizeof info;
        const bool known = g_gate && g_gate->owner_info(r.owner, &info) != KILN_ERR_INVALID_ARGUMENT && info.label[0];
        if (!first) j += ',';
        first = false;
        j += "{\"program\":" + jq(r.program) + ",\"mod\":" + jq(r.mod) + ",\"who\":" + jq(known ? info.label : "") +
             ",\"writes\":" + std::to_string(r.writes) + ",\"updates\":" + std::to_string(r.updates) +
             ",\"state\":" + std::to_string(r.state) + "}";
    }
    return j + "]";
}
// the frame back-end (registered as it is: a frame read costs the lease's counter and this lookup)
KilnResult KILN_CALL f_component(void*, uint32_t world_kind, KilnEntity entity, uint32_t hash, const void** out, uint32_t* size) {
    // the server world's components (client-owned kinds are lane G15's)
    const void* p = world_kind == KILN_WORLD_SERVER ? component(entity, hash, size) : nullptr;
    *out = p;
    if (!p && size) *size = 0;
    return p ? KILN_OK : KILN_ERR_NOT_FOUND;
}

// the old paths' tracked writes per (owner, component), counted in Pre when their results are delivered (DESIGN 4.2:
// a write of a field without a journal record is counted, not journaled)
std::mutex g_tracked_mu;
std::map<std::pair<KilnOwner, uint32_t>, uint64_t> g_tracked;
std::string f_tracked(void*) {
    std::map<std::pair<KilnOwner, uint32_t>, uint64_t> copy;
    {
        std::lock_guard l(g_tracked_mu);
        copy = g_tracked;
    }
    std::string j = "[";
    bool first = true;
    for (const auto& [k, n] : copy) {
        KilnGateOwnerInfo info{};
        info.size = sizeof info;
        const bool known = g_gate && g_gate->owner_info(k.first, &info) != KILN_ERR_INVALID_ARGUMENT && info.label[0];
        char hash[16];
        std::snprintf(hash, sizeof hash, "%08x", k.second);
        if (!first) j += ',';
        first = false;
        j += "{\"who\":" + jq(known ? info.label : "") + ",\"component\":\"" + hash + "\",\"writes\":" + std::to_string(n) + "}";
    }
    return j + "]";
}

}  // namespace

void gate_frame_count_write(KilnOwner owner, uint32_t component) {
    if (!owner || owner == g_owner) return;
    std::lock_guard l(g_tracked_mu);
    if (g_tracked.size() < 4096 || g_tracked.count({owner, component})) ++g_tracked[{owner, component}];
}

void gate_frame_declare_ai_target() {
    if (g_ai_target_declaration.run(g_owner, &write_declare) && g_ai_target_declaration.result != KILN_OK)
        KW_W("%s", g_ai_target_declaration.reason.c_str());
}

KilnResult gate_frame_ai_target_declaration(std::string* why) {
    if (why) *why = g_ai_target_declaration.reason;
    return g_ai_target_declaration.result;
}

void gate_frame_init() {
    if (g_binder) return;
    const auto* gate = static_cast<const KilnGateInternalApi*>(
        g_api->service(KilnStr{KILN_GATE_INTERNAL_SERVICE, sizeof(KILN_GATE_INTERNAL_SERVICE) - 1}, KILN_GATE_INTERNAL_VERSION));
    const auto* actions = static_cast<const KilnGateActionsInternalApi*>(g_api->service(
        KilnStr{KILN_GATE_ACTIONS_INTERNAL_SERVICE, sizeof(KILN_GATE_ACTIONS_INTERNAL_SERVICE) - 1}, KILN_GATE_ACTIONS_INTERNAL_VERSION));
    g_gate = gate;
    if (!gate) {
        KW_I("gate: no kiln.internal.gate in this core: frame reads and writes stay kiln.world's own");
        return;
    }
    gateframe::FrameWorld w;
    g_stamps.init(g_api);
    w.transform = &f_transform;
    w.generation = &f_generation;
    w.exists = &f_exists;
    w.stamp = &f_stamp;
    w.generation_known = &f_generation_known;
    w.writable = &f_writable;
    w.submit = &f_submit;
    w.write_now = &f_write_now;
    w.teleport = &f_teleport;
    w.slots_json = &f_slots;
    w.tracked_json = &f_tracked;
    w.component = &f_component;
    auto target = std::make_unique<gatetarget::Backend>(gatetarget::Host::production());
    w.value_fields.push_back(target->ops());
    auto b = std::make_unique<gateframe::Binder>(w, g_ai_target_declaration.result, g_ai_target_declaration.reason);
    std::string why;
    if (!b->attach(gate, actions, g_owner, &why)) {
        KW_W("gate: the frame kind is not registered (%s): frame writes through the Gate are refused", why.c_str());
        return;
    }
    if (!why.empty()) KW_W("gate: frame: %s", why.c_str());
    KW_I("gate: frame kind registered (transform.position, transform.scale, programSlots, trackedWrites, teleport, ai.target); frame leases read "
         "kiln.world's components");
    g_ai_target = std::move(target);
    g_binder = std::move(b);
}

void gate_frame_pre(uint64_t step) {
    if (g_binder) g_binder->pre(step);
}

void gate_frame_world_changing() {
    if (g_binder) g_binder->world_changing();
}

void gate_frame_after_programs(uint64_t step) {
    if (!g_binder) return;
    static std::atomic<bool> told{false};
    if (g_binder->after_programs(step) == KILN_ERR_WRONG_THREAD && !told.exchange(true))
        KW_W("gate: the write program runs off the world's thread here: frame holds are checked from Pre (one step behind a "
             "game that writes the field every step)");
}

void gate_frame_note_write(KilnOwner owner, uint32_t entity, uint32_t offset, const uint8_t* before, const uint8_t* after,
                           uint32_t length, const std::string& mod) {
    if (!g_binder) return;
    const std::string source = mod.empty() ? std::string("World.Write") : "World.Write (" + mod + ")";
    g_binder->note_old_write(owner, entity, offset, before, after, length, source);
}

void gate_frame_note_teleport(KilnOwner owner, const KilnTeleportRequest& r) {
    if (g_binder) g_binder->note_old_teleport(owner, r, g_internal_runs.load(std::memory_order_relaxed), "World.Teleport");
}

}  // namespace kw
