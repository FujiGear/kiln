// SPDX-License-Identifier: MIT
// Real EMF adapter and upstream rules, driven only through typed kiln.creatures snapshots/commands.
#include "emf_internal.h"
#include "services/kiln_creatures.h"
#include <cstdio>
#include <map>
#include <thread>
static int checks=0,failures=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL %d: %s\n",__LINE__,#c);}}while(0)
namespace kemf {
const KilnApi* g_api=nullptr;KilnOwner g_owner=77;uint32_t g_side=KILN_SIDE_SERVER;Services S;thread_local Context t_ctx;
static Mod mod; static Mod other; static Mod* caller=&mod;static std::string why;static uint64_t clock_ms=100;
Mod* caller_mod(const void*){return caller;}
void unsupported(const Mod*,const char*,const char* s){why=s;}
void refuse(const Mod*,const char*,const char* s,bool){why=s;}
bool guarded(Mod*,const char*,ThunkFn fn,void* p){fn(p);return true;}
bool seh_copy(void* to,const void* from,size_t n){if(!from)return false;std::memcpy(to,from,n);return true;}
uint64_t now_ms(){return clock_ms;}
}
using namespace kemf;
static uintptr_t KILN_CALL world(uint32_t kind){return kind==KILN_WORLD_SERVER?0x1000:0;}
static EmfWorld* W(){return reinterpret_cast<EmfWorld*>(0x1000);}
static thread_local bool tick=true;
static bool KILN_CALL on_tick(){return tick;}
static KilnCreaturesApi creatures{};static bool published=true,accept=true;
static const void* KILN_CALL service(KilnStr s,uint32_t){return published && std::string(s.ptr,s.len)==KILN_CREATURES_SERVICE?&creatures:nullptr;}
static KilnNpcMotionSnapshot s{};
static std::map<KilnEntity,KilnVec3> pending;
static std::map<std::pair<KilnOwner,KilnEntity>,KilnVec3> by_owner;
static int sent=0,dropped=0;
static KilnResult KILN_CALL motion(KilnEntity e,KilnNpcMotionSnapshot* out){if(e!=10)return KILN_ERR_NOT_FOUND;*out=s;return KILN_OK;}
static KilnResult KILN_CALL go(KilnOwner owner,KilnEntity e,KilnVec3 p){if(!accept)return KILN_ERR_UNAVAILABLE;by_owner[{owner,e}]=p;pending[e]=p;++sent;return KILN_OK;}
static KilnResult KILN_CALL drop(KilnOwner owner,KilnEntity e){by_owner.erase({owner,e});++dropped;return pending.erase(e)?KILN_OK:KILN_ERR_NOT_FOUND;}
struct Done{EmfWorld* world;uint32_t id,status;};static std::vector<Done> done;
static void cb(EmfWorld* w,uint32_t id,uint32_t status,void*){CHECK(t_ctx.mod==&mod && t_ctx.world==w && t_ctx.world_cb==(w!=nullptr));done.push_back({w,id,status});}
static EmfPathPoint points[2]={{10,0,0,0},{15,0,0,0}};
static EmfMoveOrder order(){EmfMoveOrder r{};r.size=sizeof r;r.enemy=10;r.count=1;r.points=points;return r;}
static void reset(){villagers_shutdown();pending.clear();by_owner.clear();done.clear();s={};s.size=sizeof s;s.entity=10;s.npc_id=123;s.state=3;s.flags=3;s.roaming_radius=30;s.target_radius=50;s.bed_radius=60;s.closest_player_distance=1;clock_ms=100;sent=dropped=0;accept=true;mod.status=EMF_MOD_LOADED;points[0]={10,0,0,0};}
static void step(uint64_t dt=100){clock_ms+=dt;villagers_after_step(W(),EMF_WORLD_SERVER);}
int main(){
    KilnApi api{};api.world=&world;api.on_tick_thread=&on_tick;api.service=&service;g_api=&api;
    mod.owner=101;other.owner=202;other.status=EMF_MOD_LOADED;mod.id="villager-test";mod.status=EMF_MOD_LOADED;creatures.header.size=sizeof creatures;creatures.npc_motion=&motion;creatures.npc_go_to=&go;creatures.npc_go_to_drop=&drop;
    EmfApi t{};fill_villagers(&t);ContextScope context(&mod,W(),true);reset();
    auto r=order();auto id=t.villager_move(W(),&r,&cb,nullptr);CHECK(id && t.villager_moving(W(),10)==id && pending[10].x==10 && done.empty());
    // Cancellation withdraws the old pending target; its optional stop is at the current point, never the old destination.
    CHECK(t.villager_move_cancel(id) && !t.villager_move_cancel(id));CHECK(done.size()==1 && done.back().status==EMF_MOVE_CANCELLED);CHECK(!pending.count(10) || pending[10].x==0);
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);accept=false;points[0].x=15;auto replacement=t.villager_move(W(),&r,&cb,nullptr);
    CHECK(replacement==0 && t.villager_moving(W(),10)==id && done.empty() && pending[10].x==10);
    accept=true;replacement=t.villager_move(W(),&r,&cb,nullptr);CHECK(replacement && replacement!=id && done.size()==1 && done[0].id==id && done[0].status==EMF_MOVE_CANCELLED && pending[10].x==15);
    // A background cancellation is accepted once and delivered on the next server Post.
    bool cancelled=false;std::thread thread([&]{tick=false;cancelled=t.villager_move_cancel(replacement);});thread.join();CHECK(cancelled && done.size()==1);step();CHECK(done.size()==2 && done.back().id==replacement);
    // All supported order prefixes; no tail read on a 128-byte v46 input.
    for(uint32_t size:{128u,132u,136u}){reset();r=order();r.size=size;auto bytes=std::make_unique<uint8_t[]>(size);std::memcpy(bytes.get(),&r,size);CHECK(t.villager_move(W(),reinterpret_cast<EmfMoveOrder*>(bytes.get()),nullptr,nullptr)!=0);}
    // Refusals preserve the existing move, including enemy-only CLEAR.
    reset();for(uint32_t flag:{uint32_t(EMF_MOVE_CLEAR),uint32_t(EMF_MOVE_PEACEFUL),uint32_t(EMF_MOVE_ALLIES),uint32_t(EMF_MOVE_PEACEFUL_ALL)}){r=order();r.flags=flag;CHECK(!t.villager_move(W(),&r,nullptr,nullptr) && r.why[0]);}
    s.override_roaming_range=1;s.roaming_range=0;r=order();CHECK(!t.villager_move(W(),&r,nullptr,nullptr) && std::string(r.why).find("stay")!=std::string::npos);
    s.roaming_range=5;r=order();CHECK(!t.villager_move(W(),&r,nullptr,nullptr) && std::string(r.why).find("walk area")!=std::string::npos);
    s.roaming_range=30;s.target_radius=2;s.bed_radius=3;r=order();CHECK(!t.villager_move(W(),&r,nullptr,nullptr) && std::string(r.why).find("leash")!=std::string::npos);
    // Paused clocks: sleep/start/find-bed/water, distant or talking players, sitting/socializing and sleep decisions.
    for(uint32_t state:{1u,2u,8u,9u,10u,11u,16u}){reset();r=order();r.stuck_seconds=2;id=t.villager_move(W(),&r,&cb,nullptr);s.state=state;step(3000);CHECK(done.empty() && t.villager_moving(W(),10)==id);s.state=3;step(100);CHECK(done.empty());}
    for(int pause=0;pause<3;++pause){reset();r=order();r.stuck_seconds=2;id=t.villager_move(W(),&r,&cb,nullptr);if(pause==0)s.closest_player_distance=150;if(pause==1)s.interaction_flags=1;if(pause==2)s.decision=5;step(3000);CHECK(done.empty() && t.villager_moving(W(),10)==id);}
    // Walking progress never exceeds the teleport threshold. Arrival fires once; HOLD retains the same ID.
    reset();r=order();r.hold_seconds=3;id=t.villager_move(W(),&r,&cb,nullptr);for(int x:{3,6,9}){s.position.x=x;step();}CHECK(done.size()==1 && done.back().status==EMF_MOVE_ARRIVED && t.villager_moving(W(),10)==id);
    s.state=13;const auto sends=sent;step(2100);CHECK(sent==sends && done.size()==1);step(1000);CHECK(!t.villager_moving(W(),10) && done.size()==1);
    reset();r=order();r.flags=EMF_MOVE_HOLD;id=t.villager_move(W(),&r,&cb,nullptr);for(int x:{3,6,9}){s.position.x=x;step();}CHECK(done.size()==1);CHECK(t.villager_move_cancel(id) && done.size()==1);
    // Hold ends quietly for home changes, stay or teleport; walking teleport reports STUCK.
    for(int end=0;end<3;++end){reset();r=order();r.flags=EMF_MOVE_HOLD;id=t.villager_move(W(),&r,&cb,nullptr);for(int x:{3,6,9}){s.position.x=x;step();}if(end==0)s.home.x=2;if(end==1){s.override_roaming_range=1;s.roaming_range=0;}if(end==2)s.position.x=20;step();CHECK(done.size()==1 && !t.villager_moving(W(),10));}
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);s.position.x=5;step();CHECK(done.size()==1 && done[0].status==EMF_MOVE_STUCK);
    // Two newer path failures for the same destination, not repeated observations of one result.
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);s.walker_target.x=10;s.walker_state=9;s.path_result=2;s.last_result_tick=1;step();CHECK(done.empty());step();CHECK(done.empty());s.last_result_tick=2;step();CHECK(done.size()==1 && done[0].status==EMF_MOVE_STUCK);
    reset();r=order();r.seconds=1;id=t.villager_move(W(),&r,&cb,nullptr);step(1100);CHECK(done.size()==1 && done[0].status==EMF_MOVE_TIMEOUT);
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);villagers_world_stopping();CHECK(done.size()==1 && done[0].world==nullptr && done[0].status==EMF_MOVE_CANCELLED);CHECK(pending.empty());
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);villagers_shutdown();CHECK(done.empty() && pending.empty());
    reset();r=order();id=t.villager_move(W(),&r,&cb,nullptr);mod.status=EMF_MOD_DISABLED;step();CHECK(done.empty() && !t.villager_moving(W(),10));
    CHECK(by_owner.empty()); // disabled mods do not leave a stop-at-current-point queued as the host
    reset();r=order();id=t.villager_move(W(),&r,nullptr,nullptr);CHECK(id && by_owner.count({101,10}));
    caller=&other;accept=false;CHECK(!t.villager_move(W(),&r,nullptr,nullptr) && by_owner.count({101,10}));
    accept=true;auto second=t.villager_move(W(),&r,nullptr,nullptr);CHECK(second && !by_owner.count({101,10}) && by_owner.count({202,10}));
    caller=&mod;step(1500);CHECK(by_owner.size()==1 && by_owner.count({202,10}));
    villagers_world_stopping();CHECK(by_owner.empty());
    villagers_shutdown();std::printf("villagers_test: %d checks, %d failures\n",checks,failures);return failures?1:0;
}
