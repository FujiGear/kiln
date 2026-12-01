// SPDX-License-Identifier: MIT
// kiln_game_enum.hpp: the value of one of the game's enum names on the running build, read from its own reflection
// (kiln.types), never a number written into Kiln. A game update renumbers enums (server 27054986 inserted
// BuildingModeFlyHorizonLock at 40 into keen::ecs::PlayerInputType and split keen::ecs::CursorFlag's NoPermission into
// NoPermissionItem / NoPermissionMaterial), so a value Kiln compiled in names another input or refusal there.
//
//   const KilnTypesApi* t = kiln::game_enum::types(api);            // null without kiln.types (it loads after some
//                                                                    // services: ask from on_ready or later)
//   int64_t sprint = kiln::game_enum::value(t, "keen::ecs::PlayerInputType", "Sprint");   // -1: not on this build
//
// A name the build does not have answers -1: the caller turns off only what needs it, and says so. Header-only. Not a
// mod API: Kiln's services share it. Host tests: native/services/rules/rules_test.cpp (a fake kiln.types of server
// 26430253 and of 27054986).
#ifndef KILN_GAME_ENUM_HPP
#define KILN_GAME_ENUM_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "kiln_api.h"
#include "services/kiln_types.h"

namespace kiln::game_enum {

// kiln.types, or null when it is not loaded (or older than its v1 table).
inline const KilnTypesApi* types(const KilnApi* api) {
    if (!api || !api->service) return nullptr;
    const auto* t = static_cast<const KilnTypesApi*>(
        api->service(KilnStr{KILN_TYPES_SERVICE, sizeof(KILN_TYPES_SERVICE) - 1}, KILN_TYPES_VERSION));
    return t && t->header.size >= offsetof(KilnTypesApi, type_enum) + sizeof(t->type_enum) && t->type_by_name &&
                   t->type_info && t->type_enum
               ? t
               : nullptr;
}

// The value of `name` in the enum (or bitmask) `type`, its typedefs taken off; -1 when kiln.types, the type or the name
// is missing on this build. `type` is the qualified name ("keen::ecs::PlayerInputType").
inline int64_t value(const KilnTypesApi* t, std::string_view type, std::string_view name) {
    if (!t) return -1;
    const KilnType* ty = t->type_by_name(KilnStr{type.data(), type.size()});
    KilnTypeInfo ti{};
    for (int i = 0; ty && i < 8; ++i) {
        ti = KilnTypeInfo{};
        ti.size = sizeof ti;
        if (t->type_info(ty, &ti) != KILN_OK) return -1;
        if (ti.kind != KILN_TYPE_TYPEDEF) break;
        ty = ti.inner;
    }
    if (!ty || ti.kind < KILN_TYPE_ENUM || ti.kind > KILN_TYPE_BITMASK64) return -1;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnStr n{};
        int64_t v = 0;
        if (t->type_enum(ty, i, &n, &v) == KILN_OK && n.ptr && n.len == name.size() &&
            std::memcmp(n.ptr, name.data(), name.size()) == 0)
            return v;
    }
    return -1;
}

// An own field of the struct `type` (its typedefs taken off): its offset and its type's size; false when kiln.types, the
// type or the field is missing on this build. For layouts Kiln checks against the build instead of assuming them.
inline bool field(const KilnTypesApi* t, std::string_view type, std::string_view name, uint64_t* offset, uint32_t* size) {
    if (!t || !t->type_field) return false;
    auto strip = [&](const KilnType* ty, KilnTypeInfo* info) -> const KilnType* {
        for (int i = 0; ty && i < 8; ++i) {
            *info = KilnTypeInfo{};
            info->size = sizeof *info;
            if (t->type_info(ty, info) != KILN_OK) return nullptr;
            if (info->kind != KILN_TYPE_TYPEDEF) return ty;
            ty = info->inner;
        }
        return nullptr;
    };
    KilnTypeInfo ti{};
    const KilnType* st = strip(t->type_by_name(KilnStr{type.data(), type.size()}), &ti);
    if (!st || ti.kind != KILN_TYPE_STRUCT) return false;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnTypeField f{};
        if (t->type_field(st, i, &f) != KILN_OK || !f.name.ptr || f.name.len != name.size() ||
            std::memcmp(f.name.ptr, name.data(), name.size()) != 0)
            continue;
        KilnTypeInfo fi{};
        if (!strip(f.type, &fi)) return false;
        *offset = f.offset;
        *size = fi.type_size;
        return true;
    }
    return false;
}

// The size of the type `type` on this build, 0 when kiln.types or the type is missing.
inline uint32_t type_size(const KilnTypesApi* t, std::string_view type) {
    if (!t) return 0;
    const KilnType* ty = t->type_by_name(KilnStr{type.data(), type.size()});
    KilnTypeInfo ti{};
    ti.size = sizeof ti;
    return ty && t->type_info(ty, &ti) == KILN_OK ? ti.type_size : 0;
}

// A bit of a Bitmask<enum>: 1 << value, or 0 when the name is missing (or not a bit of a 32- or 64-bit mask).
inline uint64_t bit(const KilnTypesApi* t, std::string_view type, std::string_view name, unsigned width = 32) {
    const int64_t v = value(t, type, name);
    return v >= 0 && v < static_cast<int64_t>(width) ? uint64_t{1} << v : 0;
}

}  // namespace kiln::game_enum

#endif
