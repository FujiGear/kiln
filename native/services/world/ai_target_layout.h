// SPDX-License-Identifier: MIT
// ai.target's layout on the running build (ai_target_codec.h's Layout), read by name from the game's own reflection
// (kiln.types), the way kiln.combat's shelter reads the same components for its scan. Every field the binder writes or
// guards is checked against its reflected type: found by name, a whole element of its array, the width and kind the
// codec writes (EntityId: a 32-bit id; keen::Time: one signed 64-bit count, "never" = INT64_MAX; changeCounter: uint16;
// flags: one byte), and the whole layout against the codec's relations (ai_target_codec.h invalid()). Anything else, a
// missing kiln.types included, is an unknown layout with the reason: the binder then refuses every operation and the
// rows that need it say why (gate:unmapped for frame[e:<id>].ai.target, combat.shelter's aggro, PreferTarget).
// Server 26430253 / client 26430625: DynamicAggro 0xb20 (6 x AggroTarget 0x1b0, entityId +0x34; path queries +0xa20
// x 0x28, nextCheckTime +8; next target change +0xb10; allowTargetSwitches +0xb18), SelectedTargets 0x888 (16 x
// TargetInfo 0x88: targetEntityId +0x64, changeCounter +0x80, flags +0x82). Server 27054986: DynamicAggro 0xaf0
// (AggroTarget 0x1a8, path queries +0x9f0, next change +0xae0, allowTargetSwitches +0xae8), SelectedTargets as before.
// Host test: tests/ai_target_layout_test.cpp (the reflection of both builds).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "ai_target_codec.h"
#include "services/kiln_types.h"

namespace kw::aitarget {

namespace reflect {
struct Type {
    const KilnType* handle = nullptr;
    KilnTypeInfo info{};
};
// `t` with its typedefs taken off (handle null: kiln.types could not describe it)
inline Type resolve(const KilnTypesApi* api, const KilnType* t) {
    for (int depth = 0; t && depth < 8; ++depth) {
        KilnTypeInfo info{};
        info.size = sizeof info;
        if (api->type_info(t, &info) != KILN_OK) return Type{};
        if (info.kind != KILN_TYPE_TYPEDEF) return Type{t, info};
        t = info.inner;
    }
    return Type{};
}
inline Type named(const KilnTypesApi* api, const char* name) {
    return resolve(api, api->type_by_name(KilnStr{name, std::strlen(name)}));
}
// A field of the struct `s` (or of one of its base classes) by name: its offset in `s` and its type (typedefs taken off)
inline bool field(const KilnTypesApi* api, const Type& s, std::string_view name, size_t* offset, Type* type) {
    Type at = s;
    for (int depth = 0; at.handle && at.info.kind == KILN_TYPE_STRUCT && depth < 8; ++depth) {
        for (uint32_t i = 0; i < at.info.field_count; ++i) {
            KilnTypeField f{};
            if (api->type_field(at.handle, i, &f) != KILN_OK || !f.name.ptr || f.name.len != name.size() ||
                std::memcmp(f.name.ptr, name.data(), name.size()) != 0)
                continue;
            *type = resolve(api, f.type);
            *offset = static_cast<size_t>(f.offset);  // base classes sit at 0 in the game's single inheritance
            return type->handle != nullptr;
        }
        at = resolve(api, at.info.inner);
    }
    return false;
}
// A scalar of `kind` and `bytes`, or a struct whose one field at 0 is (EntityId { uint32 id }, Time { sint64 value })
inline bool scalar(const KilnTypesApi* api, const Type& t, uint8_t kind, uint32_t bytes, int depth = 0) {
    if (!t.handle || t.info.type_size != bytes) return false;
    if (t.info.kind == kind) return true;
    if (t.info.kind != KILN_TYPE_STRUCT || t.info.field_count != 1 || t.info.inner || depth > 4) return false;
    KilnTypeField f{};
    return api->type_field(t.handle, 0, &f) == KILN_OK && f.offset == 0 && scalar(api, resolve(api, f.type), kind, bytes, depth + 1);
}
// A StaticArray of structs: its element (typedefs off) and how many it holds (its size over the element's, exactly)
inline bool array_of(const KilnTypesApi* api, const Type& t, Type* element, size_t* count) {
    if (!t.handle || t.info.kind != KILN_TYPE_STATIC_ARRAY) return false;
    *element = resolve(api, t.info.inner);
    if (!element->handle || element->info.kind != KILN_TYPE_STRUCT || !element->info.type_size ||
        t.info.type_size % element->info.type_size)
        return false;
    *count = t.info.type_size / element->info.type_size;
    return *count > 0;
}
}  // namespace reflect

// The layout of this build from kiln.types; false (out unchanged) with why when kiln.types, a type or a field is missing
// or not what the codec writes.
inline bool read_layout(const KilnTypesApi* api, Layout* out, std::string* why) {
    using namespace reflect;
    const auto no = [&](const std::string& what) {
        if (why) *why = what;
        return false;
    };
    if (!api || api->header.size < offsetof(KilnTypesApi, type_field) + sizeof(void*) || !api->type_by_name ||
        !api->type_info || !api->type_field)
        return no("kiln.types is not loaded");
    Layout l;
    const Type aggro = named(api, "keen::ecs::DynamicAggro"), sel = named(api, "keen::ecs::SelectedTargets");
    if (!aggro.handle || aggro.info.kind != KILN_TYPE_STRUCT) return no("keen::ecs::DynamicAggro is not a reflected struct on this build");
    if (!sel.handle || sel.info.kind != KILN_TYPE_STRUCT) return no("keen::ecs::SelectedTargets is not a reflected struct on this build");
    l.aggro_size = aggro.info.type_size, l.selected_size = sel.info.type_size;
    const auto need = [&](const Type& s, const char* owner, const char* name, size_t* offset, Type* type) {
        if (field(api, s, name, offset, type)) return true;
        if (why) *why = std::string(owner) + "." + name + " is not reflected on this build";
        return false;
    };
    // DynamicAggro: its slots and their path queries (one per slot), the switch timer and the switch flag
    Type t, slot, query, info;
    size_t queries = 0;
    if (!need(aggro, "DynamicAggro", "targets", &l.targets, &t)) return false;
    if (!array_of(api, t, &slot, &l.target_count)) return no("DynamicAggro.targets is not a StaticArray of AggroTarget");
    l.target_stride = slot.info.type_size;
    if (!need(slot, "AggroTarget", "entityId", &l.target_entity, &t)) return false;
    if (!scalar(api, t, KILN_TYPE_U32, 4)) return no("AggroTarget.entityId is not a 32-bit entity id");
    if (!need(aggro, "DynamicAggro", "pathQueries", &l.queries, &t)) return false;
    if (!array_of(api, t, &query, &queries)) return no("DynamicAggro.pathQueries is not a StaticArray of AggroTargetPathQuery");
    if (queries != l.target_count) return no("DynamicAggro has not one path query per target slot");
    l.query_stride = query.info.type_size;
    if (!need(query, "AggroTargetPathQuery", "nextCheckTime", &l.query_next, &t)) return false;
    if (!scalar(api, t, KILN_TYPE_S64, 8)) return no("AggroTargetPathQuery.nextCheckTime is not a 64-bit time");
    if (!need(aggro, "DynamicAggro", "nextAllowedTargetChangeTime", &l.switch_timer, &t)) return false;
    if (!scalar(api, t, KILN_TYPE_S64, 8)) return no("DynamicAggro.nextAllowedTargetChangeTime is not a 64-bit time");
    if (!need(aggro, "DynamicAggro", "allowTargetSwitches", &l.allow_switches, &t)) return false;
    if (t.info.type_size != 1 || t.info.kind != KILN_TYPE_BOOL)
        return no("DynamicAggro.allowTargetSwitches is not a one-byte bool");
    // SelectedTargets: the first TargetInfo is the selection
    if (!need(sel, "SelectedTargets", "targets", &l.infos, &t)) return false;
    if (!array_of(api, t, &info, &l.info_count)) return no("SelectedTargets.targets is not a StaticArray of TargetInfo");
    l.info_stride = info.info.type_size;
    if (!need(info, "TargetInfo", "targetEntityId", &l.info_entity, &t)) return false;
    if (!scalar(api, t, KILN_TYPE_U32, 4)) return no("TargetInfo.targetEntityId is not a 32-bit entity id");
    if (!need(info, "TargetInfo", "changeCounter", &l.info_counter, &t)) return false;
    if (!scalar(api, t, KILN_TYPE_U16, 2)) return no("TargetInfo.changeCounter is not a uint16");
    if (!need(info, "TargetInfo", "flags", &l.info_flags, &t)) return false;
    if (t.info.type_size != 1 || (t.info.kind != KILN_TYPE_BITMASK8 && t.info.kind != KILN_TYPE_U8))
        return no("TargetInfo.flags is not a one-byte mask");
    if (const char* bad = invalid(l)) return no(std::string("it does not fit: ") + bad);
    *out = l;
    return true;
}

// One line for kiln.log: where the binder reads and writes on this build.
inline std::string describe(const Layout& l) {
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  "DynamicAggro 0x%zx (%zu slots +0x%zx x 0x%zx, entityId +0x%zx; path queries +0x%zx x 0x%zx, next check "
                  "+0x%zx; next target change +0x%zx; allowTargetSwitches +0x%zx), SelectedTargets 0x%zx (%zu x TargetInfo "
                  "0x%zx at +0x%zx: entity +0x%zx, counter +0x%zx, flags +0x%zx)",
                  l.aggro_size, l.target_count, l.targets, l.target_stride, l.target_entity, l.queries, l.query_stride,
                  l.query_next, l.switch_timer, l.allow_switches, l.selected_size, l.info_count, l.info_stride, l.infos,
                  l.info_entity, l.info_counter, l.info_flags);
    return buf;
}

}  // namespace kw::aitarget
