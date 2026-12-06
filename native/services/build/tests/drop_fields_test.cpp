// SPDX-License-Identifier: MIT
#include "../drop_fields.h"
#include "../../../plugins/emf/tests/fake_game_types.h"
#include <cstdio>
#include <vector>
int main() {
    int checks=0,failed=0;
    auto check=[&](bool ok,const char* what){++checks;if(!ok){++failed;std::printf("FAIL %s\n",what);}};
    fake_game_types::Catalog catalog;
    auto types=fake_game_types::api(&catalog);
    for(uint64_t shift:{0u,8u}) {
        catalog.add_struct("keen::BuildingTerraformingConfig",64+shift,{{"materialItem",shift},{"blocksPerLootItemExchangeRate",24+shift}},{16,4});
        catalog.add_struct("keen::TerrainTerraformingConfig",64+shift,{{"terrainItem",4+shift},{"terrainPerLootItemExchangeRate",28+shift}},{16,4});
        auto layout=kb::drop_layouts(&types);
        check(layout.ok() && layout.building.item==shift && layout.terrain.rate==28+shift,"drop fields follow the running reflection, including shifted records");
        std::vector<uint8_t> bytes(layout.terrain.bytes,0);uint8_t guid[16]{};int32_t rate=0;
        bytes[layout.terrain.item]=42;int32_t wanted=3;
        std::memcpy(bytes.data()+layout.terrain.rate,&wanted,4);
        check(kb::copy_drop_fields(layout.terrain,bytes.data(),bytes.size(),guid,&rate) && guid[0]==42 && rate==3,"reflected GUID and integer exchange rate are copied");
        check(!kb::copy_drop_fields(layout.terrain,bytes.data(),bytes.size()-1,guid,&rate),"short config bytes refuse");
        wanted=-1;std::memcpy(bytes.data()+layout.terrain.rate,&wanted,4);
        check(!kb::copy_drop_fields(layout.terrain,bytes.data(),bytes.size(),guid,&rate),"negative exchange rate refuses");
    }
    catalog.add_struct("keen::BuildingTerraformingConfig",64,{{"materialItem",0},{"blocksPerLootItemExchangeRate",24}},{8,4});
    auto layout=kb::drop_layouts(&types);
    check(!layout.ok() && !layout.why.empty(),"a non-GUID-width loot reference turns only drops off with a reason");
    check(!kb::drop_layouts(nullptr).ok(),"no type service never guesses a drop layout");
    std::printf("drop_fields_test: %d checks, %d failures\n",checks,failed);
    return failed?1:0;
}
