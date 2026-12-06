// SPDX-License-Identifier: MIT
#include "kiln_api.h"
#include "services/kiln_queries.h"
#include "../path_profile.h"
#include "movement_fixture.h"
#include <limits>
static int checks=0,failures=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL %d: %s\n",__LINE__,#c);}}while(0)
int main() {
    using motion_fixture::Fixture;
    Fixture f;KilnApi api{};api.service=[](KilnStr n,uint32_t)->const void*{return Fixture::current->service(n);};
    kiln::movement::Fields fields(&api,&f.world,[](const void* p,void* out,size_t n){std::memcpy(out,p,n);return true;});
    KilnQueryPathRequestEx in{};in.size=sizeof in;in.path.size=sizeof in.path;
    kq::CreatureProfile p;KilnQueryPathPlan plan{};
    CHECK(kq::path_profile(fields,in,p,plan) && plan.moves==KILN_PATH_WALK && plan.display_name[0]);
    in.as_state=KILN_PATH_PROFILE_GUARD;CHECK(!kq::path_profile(fields,in,p,plan) && !fields.why.empty());
    in.as_entity=10;in.as_state=0;CHECK(!kq::path_profile(fields,in,p,plan) && !fields.why.empty());
    f.present(10,"DynamicPathFinder");f.set(10,"PathWalker","horizontalRadius",1.24f,true);f.set(10,"PathWalker","height",2.26f,true);
    f.set(10,"PathWalker","pathNodeRequirements.requiredTypes",17u,true);f.set(10,"PathWalker","pathNodeRequirements.forbiddenTypes",33u,true);
    f.set(10,"Enemy01BehaviorState","movementSetup.defaultMoveTypes",uint16_t{KILN_PATH_JUMP_UP},true);
    f.set(10,"Enemy01BehaviorState","movementSetup.extendedMoveTypes",uint16_t{KILN_PATH_SWIM},true);
    f.set(10,"Enemy01BehaviorState","openDoorSetup.canOpenDoors",true,true);
    const char* names[]={"none","building","collider","walkablePlatform","tar","mud","road","roadCenter","fog","deadlyFog","lava","noNpcMovement","npcAvoid","closedDoor","waterSurface","underWater","waterGround"};
    for(int i=0;i<17;++i)for(const char* prefix:{"defaultCostFactors.","roamingCostFactors."})
        f.set(10,"Enemy01BehaviorState",std::string("pathNodeSetup.")+prefix+names[i],float(i+1+(prefix[0]=='r'?20:0)),true);
    f.set(10,"PathFinder","horizontalStartSearchRadius.halfMeters",1u,true);f.set(10,"PathFinder","verticalStartSearchRadius.halfMeters",8u,true);
    f.set(10,"PathFinder","settings.maxHeightDifferenceSettings.terrain",.25f,true);f.set(10,"PathFinder","settings.maxHeightDifferenceSettings.building",.5f,true);f.set(10,"PathFinder","settings.maxHeightDifferenceSettings.collider",.75f,true);
    p={};CHECK(kq::path_profile(fields,in,p,plan));CHECK(p.required==17 && p.forbidden==33 && p.start[0]==2 && p.start[1]==8);
    CHECK(p.heights[0]==.25f && p.heights[2]==.75f && p.costs[2]==5 && p.costs[19]==14);
    CHECK(plan.horizontal_space==0 && plan.vertical_space==2 && plan.moves==(KILN_PATH_WALK|KILN_PATH_JUMP_UP|KILN_PATH_DOOR));
    CHECK(std::string(plan.display_name)=="Creature 10");
    in.as_state=KILN_PATH_PROFILE_GUARD;in.path.horizontal_space=1.01;in.path.vertical_space=2.01;in.jump_up=3;in.jump_down=7;
    p={};CHECK(kq::path_profile(fields,in,p,plan));CHECK(plan.moves==(KILN_PATH_WALK|KILN_PATH_JUMP_UP|KILN_PATH_DOOR|KILN_PATH_SWIM));
    CHECK(plan.horizontal_space==1.5 && plan.vertical_space==2.5 && plan.jump_up==3 && plan.jump_down==7 && p.costs[19]==34);
    // Infinity is an engine cost sentinel, not a reason for Kiln to reject an otherwise valid profile.
    f.set(10,"Enemy01BehaviorState","pathNodeSetup.roamingCostFactors.lava",std::numeric_limits<float>::infinity(),true);
    p={};CHECK(kq::path_profile(fields,in,p,plan) && std::isinf(p.costs[8]));
    f.records.erase({10,"Enemy01BehaviorState",true});p={};CHECK(!kq::path_profile(fields,in,p,plan) && !fields.why.empty());
    in.as_state=0;p={};CHECK(kq::path_profile(fields,in,p,plan));CHECK(p.costs[0]==1 && p.costs[19]==1);
    std::printf("kiln.queries profiles: %d checks, %d failed\n",checks,failures);return failures?1:0;
}
