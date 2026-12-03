// SPDX-License-Identifier: MIT
#pragma once
// Historical values belong in independent tests, never in a production fallback.
static KilnResult KILN_CALL catalog_fixture_constant(KilnStr name,int64_t* out) {
    static const std::map<std::string,int64_t> values{
        {"ui/ammo.catalog_registry",0x50},{"ui/ammo.catalog_map",0x38},
        {"ui/ammo.catalog_capacity",0x10},{"ui/ammo.catalog_count",0x54},
        {"ui/ammo.catalog_bits",8},{"ui/ammo.catalog_keys",0x28},{"ui/ammo.catalog_values",0x40},
        {"ui/ammo.catalog_category_base",6},{"ui/ammo.catalog_category_delta",2},
        {"ui/ammo.catalog_subtype_first",1},{"ui/ammo.catalog_subtype_delta",1},
        {"ui/ammo.catalog_category",0xcc},{"ui/ammo.catalog_subtype",0xcd},{"ui/ammo.held_info",0x78},
    };
    const auto i=values.find(std::string(name.ptr,name.len));
    if(i==values.end())return KILN_ERR_NOT_FOUND;*out=i->second;return KILN_OK;
}
static bool KILN_CALL catalog_fixture_feature(KilnStr name) {const std::string n(name.ptr,name.len);return n=="ui.ammo.catalog"||n=="ui.ammo.context";}
