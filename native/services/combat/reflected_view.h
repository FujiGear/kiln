// SPDX-License-Identifier: MIT
// Kiln's view of a game struct against the build's reflection (kiln.types), by name (since 0.2.0-dev.32.16): the struct's
// size and each field Kiln reads, where Kiln reads it and at its size. kiln.combat checks its views once at on_ready,
// before the game runs; a view that differs (or a name the build lacks) turns off only what reads it. Header-only and
// free of kiln.combat's internals, so action_speed.cpp, combat.cpp and the host tests share it (all in kiln-combat).
#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

#include "kiln_game_enum.hpp"
#include "services/kiln_types.h"

namespace kc {

// A field of the struct `type` or of one of its bases: kiln.types lists a base's fields on the base, at offsets that are
// the derived struct's (single inheritance, the base first). Its offset and its type's size (typedefs off).
inline bool reflected_field(const KilnTypesApi* T, std::string_view type, std::string_view name, int64_t* offset,
                            uint32_t* size) {
    if (!T || !T->type_by_name || !T->type_info || !T->type_field) return false;
    const KilnType* t = T->type_by_name(KilnStr{type.data(), type.size()});
    for (int depth = 0; t && depth < 16; ++depth) {  // a bounded walk: reflection is data
        KilnTypeInfo ti{};
        ti.size = sizeof ti;
        if (T->type_info(t, &ti) != KILN_OK) return false;
        if (ti.kind == KILN_TYPE_TYPEDEF) {
            t = ti.inner;
            continue;
        }
        if (ti.kind != KILN_TYPE_STRUCT) return false;
        for (uint32_t i = 0; i < ti.field_count; ++i) {
            KilnTypeField f{};
            if (T->type_field(t, i, &f) != KILN_OK || !f.name.ptr || std::string_view(f.name.ptr, f.name.len) != name)
                continue;
            const KilnType* ft = f.type;
            KilnTypeInfo fi{};
            for (int k = 0; ft && k < 8; ++k) {
                fi = KilnTypeInfo{};
                fi.size = sizeof fi;
                if (T->type_info(ft, &fi) != KILN_OK) return false;
                if (fi.kind != KILN_TYPE_TYPEDEF) break;
                ft = fi.inner;
            }
            if (!ft || fi.kind == KILN_TYPE_TYPEDEF) return false;
            *offset = static_cast<int64_t>(f.offset);
            *size = fi.type_size;
            return true;
        }
        t = ti.inner == t ? nullptr : ti.inner;
    }
    return false;
}

// One field of Kiln's view: its name in the game's struct, where Kiln reads it and how many bytes.
struct ViewField {
    const char* name;
    size_t offset, size;
};

// The game's struct `type` is `size` bytes and has every field where Kiln's view reads it, at that size. False with the
// reason when one differs or is missing.
inline bool check_view(const KilnTypesApi* T, const char* type, size_t size, std::initializer_list<ViewField> fields,
                       std::string* why) {
    if (!T) return *why = "kiln.types is not available", false;
    if (kiln::game_enum::type_size(T, type) != size) return *why = std::string(type) + " is not the size of Kiln's view of it", false;
    for (const ViewField& f : fields) {
        int64_t off = -1;
        uint32_t n = 0;
        if (!reflected_field(T, type, f.name, &off, &n) || off != static_cast<int64_t>(f.offset) || n != f.size)
            return *why = std::string(type) + "." + f.name + " is not where Kiln reads it", false;
    }
    return true;
}

}  // namespace kc
