// SPDX-License-Identifier: MIT
// Production typed movement over shifted reflection, renumbered enums and attributed synchronous Gate writes.
#include "services/kiln_hooks.h"
#include "../motion.cpp"
#include "../../queries/tests/movement_fixture.h"
#include <cstdio>
#include <cstdlib>

namespace kcr {
const KilnApi* g_api=nullptr; KilnOwner g_owner=1; uint64_t g_step=0;
Layout L; Fns fn; Features F;
bool on_tick(){return motion_fixture::Fixture::current->tick;}
uintptr_t world(){return 1;}
bool seh_read(const void* p,void* out,size_t n){if(!p)return false;std::memcpy(out,p,n);return true;}
bool entity_exists(KilnEntity e){return motion_fixture::Fixture::current->generations.count(e);}
bool program_commands_active(){return motion_fixture::Fixture::current->commands;}
std::vector<std::pair<KilnEntity,uint32_t>> marked;
void mark_request(KilnEntity e,uint32_t bits){marked.emplace_back(e,bits);}
}
namespace {
int checks=0,failures=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL %d: %s\n",__LINE__,#c);}}while(0)
using namespace kcr;
using motion_fixture::Fixture;
KilnWorldEventFn stopped=nullptr;
KilnOwnerRetiringFn retired=nullptr;
KilnHooksApi hooks{};
KilnCapsApi caps{};
int notifications=0;
struct Vec3{float x,y,z;};
void npc(Fixture& f,uint32_t e) {
    f.enumeration("keen::active_npc::State",{{"Invalid",30},{"Start",31},{"FindBed",32},{"Idle",33},{"DecideTask",34},{"FindTarget",35},{"GoToTarget",36},{"Roam",37},{"Sleep",38},{"Sitting",39},{"Interacting",40},{"NpcSocializing",41},{"Eating",42},{"WaitingCloseToPlayer",43},{"AvoidBuildingCursor",44},{"AvoidWater",45},{"InsideWater",46},{"FinishTask",47}});
    f.enumeration("keen::active_npc::Decision",{{"None",70},{"WantsToRoam",71},{"WantsToSitDown",72},{"WantsToInteract",73},{"WantsToSocialize",74},{"WantsToSleep",75},{"WantsToEat",76},{"WantsToIdle",77}});
    f.enumeration("keen::ecs::PathWalkerState",{{"TargetReached",88},{"TargetNotReachable",89}});
    f.enumeration("keen::ecs::PathfindingResult",{{"None",90},{"PathFound",91},{"NoPathFound",92},{"NoFreePath",93},{"NoOccupiedPath",94},{"NoStartNodeFound",95},{"NoTargetNodeFound",96},{"MaxIterationsReached",97},{"OpenListOutOfMemory",98},{"NodesOutOfMemory",99}});
    f.set(e,"DynamicActiveNpcState","state",uint8_t{37});f.set(e,"DynamicActiveNpcState","previousState",uint8_t{38});f.set(e,"DynamicActiveNpcState","decision",uint8_t{75});
    f.set(e,"ActiveNpcState","npcId.value",e+1000,true);f.set(e,"ActiveNpcState","roamingSetup.maxRadiusFromSpawn",20.f,true);
    f.set(e,"ActiveNpcState","searchTargetSetup.targetRadius",3.f,true);f.set(e,"ActiveNpcState","searchTargetSetup.bedRadius",4.f,true);
    f.set(e,"ActiveNpcStateSaved","spawnPosition",Vec3{1,2,3});f.set(e,"ActiveNpcStateSaved","overrideRoamingRange",true);f.set(e,"ActiveNpcStateSaved","roamingRange",12.f);
    f.set(e,"NpcCommon","interactionStates",uint8_t{4});f.set(e,"NpcCommon","closestPlayerDistance",150.f);f.set(e,"NpcCommon","currentTargetPosition",Vec3{4,5,6});
    f.set(e,"DynamicPathWalker","state",uint8_t{88});f.set(e,"DynamicPathWalker","lastPathfindingResult",uint8_t{92});f.set(e,"DynamicPathWalker","lastResultTick",123u);
    f.set(e,"DynamicPathWalker","targetPosition",Vec3{7,8,9});f.set(e,"DynamicPathWalker","originalTargetPosition",Vec3{10,11,12});
}
void boot(Fixture& f,KilnApi& core) {
    caps.header={sizeof caps,1};
    caps.report=[](KilnOwner,KilnStr,uint32_t,uint32_t,KilnStr)->KilnResult{++notifications;return KILN_OK;};
    hooks.header={sizeof hooks,1};
    hooks.subscribe_owner_retiring=[](KilnOwner,KilnOwnerRetiringFn fn,void*,KilnHandle* h)->KilnResult{retired=fn;*h=2;return KILN_OK;};
    core.service=[](KilnStr name,uint32_t)->const void*{if(sv(name)==KILN_CAPS_SERVICE)return &caps; if(sv(name)==KILN_HOOKS_SERVICE)return &hooks; return Fixture::current->service(name);};
    core.post=[](KilnOwner o,KilnTaskFn,void*)->KilnResult{return o==Fixture::current->revoked?KILN_ERR_REVOKED:KILN_OK;};
    core.subscribe_world=[](KilnOwner,KilnWorldEventFn fn,void*,KilnHandle* h)->KilnResult{stopped=fn;*h=1;return KILN_OK;};
    g_api=&core;motion_ready();npc(f,10);
}
void snapshot(Fixture& f) {
    KilnNpcMotionSnapshot s{};s.size=sizeof s;
    CHECK(npc_motion_api(10,&s)==KILN_OK);
    // A caps subscriber can call villager_moving. It must not start inside the movement model's locked snapshot.
    CHECK(notifications==0);motion_pre();CHECK(notifications==1);
    CHECK(s.npc_id==1010 && s.state==7 && s.previous_state==8 && s.decision==5);
    CHECK(s.walker_state==8 && s.path_result==2 && s.last_result_tick==123);CHECK(s.home.x==1 && s.home.z==3 && s.walker_target.y==8);
    CHECK(s.flags==3 && s.interaction_flags==0 && s.closest_player_distance==150 && s.roaming_range==12 && s.override_roaming_range);
    CHECK(std::string(s.display_name)=="Villager 10");
    f.set(10,"NpcCommon","interactionStates",uint8_t{2});
    CHECK(npc_motion_api(10,&s)==KILN_OK && s.interaction_flags==1);
    f.tick=false;CHECK(npc_motion_api(10,&s)==KILN_ERR_WRONG_THREAD);f.tick=true;
    CHECK(npc_motion_api(999,&s)==KILN_ERR_NOT_FOUND && s.reason[0] && s.display_name[0]);
    auto& values=f.types.at("keen::active_npc::State")->values;auto saved=values;values.erase(values.begin()+8); // Sleep absent: never silently translate into moving/awake
    CHECK(npc_motion_api(10,&s)==KILN_ERR_UNAVAILABLE && s.reason[0]);values=saved;
    auto& record=f.records.at({10,"ActiveNpcStateSaved",false});auto bytes=record;record.resize(20);
    CHECK(npc_motion_api(10,&s)==KILN_ERR_UNAVAILABLE && s.reason[0]);record=bytes;
}
void commands(Fixture& f) {
    std::vector<KilnNpcCommand> emitted;auto emit=[&](const auto& c){emitted.push_back(c);return true;};
    CHECK(npc_go_to_api(5,10,{1,2,3})==KILN_OK);CHECK(npc_go_to_api(5,10,{4,5,6})==KILN_OK);
    motion_emit(emit);CHECK(emitted.size()==1 && emitted[0].position.x==4 && emitted[0].type==KILN_NPC_CMD_GOTO && emitted[0].npc_id==1010);
    CHECK(npc_go_to_drop_api(5,10)==KILN_ERR_NOT_FOUND);
    CHECK(npc_go_to_api(5,10,{7,8,9})==KILN_OK);CHECK(npc_go_to_api(6,10,{10,11,12})==KILN_OK);
    CHECK(npc_go_to_drop_api(7,10)==KILN_ERR_NOT_FOUND);CHECK(npc_go_to_drop_api(5,10)==KILN_OK);
    motion_emit(emit);CHECK(emitted.size()==2 && emitted.back().position.x==10);
    CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_OK);motion_emit([](const auto&){return false;});motion_emit(emit);CHECK(emitted.size()==3);
    CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_OK);++f.generations[10];motion_emit(emit);CHECK(emitted.size()==3);CHECK(npc_go_to_drop_api(5,10)==KILN_ERR_NOT_FOUND);
    CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_OK);f.revoked=5;CHECK(retired);if (retired) retired(5,nullptr);motion_emit(emit);CHECK(emitted.size()==3);CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_ERR_REVOKED);f.revoked=0;
    CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_OK);KilnWorldEvent stop{sizeof stop,KILN_WORLD_STOPPING,KILN_WORLD_SERVER,1,1};stopped(&stop,nullptr);motion_emit(emit);CHECK(emitted.size()==3);
    CHECK(npc_go_to_api(5,10,{1,0,0})==KILN_ERR_UNAVAILABLE);stop.event=KILN_WORLD_STARTED;stopped(&stop,nullptr);
    for(uint32_t o=20;o<70;++o)CHECK(npc_go_to_api(o,10,{double(o),0,0})==KILN_OK);
    for(int i=0;i<50;++i)motion_emit(emit);
    CHECK(emitted.size()==53); // no request quota, one command/NPC/step
}
template<class T> T raw(Fixture& f,const char* c,size_t off){T v{};std::memcpy(&v,f.records.at({20,c,false}).data()+off,sizeof v);return v;}
void enemy(Fixture& f) {
    auto* u32=f.type("u32",4,KILN_TYPE_U32);auto* u8=f.type("u8",1,KILN_TYPE_U8);
    auto* id=f.type("EntityId",4);id->fields={{"id",0,u32}};
    f.array("DynamicAggro","targets","keen::ecs::AggroTarget",32,2,{{"state",3,u8},{"aggro",8,u32},{"entityId",20,id}});
    f.array("SelectedTargets","targets","SelectedTarget",32,1,{{"targetEntityId",4,id},{"targetRootEntityId",12,id}});
    f.enumeration("keen::ecs::AggroTargetState",{{"Unknown",17}});f.enumeration("keen::enemy01::State",{{"Idle",21},{"Combat",22}});
    f.present(20,"DynamicAggro");f.present(20,"SelectedTargets");f.present(100,"PlayerState");
    auto put=[&](const char* c,size_t off,auto v){std::memcpy(f.records.at({20,c,false}).data()+off,&v,sizeof v);};
    for(int i=0;i<2;++i){put("DynamicAggro",i*32+3,uint8_t{9});put("DynamicAggro",i*32+8,10.f);put("DynamicAggro",i*32+20,100u+i);}
    put("SelectedTargets",4,100u);put("SelectedTargets",12,100u);
    f.set(20,"DynamicEnemy01BehaviorState","state",uint8_t{22});
}
void calm(Fixture& f) {
    KilnStr reason{};f.tick=false;CHECK(calm_ready_api(&reason)==KILN_ERR_WRONG_THREAD);f.tick=true;
    enemy(f);CHECK(calm_ready_api(&reason)==KILN_OK);
    KilnCreatureCalmResult r{};r.size=sizeof r;auto saved=f.records.at({20,"DynamicAggro",false});
    f.tick=false; CHECK(calm_api(7,20,KILN_CREATURE_CALM_PLAYERS,&r)==KILN_ERR_WRONG_THREAD && f.writes.empty()); f.tick=true;
    f.world.in_program=[] {return 1u;}; CHECK(calm_api(7,20,KILN_CREATURE_CALM_PLAYERS,&r)==KILN_ERR_WRONG_THREAD && f.writes.empty()); f.world.in_program=nullptr;
    // Production Gate returns an OK ticket even for a refused write. No bytes changed: do not mark them.
    auto write=f.gate.write;auto result=f.gate.result;
    f.gate.write=[](KilnOwner,const KilnGateWrite*,uint64_t* ticket)->KilnResult{*ticket=42;return KILN_OK;};
    f.gate.result=[](uint64_t,KilnGateResult* out)->KilnResult{out->outcome=KILN_GATE_REFUSED;return KILN_OK;};
    CHECK(calm_api(7,20,KILN_CREATURE_CALM_PLAYERS,&r)==KILN_ERR_UNAVAILABLE && r.reason.len && marked.empty());
    f.gate.write=write;f.gate.result=result;
    CHECK(calm_api(7,20,KILN_CREATURE_CALM_PLAYERS,&r)==KILN_OK);CHECK(r.slots==1 && r.dropped==100 && r.display_name[0]);
    CHECK(raw<uint32_t>(f,"DynamicAggro",20)==0 && raw<uint8_t>(f,"DynamicAggro",3)==17 && raw<float>(f,"DynamicAggro",8)==0);
    CHECK(raw<uint32_t>(f,"DynamicAggro",52)==101 && raw<float>(f,"DynamicAggro",40)==10);
    CHECK(raw<uint32_t>(f,"SelectedTargets",4)==0 && raw<uint32_t>(f,"SelectedTargets",12)==0);
    CHECK(f.writes.size()==6 && std::get<0>(f.writes[0])==7);CHECK(!marked.empty() && (marked.back().second&MK_AGGRO) && (marked.back().second&MK_TARGETS));
    auto after=f.records.at({20,"DynamicAggro",false});for(size_t i=0;i<after.size();++i)if(i!=3 && !(i>=8 && i<12) && !(i>=20 && i<24))CHECK(after[i]==saved[i]);
    CHECK(calm_api(7,20,KILN_CREATURE_CALM_ALL,&r)==KILN_OK && r.slots==1);CHECK(raw<uint32_t>(f,"DynamicAggro",52)==0);
    enemy(f);const auto count=f.writes.size();auto selected=f.types.at("SelectedTarget")->fields;f.types.at("SelectedTarget")->fields.pop_back();
    CHECK(calm_api(7,20,KILN_CREATURE_CALM_ALL,&r)==KILN_ERR_UNAVAILABLE && r.reason.len);CHECK(f.writes.size()==count);f.types.at("SelectedTarget")->fields=selected;
    const auto width=f.types.at("u8")->bytes;f.types.at("u8")->bytes=2;
    CHECK(calm_ready_api(&reason)==KILN_ERR_UNAVAILABLE && reason.len);
    CHECK(calm_api(7,20,KILN_CREATURE_CALM_ALL,&r)==KILN_ERR_UNAVAILABLE && r.reason.len);
    CHECK(f.writes.size()==count);f.types.at("u8")->bytes=width;
    marked.clear(); f.fail_write=f.writes.size()+1;CHECK(calm_api(7,20,KILN_CREATURE_CALM_ALL,&r)==KILN_ERR_UNAVAILABLE && r.reason.len);CHECK(r.slots==0 && r.dropped==0);CHECK(marked.size()==1 && marked[0].second==MK_AGGRO);f.fail_write=-1;
    f.types.erase("keen::ecs::AggroTargetState");CHECK(calm_ready_api(&reason)==KILN_ERR_UNAVAILABLE && reason.len);
}
}
int main(){Fixture f;KilnApi core{};boot(f,core);snapshot(f);commands(f);calm(f);std::printf("kiln.creatures motion: %d checks, %d failed\n",checks,failures);return failures?1:0;}
