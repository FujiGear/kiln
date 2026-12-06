// SPDX-License-Identifier: MIT
// gate: binder hosted (EMF villager orders use kiln.creatures' typed facts and owner-scoped commands; no game layouts)
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <map>
#include "emf_internal.h"
#include "services/kiln_creatures.h"
#include "villager_model.h"
#include "villager_parts.h"
#include "v26_model.h"

namespace kemf {
namespace {
namespace parts=villagers::parts;
const KilnCreaturesApi* creatures() {
    if (!g_api || !g_api->service) return nullptr;
    const auto* c=static_cast<const KilnCreaturesApi*>(g_api->service(kstr(KILN_CREATURES_SERVICE),1));
    return c && c->header.size >= offsetof(KilnCreaturesApi,npc_go_to_drop)+sizeof(void*) && c->npc_motion && c->npc_go_to && c->npc_go_to_drop ? c : nullptr;
}
EmfWorld* world() { return g_api && g_api->world ? reinterpret_cast<EmfWorld*>(g_api->world(KILN_WORLD_SERVER)) : nullptr; }
bool callback() { return t_ctx.world_cb && t_ctx.world == world() && world() && g_api->on_tick_thread(); }
bool running(Mod* m) { return !m || (m->status != EMF_MOD_DISABLED && m->status != EMF_MOD_FAILED && m->status != EMF_MOD_REJECTED); }
struct Entry { bool ok=false; KilnNpcMotionSnapshot snapshot{}; parts::Views views; };
std::map<uint32_t,Entry> cache; // accessed only between steps on the server thread; callbacks run after model locks are released
struct Owner { Mod* mod; uint32_t entity; };
std::map<uint32_t,Owner> owners;
Entry& entry(uint32_t entity) {
    auto [it,inserted]=cache.try_emplace(entity);
    auto& e=it->second; if (!inserted) return e;
    e.snapshot.size=sizeof e.snapshot;
    const auto* c=creatures(); if (!c || c->npc_motion(entity,&e.snapshot) != KILN_OK) return e;
    const auto& s=e.snapshot; auto& p=e.views;
    p.state.state=static_cast<uint8_t>(s.state); p.state.previousState=static_cast<uint8_t>(s.previous_state); p.state.decision=static_cast<uint8_t>(s.decision);
    p.type.npcId.value=s.npc_id; p.type.roamingSetup.maxRadiusFromSpawn=s.roaming_radius;
    p.type.searchTargetSetup.targetRadius=s.target_radius; p.type.searchTargetSetup.bedRadius=s.bed_radius;
    auto vec=[](KilnVec3 v) { return parts::float3{static_cast<float>(v.x),static_cast<float>(v.y),static_cast<float>(v.z)}; };
    p.saved.overrideRoamingRange=s.override_roaming_range != 0; p.saved.roamingRange=s.roaming_range; p.saved.spawnPosition=vec(s.home);
    p.common.closestPlayerDistance=s.closest_player_distance; p.common.interactionStates=static_cast<uint8_t>(s.interaction_flags); p.common.currentTargetPosition=vec(s.current_target);
    p.walker.state=static_cast<uint8_t>(s.walker_state); p.walker.lastPathfindingResult=static_cast<uint8_t>(s.path_result);
    p.walker.lastResultTick=s.last_result_tick; p.walker.targetPosition=vec(s.walker_target); p.walker.originalTargetPosition=vec(s.original_walker_target);
    const double xyz[]={s.position.x,s.position.y,s.position.z}; for(int i=0;i<3;++i) p.transform.position[i]=std::llround(xyz[i]*4294967296.0);
    e.ok=true; return e;
}
void* get(EmfWorld*, uint32_t hash, uint32_t entity, uint64_t* size) {
    if (size) *size=0;
    if (hash == parts::PlayerState::kHash) {
        if (!S.world || !S.world->component || !S.world->component_hash) return nullptr;
        uint32_t n=0; const auto* p=S.world->component(entity,S.world->component_hash(kstr("PlayerState")),&n);
        if (size) *size=n;
        return const_cast<void*>(p);
    }
    auto& e=entry(entity); if (!e.ok) return nullptr;
    auto ptr=[&](auto& p)->void* { if(size) *size=sizeof p; return &p; };
    switch(hash) {
        case parts::DynamicActiveNpcState::kHash: return ptr(e.views.state);
        case parts::ActiveNpcStateSaved::kHash: return ptr(e.views.saved);
        case parts::NpcCommon::kHash: return e.snapshot.flags & 1 ? ptr(e.views.common) : nullptr;
        case parts::DynamicPathWalker::kHash: return e.snapshot.flags & 2 ? ptr(e.views.walker) : nullptr;
        case parts::CurrentTransform::kHash: return ptr(e.views.transform);
        default: return nullptr;
    }
}
const void* tpl(EmfWorld*, uint32_t hash, uint32_t entity, uint64_t* size) {
    if (size) *size=0;
    if (hash != parts::ActiveNpcState::kHash) return nullptr;
    auto& e=entry(entity); if (!e.ok) return nullptr; if(size) *size=sizeof e.views.type; return &e.views.type;
}
villagers::VillagerMoves& model() {
    static villagers::VillagerMoves moves([] {
        villagers::VillagerMoves::Deps d; d.get=&get; d.tpl=&tpl; d.now_ms=[] { return now_ms(); };
        d.go_to=[](uint32_t, uint32_t entity,double x,double y,double z) {
            const auto* c=creatures(); return c && c->npc_go_to(g_owner,entity,{x,y,z}) == KILN_OK;
        };
        d.drop=[](uint32_t, uint32_t entity) { if (const auto* c=creatures()) c->npc_go_to_drop(g_owner,entity); };
        return d;
    }());
    return moves;
}
uint32_t move(EmfWorld* w, EmfMoveOrder* req, EmfMoveCallback cb, void* user) {
    Mod* m=caller_mod(_ReturnAddress());
    if (!req || req->size < v26::kMoveOrderV40Size) { refuse(m,"villager_move","no order, or its size field is not sizeof(EmfMoveOrder)",true); return 0; }
    req->why[0]=0;
    auto no=[&](const std::string& why) { std::snprintf(req->why,sizeof req->why,"%s",why.c_str()); refuse(m,"villager_move",req->why,true); return 0u; };
    if (!w || !t_ctx.world_cb || t_ctx.world != w || !g_api->on_tick_thread()) return no("call it from a world callback (on_tick, run_on_world, on_event) on the server world passed to it");
    if (w != world()) return no("not a server world (host only)");
    if (!creatures()) { unsupported(m,"villager_move","typed villager motion service unavailable"); return no("villager moves are off (typed motion service unavailable)"); }
    if (req->flags & ~uint32_t{EMF_MOVE_HOLD}) return no("allies and peaceful are enemy_move's flags: a villager only walks");
    if (!req->points || !req->count || req->count > 16) return no("1 to 16 points");
    EmfPathPoint points[16]; if (!seh_copy(points,req->points,sizeof(EmfPathPoint)*req->count)) return no("its points cannot be read");
    cache.clear();
    uint64_t n=0;
    if (get(w,parts::PlayerState::kHash,req->enemy,&n)) return no("that is a player");
    auto& e=entry(req->enemy);
    if (!e.ok && e.snapshot.reason[0]) return no(e.snapshot.reason);
    villagers::VillagerMoves::Order r; r.villager=req->enemy;
    for(uint32_t i=0;i<req->count;++i) r.points.push_back({points[i].x,points[i].y,points[i].z});
    r.arrive=req->arrive ? req->arrive : 2; r.seconds=req->seconds;
    if (req->size >= offsetof(EmfMoveOrder,stuck_seconds)+sizeof(float)) r.stuck_seconds=req->stuck_seconds;
    if (req->size >= offsetof(EmfMoveOrder,hold_seconds)+sizeof(float)) r.hold_seconds=req->hold_seconds;
    r.hold_forever=(req->flags & EMF_MOVE_HOLD) != 0;
    villagers::VillagerMoves::Callback done;
    if (cb) done=[m,cb,user](EmfWorld* w,uint32_t id,uint32_t status) {
        if (!running(m)) return;
        ContextScope scope(m,w,w != nullptr);
        struct Call { EmfWorld* w; uint32_t id,status; EmfMoveCallback cb; void* user; } c{w,id,status,cb,user};
        guarded(m,"a villager_move callback",[](void* raw) { auto& c=*static_cast<Call*>(raw); c.cb(c.w,c.id,c.status,c.user); },&c);
    };
    std::string why; const uint32_t id=model().add(w,r,std::move(done),&why);
    if (id) owners[id]={m,req->enemy};
    return id ? id : no(why);
}
bool cancel(uint32_t id) { if (!id || !creatures()) return false; if (callback()) cache.clear(); return model().cancel(id,callback()); }
uint32_t moving(EmfWorld* w,uint32_t entity) { return w && w == world() && creatures() ? model().moving(w,entity) : 0; }
}
void fill_villagers(EmfApi* t) { t->villager_move=&move; t->villager_move_cancel=&cancel; t->villager_moving=&moving; }
void villagers_after_step(EmfWorld* w,uint8_t kind) {
    if (!w || w != world() || kind != EMF_WORLD_SERVER || !creatures()) return;
    cache.clear();
    for (const auto& [id,owner] : owners) if (!running(owner.mod)) model().cancel(id,true);
    model().step(w);
    std::erase_if(owners,[&](const auto& item) { return model().moving(w,item.second.entity) != item.first; });
}
void villagers_world_stopping() { model().world_reset(); cache.clear(); owners.clear(); }
void villagers_shutdown() { model().world_reset(false); cache.clear(); owners.clear(); }
} // namespace kemf
