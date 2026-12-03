// SPDX-License-Identifier: MIT
#pragma once
#include "services/kiln_types.h"
#include <cstring>
#include <string>
namespace component_fixture {
inline bool available=true;
inline uint32_t setup_size=84;
inline uint64_t initialized_offset=83,selection_offset=192;
inline std::string missing_field;
struct Type {const char* name;uint32_t size;uint8_t kind;};
inline Type types[]={{"keen::ecs::InventorySetup",84,KILN_TYPE_STRUCT},
    {"keen::ecs::SlotSelection",216,KILN_TYPE_STRUCT},{"keen::ActionbarSlotSelection",1,KILN_TYPE_STRUCT},
    {"u8",1,KILN_TYPE_U8},{"entities",64,KILN_TYPE_STATIC_ARRAY},{"categories",16,KILN_TYPE_STATIC_ARRAY},
    {"keen::InventoryCategory",1,KILN_TYPE_ENUM}};
inline const KilnType* KILN_CALL by_name(KilnStr name) {
    for(auto& type:types)if(std::string(name.ptr,name.len)==type.name)return reinterpret_cast<const KilnType*>(&type);
    return nullptr;
}
inline KilnResult KILN_CALL info(const KilnType* type,KilnTypeInfo* out) {
    if(!type)return KILN_ERR_NOT_FOUND;
    const auto* t=reinterpret_cast<const Type*>(type);*out={};out->size=sizeof *out;
    out->type_size=t==&types[0]?setup_size:t->size;out->kind=t->kind;
    out->field_count=t==&types[0]?6:t==&types[1]||t==&types[2]?1:t==&types[6]?2:0;
    return KILN_OK;
}
inline KilnResult KILN_CALL field(const KilnType* type,uint32_t index,KilnTypeField* out) {
    const auto* t=reinterpret_cast<const Type*>(type);const char* name=nullptr;size_t target=3;uint64_t offset=0;
    if(t==&types[0]&&index<6) {
        static const char* names[]={"linksEntities","linksCategories","inventoryFlags","genericSlotCount","availableSlotCount","isInitialized"};
        static const uint64_t offsets[]={0,64,80,81,82,83};
        name=names[index];offset=index==5?initialized_offset:offsets[index];target=index==0?4:index==1?5:3;
    } else if(t==&types[1]&&!index){name="actionbarSlotSelection";offset=selection_offset;target=2;}
    else if(t==&types[2]&&!index){name="index";}
    if(!name||missing_field==name)return KILN_ERR_NOT_FOUND;
    *out={{name,std::strlen(name)},reinterpret_cast<const KilnType*>(&types[target]),offset};return KILN_OK;
}
inline KilnResult KILN_CALL value(const KilnType* type,uint32_t index,KilnStr* name,int64_t* out) {
    if(type!=reinterpret_cast<const KilnType*>(&types[6])||index>=2)return KILN_ERR_NOT_FOUND;
    *name=index?KilnStr{"Virtual",7}:KilnStr{"Generic",7};*out=index?5:4;return KILN_OK;
}
inline KilnTypesApi api=[] {KilnTypesApi t{};t.header={sizeof t,KILN_TYPES_VERSION};t.type_by_name=&by_name;
    t.type_info=&info;t.type_field=&field;t.type_enum=&value;return t;}();
inline const void* service(KilnStr name) {return available&&std::string(name.ptr,name.len)==KILN_TYPES_SERVICE?&api:nullptr;}
} // namespace component_fixture
