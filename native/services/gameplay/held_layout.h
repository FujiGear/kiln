// SPDX-License-Identifier: MIT
// kiln.gameplay.protect: where a client action's struct lies in PlayerInput, by the action's field name, from kiln.types
// (the game's reflection on the running build), so a held copy of the action (kiln.playerstate's KilnPlayerHeldAction
// payload) can be read with the sigdb offsets the Pre scan uses (protect.cpp held_decide). Nothing of the game's memory
// is read here: tests/held_test.cpp runs it on a made-up type table.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "services/kiln_types.h"

namespace kg::protect {

struct HeldField {
    int64_t base = -1;     // the action's offset in PlayerInput
    int64_t version = -1;  // its versionData's offset in PlayerInput
    uint32_t bytes = 0;    // the action's size
};

namespace held_detail {
inline bool same(KilnStr s, std::string_view n) { return s.ptr && s.len == n.size() && std::memcmp(s.ptr, n.data(), n.size()) == 0; }

// A field's type with its typedefs looked through; null when kiln.types cannot say.
inline const KilnType* plain(const KilnTypesApi* t, const KilnType* type, KilnTypeInfo* info) {
    for (int hop = 0; type && hop < 8; ++hop) {
        *info = KilnTypeInfo{};
        info->size = sizeof *info;
        if (t->type_info(type, info) != KILN_OK) return nullptr;
        if (info->kind != KILN_TYPE_TYPEDEF) return type;
        type = info->inner;
    }
    return nullptr;
}

// The offset of `name` among a struct's own fields; -1 when it has none of that name.
inline int64_t field_offset(const KilnTypesApi* t, const KilnType* type, uint32_t count, std::string_view name,
                            const KilnType** field_type) {
    for (uint32_t i = 0; i < count; ++i) {
        KilnTypeField f{};
        if (t->type_field(type, i, &f) != KILN_OK) break;
        if (!same(f.name, name)) continue;
        if (field_type) *field_type = f.type;
        return static_cast<int64_t>(f.offset);
    }
    return -1;
}
}  // namespace held_detail

// PlayerInput (`player_input`: the hash of its qualified name, as kiln.types and GetComponent key it) keeps the client
// actions in groups of fields (fromClient, fromAdminClient, as kiln.playerstate reads them): the one action named
// `action` among the groups' own fields, a struct with a versionData field. False, with `why`, when kiln.types does not
// list PlayerInput, no group has the action, or more than one has it.
inline bool held_field(const KilnTypesApi* t, uint32_t player_input, std::string_view action, HeldField* out, std::string* why) {
    using namespace held_detail;
    *out = HeldField{};
    auto no = [&](std::string reason) {
        if (why) *why = std::move(reason);
        return false;
    };
    if (!t || t->header.size < offsetof(KilnTypesApi, type_field) + sizeof t->type_field || !t->type_by_hash ||
        !t->type_info || !t->type_field)
        return no("kiln.types is not loaded");
    KilnTypeInfo pi{};
    const KilnType* root = plain(t, t->type_by_hash(player_input), &pi);
    if (!root || pi.kind != KILN_TYPE_STRUCT) return no("kiln.types does not list PlayerInput");
    uint32_t found = 0;
    for (uint32_t g = 0; g < pi.field_count; ++g) {
        KilnTypeField group{};
        if (t->type_field(root, g, &group) != KILN_OK) break;
        KilnTypeInfo gi{};
        const KilnType* gt = plain(t, group.type, &gi);
        if (!gt || gi.kind != KILN_TYPE_STRUCT) continue;
        const KilnType* at_type = nullptr;
        const int64_t at = field_offset(t, gt, gi.field_count, action, &at_type);
        if (at < 0) continue;
        KilnTypeInfo ai{};
        const KilnType* a = plain(t, at_type, &ai);
        if (!a || ai.kind != KILN_TYPE_STRUCT) continue;
        const int64_t v = field_offset(t, a, ai.field_count, "versionData", nullptr);
        if (v < 0 || static_cast<uint64_t>(v) + 4 > ai.type_size) continue;
        if (++found > 1) return no(std::string("PlayerInput has more than one ") + std::string(action));
        out->base = static_cast<int64_t>(group.offset) + at;
        out->version = out->base + v;
        out->bytes = ai.type_size;
    }
    if (!found) return no(std::string("PlayerInput has no client action ") + std::string(action));
    if (static_cast<uint64_t>(out->base) + out->bytes > pi.type_size) {
        *out = HeldField{};
        return no(std::string(action) + " lies outside PlayerInput");
    }
    if (why) why->clear();
    return true;
}

// Whether [off, off + n) lies inside the held field: a sigdb offset of the Pre scan that a held copy can answer.
inline bool held_covers(const HeldField& f, int64_t off, int64_t n) {
    return f.base >= 0 && off >= f.base && n >= 0 && off + n <= f.base + static_cast<int64_t>(f.bytes);
}

}  // namespace kg::protect
