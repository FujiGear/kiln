// SPDX-License-Identifier: MIT
// gate: binder tools (named reflection checks for copied component readers; no hook installation)
#pragma once
#include "kiln_game_enum.hpp"
#include <cstddef>
namespace kiln::tools {
struct AmmoInventorySetup {uint32_t ids[16];uint8_t categories[16],flags,total,available,initialized;};
struct AmmoInventoryLayout {uint8_t generic,virtual_category;};
inline bool ammo_inventory_layout(const KilnApi* api,AmmoInventoryLayout& out) {
    const auto* types=kiln::game_enum::types(api);
    constexpr auto name="keen::ecs::InventorySetup";
    if(kiln::game_enum::type_size(types,name)!=sizeof(AmmoInventorySetup))return false;
    struct Field {const char* name;size_t offset,size;};
    const Field fields[]={
        {"linksEntities",offsetof(AmmoInventorySetup,ids),sizeof(AmmoInventorySetup::ids)},
        {"linksCategories",offsetof(AmmoInventorySetup,categories),sizeof(AmmoInventorySetup::categories)},
        {"inventoryFlags",offsetof(AmmoInventorySetup,flags),sizeof(AmmoInventorySetup::flags)},
        {"genericSlotCount",offsetof(AmmoInventorySetup,total),sizeof(AmmoInventorySetup::total)},
        {"availableSlotCount",offsetof(AmmoInventorySetup,available),sizeof(AmmoInventorySetup::available)},
        {"isInitialized",offsetof(AmmoInventorySetup,initialized),sizeof(AmmoInventorySetup::initialized)},
    };
    for(const auto& field:fields) {
        uint64_t offset=0;uint32_t size=0;
        if(!kiln::game_enum::field(types,name,field.name,&offset,&size)||offset!=field.offset||size!=field.size)return false;
    }
    const auto generic=kiln::game_enum::value(types,"keen::InventoryCategory","Generic");
    const auto virtual_category=kiln::game_enum::value(types,"keen::InventoryCategory","Virtual");
    if(generic<0||generic>UINT8_MAX||virtual_category<0||virtual_category>UINT8_MAX||generic==virtual_category)return false;
    out={uint8_t(generic),uint8_t(virtual_category)};return true;
}
inline bool held_actionbar_offset(const KilnApi* api,size_t bytes,size_t& out) {
    const auto* types=kiln::game_enum::types(api);
    uint64_t selection=0,index=0;uint32_t selection_size=0,index_size=0;
    if(kiln::game_enum::type_size(types,"keen::ecs::SlotSelection")!=bytes||
       !kiln::game_enum::field(types,"keen::ecs::SlotSelection","actionbarSlotSelection",&selection,&selection_size)||
       !kiln::game_enum::field(types,"keen::ActionbarSlotSelection","index",&index,&index_size)||
       index_size!=sizeof(uint8_t)||index>selection_size||index_size>selection_size-index||
       selection>bytes||selection_size>bytes-selection)return false;
    out=size_t(selection+index);return true;
}
} // namespace kiln::tools
