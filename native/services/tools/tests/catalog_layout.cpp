// SPDX-License-Identifier: MIT
#include "../catalog_layout.h"
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include "catalog_fixture.h"
static unsigned checks;
#define CHECK(x) do {++checks;if(!(x)){std::cerr<<__LINE__<<": " #x "\n";std::exit(1);}}while(false)
static std::map<std::string,int64_t> overrides;
static KilnResult KILN_CALL constant(KilnStr name,int64_t* out) {
    auto i=overrides.find(std::string(name.ptr,name.len));
    if(i==overrides.end())return catalog_fixture_constant(name,out);*out=i->second;return KILN_OK;
}
int main() {
    KilnApi api{};api.constant=&constant;api.feature=&catalog_fixture_feature;
    kiln::tools::AmmoCatalogLayout layout{};
    CHECK(kiln::tools::ammo_catalog_layout(&api,layout));CHECK(layout.ammo==8&&layout.first==1&&layout.second==2);
    // 83 /5 subtracts a sign-extended imm8. 10 - 2 routes Ammo 8; 3 - 1 routes subtype 2.
    overrides={{"ui/ammo.catalog_category_base",10},{"ui/ammo.catalog_category_delta",254},
               {"ui/ammo.catalog_subtype_first",3},{"ui/ammo.catalog_subtype_delta",255}};
    CHECK(kiln::tools::ammo_catalog_layout(&api,layout));CHECK(layout.ammo==8&&layout.first==3&&layout.second==2);
    overrides["ui/ammo.catalog_category_base"]=0;CHECK(!kiln::tools::ammo_catalog_layout(&api,layout)); // negative category is not a byte
    overrides["ui/ammo.catalog_category_base"]=10;overrides["ui/ammo.catalog_subtype_first"]=255;
    CHECK(!kiln::tools::ammo_catalog_layout(&api,layout)); // no arrow branch for a negative subtype
    std::cout<<"ammo catalog operand semantics: "<<checks<<" checks passed\n";
}
