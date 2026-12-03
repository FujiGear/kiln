// SPDX-License-Identifier: MIT
// gate: binder gameplay (the game's build, terraform and natural-spawn calls: their events dispatch through event:Gameplay; a zone's denial counts for its owner)
// Hooks inside the sim step (game worker threads, in parallel with other programs). They only (a) ask the zone table,
// which is an immutable snapshot, and (b) append a record under a mutex; Post reports the records on the tick thread.
//  - g38_building core: PlaceBlueprint / PlaceProp / DismantleBlock(2) / PickUpProp return the success flag the game
//    passes to BuildFinish (which commits or rolls back the inventory transaction and sends UiBuildingEvent); a zone
//    makes them return false without running, i.e. the game's own "could not build" path. PlaceProp is wrapped from
//    inside since 0.2.0-dev.32.12 (hk_prop_body / hk_prop_done), not at its entry, which Building Tools compares.
//  - TerraformImpact: the impact function of impact_nodes::Terraforming; a zone makes it return the impact error result
//    it returns itself when an argument is missing (code 0x18), before any voxel or inventory work.
//  - CraftRecipe: observed only (result code and recipe); an automated station's cycle once, at its end (craft_phase.h).
//  - QueueSpawn: called by random_spawner (identified by the call site, kiln.hooks caller()); a zone makes it report "no entity"
//    (*out = 0), which the spawner handles as it does the engine refusing a template.
#ifdef _WIN32
#include <windows.h>
#endif

#include "internal.h"
#include "services/kiln_caps.h"
#include "kiln_hook.hpp"
#include "kiln_mid_frames.hpp"
#include "demand_hooks.h"
#include "services/kiln_spawn.h"

namespace kg {
namespace {

FrameLink h_block{KILN_GAMEPLAY_HOOK_BUILD}, h_dis{KILN_GAMEPLAY_HOOK_BUILD},
          h_dis2{KILN_GAMEPLAY_HOOK_BUILD}, h_pick{KILN_GAMEPLAY_HOOK_BUILD};
FrameLink h_craft{KILN_GAMEPLAY_HOOK_CRAFT}, h_terra{KILN_GAMEPLAY_HOOK_TERRAFORM}, h_spawn{KILN_GAMEPLAY_HOOK_SPAWN};
const KilnSpawnApi* g_spawn = nullptr;

struct Record {
    uint32_t kind;
    uint32_t op;
    KilnEntity actor, target;
    uint32_t id, id2;
    int32_t result;
    uint32_t zone;
    uint32_t object;  // a protected object refused it (kiln.gameplay.protect; PICK_UP_PROP)
    KilnVec3 pos;
    uint8_t guid[16];
    uint32_t nout;
    KilnGameplayItem out[KILN_GAMEPLAY_MAX_OUTPUTS];
    bool replaced;  // SPAWN: a spawn_replace rule swapped the template
};

std::mutex g_mu;
std::vector<Record> g_recs;
std::atomic<uint32_t> g_dropped{0};

void push(const Record& r) {
    std::lock_guard lock(g_mu);
    if (g_recs.size() >= 8192) {
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_recs.push_back(r);
}

Record make(uint32_t kind, uint32_t op, KilnEntity actor) {
    Record r{};
    r.kind = kind;
    r.op = op;
    r.actor = actor;
    return r;
}

inline KilnEntity op_player(const uint8_t* op) {
    KilnEntity e = 0;
    std::memcpy(&e, op + L.op_player, 4);
    return e;
}


inline bool want_build() {
    return build_installed() && has_subscribers(KILN_GAMEPLAY_BUILD);
}

// ---- building ----
// All five return the success flag (al) that the caller passes on to BuildFinish.
uint8_t build_common(FrameLink& h, uint32_t op_kind, uint32_t action, uint8_t* op, void* arg, uint32_t item,
                     double x, double y, double z, KilnEntity target) {
    if (!build_installed()) return h.call<uint8_t>(op, arg, item);
    const KilnEntity player = op_player(op);
    const uint32_t zone = zone_check(player, x, y, z, action);
    if (zone) {
        S.denied.fetch_add(1, std::memory_order_relaxed);
        gate_zone_denied(zone);
        Record r = make(KILN_GAMEPLAY_BUILD, op_kind, player);
        r.id = item;
        r.target = target;
        r.result = -1;
        r.zone = zone;
        r.pos = KilnVec3{x, y, z};
        push(r);
        return 0;
    }
    const uint8_t ok = h.call<uint8_t>(op, arg, item);
    if (want_build()) {
        Record r = make(KILN_GAMEPLAY_BUILD, op_kind, player);
        r.id = item;
        r.target = target;
        r.result = ok ? 1 : 0;
        r.pos = KilnVec3{x, y, z};
        push(r);
    }
    return ok;
}

uint8_t __fastcall hk_place_block(uint8_t* op, const float* xf, uint32_t item) {
    if (!build_installed()) return h_block.call<uint8_t>(op, const_cast<float*>(xf), item);
    return build_common(h_block, KILN_GAMEPLAY_BUILD_PLACE_BLOCK, KILN_GAMEPLAY_DENY_BUILD, op, const_cast<float*>(xf),
                        item, xf[0], xf[1], xf[2], 0);
}

// PlaceProp(op, desc, item), wrapped from inside: Building Tools (0.35.2) redirects the place-prop program's call of it
// only while the function starts with its own 12 bytes (sigdb/foreign/building-tools.json PropPlaceCall), so nothing
// of Kiln's sits on them. gameplay/PlacePropBody is the first instruction after the prologue (rcx, rdx, r8d still the
// arguments); a denial resumes at gameplay/PlacePropFalse, the function's own `xor al, al` exit for an empty descriptor,
// with the frame as the prologue left it, so it returns false without running, as the entry hook did. An allowed call
// is paired by its rsp (kiln_mid_frames.hpp) with gameplay/PlacePropDone or gameplay/PlacePropDoneFalse, where al is
// the result. Building Tools' own calls of PlaceProp (one per object of a line) pass both sites the same way.
// place_prop_sigdb_test.py checks the sites on every pinned exe.
struct PropCall {
    PropCall(KilnEntity player_, uint32_t item_, KilnVec3 pos_) : player(player_), item(item_), pos(pos_) {}
    KilnEntity player;
    uint32_t item;
    KilnVec3 pos;
};
thread_local kiln::MidFrames<PropCall> t_prop;

void KILN_CALL hk_prop_body(KilnRegisters* r, void*) {
    if (!build_installed()) return;
    // An earlier call may have unwound without a result checkpoint. Retire it (and abandoned nested calls) even
    // when this call is denied: otherwise its false checkpoint could consume a stale call at the same rsp.
    if (t_prop.leave(r->rsp)) t_prop.pop();
    const auto* op = reinterpret_cast<const uint8_t*>(r->rcx);
    const auto* desc = reinterpret_cast<const uint8_t*>(r->rdx);
    const auto item = static_cast<uint32_t>(r->r8);
    float p[3];
    std::memcpy(p, desc + 0x10, sizeof p);  // desc: +0 template GUID, +0x10 position (float metres), +0x1c rotation
    const KilnEntity player = op_player(op);
    const KilnVec3 pos{p[0], p[1], p[2]};
    if (const uint32_t zone = zone_check(player, pos.x, pos.y, pos.z, KILN_GAMEPLAY_DENY_BUILD)) {
        S.denied.fetch_add(1, std::memory_order_relaxed);
        gate_zone_denied(zone);
        Record rec = make(KILN_GAMEPLAY_BUILD, KILN_GAMEPLAY_BUILD_PLACE_PROP, player);
        rec.id = item;
        rec.result = -1;
        rec.zone = zone;
        rec.pos = pos;
        push(rec);
        r->rip = fn.place_prop_false;  // the game's return false: xor al, al and the epilogue
        return;
    }
    t_prop.enter(r->rsp, player, item, pos);
}

void KILN_CALL hk_prop_done(KilnRegisters* r, void*) {
    PropCall* c = t_prop.leave(r->rsp);
    if (!c) return;
    if (want_build()) {
        Record rec = make(KILN_GAMEPLAY_BUILD, KILN_GAMEPLAY_BUILD_PLACE_PROP, c->player);
        rec.id = c->item;
        rec.result = (r->rax & 0xFF) ? 1 : 0;
        rec.pos = c->pos;
        push(rec);
    }
    t_prop.pop();
}

uint8_t __fastcall hk_dismantle(uint8_t* op, const float* xf, uint32_t item) {
    if (!build_installed()) return h_dis.call<uint8_t>(op, const_cast<float*>(xf), item);
    return build_common(h_dis, KILN_GAMEPLAY_BUILD_DISMANTLE, KILN_GAMEPLAY_DENY_BREAK, op, const_cast<float*>(xf),
                        item, xf[0], xf[1], xf[2], 0);
}

uint8_t __fastcall hk_dismantle2(uint8_t* op, const float* xf, uint32_t item) {
    if (!build_installed()) return h_dis2.call<uint8_t>(op, const_cast<float*>(xf), item);
    return build_common(h_dis2, KILN_GAMEPLAY_BUILD_DISMANTLE, KILN_GAMEPLAY_DENY_BREAK, op, const_cast<float*>(xf),
                        item, xf[0], xf[1], xf[2], 0);
}

uint8_t __fastcall hk_pick_up(uint8_t* op, const uint32_t* what, uint32_t item) {
    if (!build_installed()) return h_pick.call<uint8_t>(op, const_cast<uint32_t*>(what), item);
    const KilnEntity prop = what[0];
    KilnVec3 p{};
    entity_position(prop, &p);  // a placed prop: static; read-only from a worker (guarded)
    // a protected object refuses its own pick-up first (kiln.gameplay.protect: the object snapshot, lock-free)
    if (const uint32_t obj = object_check(op_player(op), prop, KILN_GAMEPLAY_DENY_BREAK)) {
        S.denied.fetch_add(1, std::memory_order_relaxed);
        Record r = make(KILN_GAMEPLAY_BUILD, KILN_GAMEPLAY_BUILD_PICK_UP_PROP, op_player(op));
        r.id = item;
        r.target = prop;
        r.result = -1;
        r.object = obj;
        r.pos = p;
        push(r);
        return 0;
    }
    return build_common(h_pick, KILN_GAMEPLAY_BUILD_PICK_UP_PROP, KILN_GAMEPLAY_DENY_BREAK, op,
                        const_cast<uint32_t*>(what), item, p.x, p.y, p.z, prop);
}

// ---- terraforming impact ----
struct TerraArgs {
    void** args;
    int64_t* ctx;
    uint32_t player;
    int64_t pos[3];
    uint32_t type;
    bool ok;
};

void read_terra_args(void* p) {
    auto* t = static_cast<TerraArgs*>(p);
    t->ok = false;
    const uint32_t* handles = *reinterpret_cast<uint32_t* const*>(t->args);
    const auto table = static_cast<uintptr_t>(t->ctx[0]);
    const auto base = *reinterpret_cast<const uintptr_t*>(reinterpret_cast<const uint8_t*>(t->ctx) + L.arg_base);
    auto argp = [&](int i) -> const uint8_t* {
        const uint32_t h = handles[i];
        if (!h) return nullptr;
        const uint16_t off =
            *reinterpret_cast<const uint16_t*>(table + static_cast<uintptr_t>(L.arg_offset) + (h & 0xFFFFu) * L.arg_stride);
        return reinterpret_cast<const uint8_t*>(base + off);
    };
    const uint8_t* a0 = argp(0);
    const uint8_t* a1 = argp(1);
    const uint8_t* a2 = argp(2);
    if (!a0 || !a1) return;
    std::memcpy(&t->player, a0, 4);
    std::memcpy(t->pos, a1, sizeof t->pos);
    t->type = a2 ? *a2 : 0xFFu;
    t->ok = true;
}

uint8_t* __fastcall hk_terraform(uint8_t* out, void** args, int64_t* ctx) {
    TerraArgs t{args, ctx};
    unsigned long code = 0;
    const bool read = seh_call(&read_terra_args, &t, &code) && t.ok;
    if (!read) return h_terra.call<uint8_t*>(out, args, ctx);
    const double x = fixed_to_m(t.pos[0]), y = fixed_to_m(t.pos[1]), z = fixed_to_m(t.pos[2]);
    const uint32_t zone = zone_check(t.player, x, y, z, KILN_GAMEPLAY_DENY_TERRAFORM);
    if (zone) {
        S.denied.fetch_add(1, std::memory_order_relaxed);
        gate_zone_denied(zone);
        Record r = make(KILN_GAMEPLAY_BUILD, KILN_GAMEPLAY_BUILD_TERRAFORM, t.player);
        r.id2 = t.type;
        r.result = -1;
        r.zone = zone;
        r.pos = KilnVec3{x, y, z};
        push(r);
        // The function's own early exit when an argument is missing: {u8 code 0x18; u32 0 at +4; u8 0 at +8}.
        out[0] = 0x18;
        std::memset(out + 4, 0, 4);
        out[8] = 0;
        return out;
    }
    uint8_t* res = h_terra.call<uint8_t*>(out, args, ctx);
    if (has_subscribers(KILN_GAMEPLAY_BUILD)) {
        Record r = make(KILN_GAMEPLAY_BUILD, KILN_GAMEPLAY_BUILD_TERRAFORM, t.player);
        r.id2 = t.type;
        r.result = res && res[0] == 0 ? 1 : 0;
        r.pos = KilnVec3{x, y, z};
        push(r);
    }
    return res;
}

// ---- craft core ----
struct RecipeRead {
    const uint8_t* recipe;
    uint32_t id;
    uint32_t n;
    KilnGameplayItem out[KILN_GAMEPLAY_MAX_OUTPUTS];
};

void read_recipe(void* p) {
    auto* r = static_cast<RecipeRead*>(p);
    std::memcpy(&r->id, r->recipe + 0x10, 4);
    int32_t rel = 0;
    uint32_t count = 0;
    std::memcpy(&rel, r->recipe + 0x30, 4);  // outputs: BlobArray {i32 self-relative offset; u32 count}, 24-byte items
    std::memcpy(&count, r->recipe + 0x34, 4);
    r->n = 0;
    if (count > 64) return;
    const uint8_t* items = r->recipe + 0x30 + rel;
    for (uint32_t i = 0; i < count && r->n < KILN_GAMEPLAY_MAX_OUTPUTS; ++i) {
        std::memcpy(&r->out[r->n].item, items + i * 24 + 0x10, 4);
        std::memcpy(&r->out[r->n].count, items + i * 24 + 0x14, 4);
        ++r->n;
    }
}

// kiln.stations excludes this station from a craft's output sources. No-op when kiln-items.dll has no such export. Looked
// up once, at the first craft: every service DLL is loaded before a world runs.
void note_craft_station(uint32_t station, int active) {
    using SetFn = void (*)(uint32_t, int);
    static const SetFn set = [] {
#ifdef _WIN32
        const HMODULE m = GetModuleHandleW(L"kiln-items.dll");
        return m ? reinterpret_cast<SetFn>(GetProcAddress(m, "kiln_stations_set_craft_context")) : nullptr;
#else
        return SetFn{};  // the host test has no kiln-items.dll
#endif
    }();
    if (set) set(station, active);
}

// kiln.stations writes one kiln.log line for a player's craft that crafting sources could pay, saying how far its payment got
// (GitHub #132 follow-up). No-op when kiln-items.dll has no such export.
void note_craft_done(const uint32_t* ctx, const uint8_t* recipe, int32_t rc) {
    using DoneFn = void (*)(uint32_t, uint32_t, uint32_t, int32_t);
    static const DoneFn done = [] {
#ifdef _WIN32
        const HMODULE m = GetModuleHandleW(L"kiln-items.dll");
        return m ? reinterpret_cast<DoneFn>(GetProcAddress(m, "kiln_stations_craft_done")) : nullptr;
#else
        return DoneFn{};
#endif
    }();
    if (!done || !ctx || craft_is_factory(ctx) || !(ctx[0] >= 1 && ctx[0] <= 1023)) return;  // players' crafts only
    uint32_t id = 0;
    if (recipe) {
        RecipeRead rr{recipe};
        unsigned long code = 0;
        if (seh_call(&read_recipe, &rr, &code)) id = rr.id;
    }
    done(ctx[0], ctx[1], id, rc);
}

int32_t __fastcall hk_craft(uint32_t* ctx, const uint8_t* recipe) {
    if (ctx) note_craft_station(ctx[1], 1);
    const int32_t rc = h_craft.call<int32_t>(ctx, recipe);
    if (ctx) note_craft_station(0, 0);
    note_craft_done(ctx, recipe, rc);
    // Automated stations (factory_station: operator == station, not a player) retry every step and call the core twice
    // per cycle (inputs at the start, outputs at the end): report the end of a successful cycle only. Craft requests
    // (handle_crafting_events) and players report every outcome (craft_phase.h).
    if (has_subscribers(KILN_GAMEPLAY_CRAFTED) && ctx && recipe && craft_reported(ctx, rc, L.craft_phase)) {
        Record r = make(KILN_GAMEPLAY_CRAFTED, 0, ctx[0]);
        r.target = ctx[1];
        r.id2 = ctx[2];
        r.result = rc;
        RecipeRead rr{recipe};
        unsigned long code = 0;
        if (seh_call(&read_recipe, &rr, &code)) {
            r.id = rr.id;
            r.nout = rr.n;
            std::memcpy(r.out, rr.out, sizeof r.out);
        }
        push(r);
    }
    return rc;
}

// ---- natural-spawn template replacement (spawn_replace) ----
// Written from any thread under the lock, read by the random spawner's worker under the lock (only while a rule exists).
struct Replace {
    KilnOwner owner;
    uint8_t from[16], to[16];
    float chance;
};
std::mutex g_replace_mu;
std::vector<Replace> g_replace;
std::atomic<bool> g_replace_any{false};
thread_local uint64_t t_rng = 0;

float rnd01() {
    if (!t_rng) t_rng = 0x9E3779B97F4A7C15ull ^ reinterpret_cast<uintptr_t>(&t_rng) ^ static_cast<uint64_t>(g_step);
    t_rng ^= t_rng << 13;
    t_rng ^= t_rng >> 7;
    t_rng ^= t_rng << 17;
    return static_cast<float>(t_rng >> 40) / static_cast<float>(1u << 24);
}

bool replacement(const uint8_t* guid, uint8_t out[16]) {
    if (!guid || !g_replace_any.load(std::memory_order_acquire)) return false;
    std::lock_guard lock(g_replace_mu);
    for (const Replace& r : g_replace)
        if (std::memcmp(r.from, guid, 16) == 0 && rnd01() < r.chance) {
            std::memcpy(out, r.to, 16);
            return true;
        }
    return false;
}

// ---- random spawner's spawn ----
uint32_t* __fastcall hk_spawn(void* a, uint32_t* out, void* c, uint32_t d, const uint8_t* guid, const int64_t* xf) {
    if (h_spawn.caller() != fn.spawner_ret || !out || !xf)
        return h_spawn.call<uint32_t*>(a, out, c, d, guid, xf);
    const double x = fixed_to_m(xf[0]), y = fixed_to_m(xf[1]), z = fixed_to_m(xf[2]);
    const uint32_t zone = zone_check(0, x, y, z, KILN_GAMEPLAY_DENY_SPAWN);
    if (zone) {
        S.denied.fetch_add(1, std::memory_order_relaxed);
        gate_zone_denied(zone);
        *out = 0;
        Record r = make(KILN_GAMEPLAY_SPAWN, 0, 0);
        r.zone = zone;
        r.result = -1;
        r.pos = KilnVec3{x, y, z};
        if (guid) std::memcpy(r.guid, guid, 16);
        push(r);
        return out;
    }
    uint8_t swapped[16];
    const bool replaced = replacement(guid, swapped);
    if (replaced) S.spawns_replaced.fetch_add(1, std::memory_order_relaxed);
    uint32_t* res = h_spawn.call<uint32_t*>(a, out, c, d, replaced ? swapped : guid, xf);
    if (has_subscribers(KILN_GAMEPLAY_SPAWN)) {
        Record r = make(KILN_GAMEPLAY_SPAWN, 0, res ? *res : 0);
        r.result = 1;
        r.pos = KilnVec3{x, y, z};
        if (guid) std::memcpy(r.guid, replaced ? swapped : guid, 16);
        r.replaced = replaced;
        push(r);
    }
    return res;
}

}  // namespace

void hooks_set_spawn_service(const void* p) { g_spawn = static_cast<const KilnSpawnApi*>(p); }

KilnResult hooks_spawn_replace(KilnOwner owner, const uint8_t* from, const uint8_t* to, float chance) {
    if (!F.spawn) return KILN_ERR_UNAVAILABLE;
    if (!from || !to || !(chance >= 0.f && chance <= 1.f)) return KILN_ERR_INVALID_ARGUMENT;
    if (chance>0 && !hooks_request(KILN_GAMEPLAY_HOOK_SPAWN,owner))
        return KILN_ERR_UNAVAILABLE;
    std::lock_guard lock(g_replace_mu);
    std::erase_if(g_replace, [&](const Replace& r) {
        return r.owner == owner && !std::memcmp(r.from, from, 16) && !std::memcmp(r.to, to, 16);
    });
    if (chance > 0.f) {
        Replace r{owner, {}, {}, chance};
        std::memcpy(r.from, from, 16);
        std::memcpy(r.to, to, 16);
        g_replace.push_back(r);
    }
    g_replace_any.store(!g_replace.empty(), std::memory_order_release);
    return KILN_OK;
}

uint32_t hooks_spawn_replace_clear(KilnOwner owner) {
    std::lock_guard lock(g_replace_mu);
    const size_t n = std::erase_if(g_replace, [&](const Replace& r) { return r.owner == owner; });
    g_replace_any.store(!g_replace.empty(), std::memory_order_release);
    return static_cast<uint32_t>(n);
}

bool hooks_install() {
    hooks_init_control();
    hook_register(KILN_GAMEPLAY_HOOK_BUILD,&h_block,F.build ? fn.place_block : 0,"gameplay/PlaceBlueprint",&FrameLink::dispatch<&hk_place_block>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_U32},KILN_SIG_U8);
    // the second sites before the first (kiln_mid_frames.hpp): no call is left open by the install
    mid_register(KILN_GAMEPLAY_HOOK_BUILD,"gameplay/PlaceProp",
                 {{F.build ? fn.place_prop_done_false : 0,&hk_prop_done,"gameplay/PlacePropDoneFalse"},
                  {F.build ? fn.place_prop_done : 0,&hk_prop_done,"gameplay/PlacePropDone"},
                  {F.build && fn.place_prop_false ? fn.place_prop_body : 0,&hk_prop_body,"gameplay/PlacePropBody"}});
    hook_register(KILN_GAMEPLAY_HOOK_BUILD,&h_dis,F.build ? fn.dismantle : 0,"gameplay/DismantleBlock",&FrameLink::dispatch<&hk_dismantle>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_U32},KILN_SIG_U8);
    hook_register(KILN_GAMEPLAY_HOOK_BUILD,&h_dis2,F.build ? fn.dismantle2 : 0,"gameplay/DismantleBlock2",&FrameLink::dispatch<&hk_dismantle2>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_U32},KILN_SIG_U8);
    hook_register(KILN_GAMEPLAY_HOOK_BUILD,&h_pick,F.build ? fn.pick_up : 0,"gameplay/PickUpProp",&FrameLink::dispatch<&hk_pick_up>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_U32},KILN_SIG_U8);
    hook_register(KILN_GAMEPLAY_HOOK_CRAFT,&h_craft,F.craft ? fn.craft : 0,"gameplay/CraftRecipe",&FrameLink::dispatch<&hk_craft>,
                  {KILN_SIG_PTR,KILN_SIG_PTR},KILN_SIG_S32);
    hook_register(KILN_GAMEPLAY_HOOK_TERRAFORM,&h_terra,F.terraform ? fn.terraform : 0,"gameplay/TerraformImpact",&FrameLink::dispatch<&hk_terraform>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_PTR},KILN_SIG_PTR);
    hook_register(KILN_GAMEPLAY_HOOK_SPAWN,&h_spawn,F.spawn ? fn.queue_spawn : 0,"gameplay/QueueSpawn",&FrameLink::dispatch<&hk_spawn>,
                  {KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_PTR,KILN_SIG_U32,KILN_SIG_PTR,KILN_SIG_PTR},KILN_SIG_PTR);
    return F.craft || F.build || F.terraform || F.spawn;
}

void hooks_post() {
    std::vector<Record> recs;
    {
        std::lock_guard lock(g_mu);
        recs.swap(g_recs);
    }
    if (const uint32_t d = g_dropped.exchange(0)) KG_W("%u hook record(s) dropped (more than 8192 in one step)", d);
    if (recs.empty()) return;
    S.hook_records += recs.size();
    for (auto& r : recs) {
        if (r.kind == KILN_GAMEPLAY_BUILD && r.op != KILN_GAMEPLAY_BUILD_TERRAFORM && !build_installed()) continue;
        KilnGameplayEvent ev;
        std::memset(&ev, 0, sizeof ev);
        ev.size = sizeof ev;
        ev.kind = r.kind;
        ev.step = g_step;
        ev.phase = KILN_GAMEPLAY_PHASE_POST;
        ev.actor = r.actor;
        ev.target = r.target;
        ev.id = r.id;
        ev.id2 = r.id2;
        ev.result = r.result;
        ev.op = r.op;
        ev.zone = r.zone;
        ev.object = r.object;
        ev.position = r.pos;
        std::memcpy(ev.guid, r.guid, 16);
        ev.output_count = r.nout;
        std::memcpy(ev.outputs, r.out, sizeof ev.outputs);
        if (r.zone || r.object) ev.flags |= KILN_GAMEPLAY_F_DENIED | KILN_GAMEPLAY_F_CANCELED;
        if (r.kind == KILN_GAMEPLAY_CRAFTED) entity_position(r.target, &ev.position);
        if (r.kind == KILN_GAMEPLAY_SPAWN && !r.zone) ev.flags |= KILN_GAMEPLAY_F_CANCELABLE;
        if (r.replaced) ev.flags |= KILN_GAMEPLAY_F_REPLACED;
        const bool canceled = dispatch(&ev);
        if (r.kind == KILN_GAMEPLAY_SPAWN && !r.zone && canceled && r.actor) {
            const KilnResult rc = g_spawn ? g_spawn->destroy(r.actor) : KILN_ERR_UNAVAILABLE;
            if (rc == KILN_OK) ++S.canceled;
            KG_I("natural spawn %u at (%.1f, %.1f, %.1f) canceled: %s", r.actor, r.pos.x, r.pos.y, r.pos.z,
                 rc == KILN_OK ? "destroyed" : "could not destroy it");
        }
    }
}

}  // namespace kg
