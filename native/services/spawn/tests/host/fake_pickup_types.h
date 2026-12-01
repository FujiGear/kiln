// SPDX-License-Identifier: MIT
// A fake kiln.types holding the item pickup components as the reflection of server 26430253 (= client 26430625) and of
// server 27054986 has them (read from the exes' type tables: keen::ecs::PickupItem 28 bytes with itemId, and since
// 27054986 PickupItem 20 bytes without it, PickupItemData 8, DynamicRuntimePickupItem { PickupItemData data }).
#pragma once
#include <cstring>
#include <string_view>
#include <vector>

#include "services/kiln_types.h"

namespace fake_pickup_types {
struct Field { const char* name; const char* type; uint64_t offset; };
struct Type { const char* qname; uint8_t kind; uint32_t size; uint32_t hash; std::vector<Field> fields; };
inline const std::vector<Type> kOld = {
    {"keen::ecs::PickupItem", KILN_TYPE_STRUCT, 28, 0x08775a90u,
     {{"itemId", "keen::ItemId", 0}, {"item", "keen::ItemReference", 4}, {"level", "keen::uint32", 20},
      {"rarity", "keen::ItemRarity", 24}, {"pickupAmount", "keen::uint16", 26}}},
    {"keen::ItemId", KILN_TYPE_U32, 4, 0, {}}, {"keen::ItemReference", KILN_TYPE_STRUCT, 16, 0, {}},
    {"keen::uint32", KILN_TYPE_U32, 4, 0, {}}, {"keen::uint16", KILN_TYPE_U16, 2, 0, {}},
    {"keen::ItemRarity", KILN_TYPE_ENUM, 1, 0, {}},
};
inline const std::vector<Type> kNew = {
    {"keen::ecs::PickupItem", KILN_TYPE_STRUCT, 20, 0x08775a90u,
     {{"item", "keen::ItemReference", 0}, {"level", "keen::uint8", 16}, {"rarity", "keen::ItemRarity", 17},
      {"pickupAmount", "keen::uint16", 18}}},
    {"keen::ecs::PickupItemData", KILN_TYPE_STRUCT, 8, 0x0da38d98u,
     {{"itemId", "keen::ItemId", 0}, {"level", "keen::uint8", 4}, {"rarity", "keen::ItemRarity", 5},
      {"pickupAmount", "keen::uint16", 6}}},
    {"keen::ecs::DynamicRuntimePickupItem", KILN_TYPE_STRUCT, 8, 0xc6bfba33u, {{"data", "keen::ecs::PickupItemData", 0}}},
    {"keen::ecs::RuntimePickupItem", KILN_TYPE_STRUCT, 8, 0x334f689au, {{"data", "keen::ecs::PickupItemData", 0}}},
    {"keen::ItemId", KILN_TYPE_U32, 4, 0, {}}, {"keen::ItemReference", KILN_TYPE_STRUCT, 16, 0, {}},
    {"keen::uint8", KILN_TYPE_U8, 1, 0, {}}, {"keen::uint16", KILN_TYPE_U16, 2, 0, {}},
    {"keen::ItemRarity", KILN_TYPE_ENUM, 1, 0, {}},
};
inline const std::vector<Type>* g_build = &kOld;
inline const KilnType* find(std::string_view q) {
    for (const Type& t : *g_build)
        if (q == t.qname) return reinterpret_cast<const KilnType*>(&t);
    return nullptr;
}
inline const KilnType* KILN_CALL by_name(KilnStr n) { return find(std::string_view(n.ptr, n.len)); }
inline KilnResult KILN_CALL info(const KilnType* ty, KilnTypeInfo* out) {
    const auto* t = reinterpret_cast<const Type*>(ty);
    out->kind = t->kind;
    out->type_size = t->size;
    out->hash = t->hash;
    out->field_count = static_cast<uint32_t>(t->fields.size());
    out->qualified_name = KilnStr{t->qname, std::strlen(t->qname)};
    out->inner = nullptr;
    return KILN_OK;
}
inline KilnResult KILN_CALL field(const KilnType* ty, uint32_t i, KilnTypeField* out) {
    const auto* t = reinterpret_cast<const Type*>(ty);
    if (i >= t->fields.size()) return KILN_ERR_NOT_FOUND;
    out->name = KilnStr{t->fields[i].name, std::strlen(t->fields[i].name)};
    out->type = find(t->fields[i].type);
    out->offset = t->fields[i].offset;
    return out->type ? KILN_OK : KILN_ERR_NOT_FOUND;
}
inline const KilnTypesApi* types() {
    static KilnTypesApi api = [] {
        KilnTypesApi a{};
        a.header.size = sizeof a;
        a.header.version = KILN_TYPES_VERSION;
        a.type_by_name = &by_name;
        a.type_info = &info;
        a.type_field = &field;
        return a;
    }();
    return &api;
}
}  // namespace fake_pickup_types
