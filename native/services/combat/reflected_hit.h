// SPDX-License-Identifier: MIT
// kiln.combat's reflected layouts (since 0.2.0-dev.32.14): what kiln.combat writes or tests that the build's reflection
// (kiln.types) describes, read once at on_ready (before the game runs): Kiln's WorldTransform view, the two transforms a
// damage request writes into its HitCandidate, and the HitEventFlags bits it sets or reports. A name the build lacks
// turns off only what needs it (transform reads, damage requests, one flag bit), never the hit hooks; nothing falls back
// to a compiled value. Header-only so the host test (tests/reflected_test.cpp) runs it over a fake kiln.types.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "combat_internal.h"
#include "factions.h"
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

// Kiln's WorldTransform (combat_internal.h) against keen::WorldTransform and keen::Quaternion: size, every field Kiln
// reads or writes, and their sizes. False with the reason when one differs or is missing.
inline bool check_transform_layout(const KilnTypesApi* T, std::string* why) {
    if (!T) return *why = "kiln.types is not available", false;
    if (kiln::game_enum::type_size(T, "keen::WorldTransform") != sizeof(WorldTransform))
        return *why = "keen::WorldTransform is not the size of Kiln's view of it", false;
    struct Want {
        const char* type;
        const char* field;
        size_t offset, size;
    };
    const Want want[] = {
        {"keen::WorldTransform", "position", offsetof(WorldTransform, pos), sizeof(WorldTransform::pos)},
        {"keen::WorldTransform", "orientation", offsetof(WorldTransform, rot), sizeof(Quat)},
        {"keen::WorldTransform", "scale", offsetof(WorldTransform, scale), sizeof(WorldTransform::scale)},
        {"keen::Quaternion", "x", offsetof(Quat, x), sizeof(float)},
        {"keen::Quaternion", "y", offsetof(Quat, y), sizeof(float)},
        {"keen::Quaternion", "z", offsetof(Quat, z), sizeof(float)},
        {"keen::Quaternion", "w", offsetof(Quat, w), sizeof(float)},
    };
    for (const Want& w : want) {
        int64_t off = -1;
        uint32_t size = 0;
        if (!reflected_field(T, w.type, w.field, &off, &size) || off != static_cast<int64_t>(w.offset) || size != w.size)
            return *why = std::string(w.type) + "." + w.field + " is not where Kiln reads it", false;
    }
    return true;
}

// What a damage request (damage(), Combat.Damage / Kill) writes into its record besides HitFields: the HitCandidate's two
// transforms. ok false: damage() refuses alone.
struct DamageLayout {
    int64_t target_transform = -1, source_transform = -1;
    bool ok = false;
};

// The HitCandidate's targetTransform and sourceTransform: WorldTransforms (Kiln's view matching, transform_ok) inside the
// captured record size.
inline DamageLayout check_damage_layout(const KilnTypesApi* T, bool transform_ok, int64_t record_size, std::string* why) {
    DamageLayout out;
    if (!transform_ok) return *why = "Kiln's view of keen::WorldTransform does not match this build", out;
    int64_t target = -1, source = -1;
    uint32_t ts = 0, ss = 0;
    if (!reflected_field(T, "keen::ecs::HitCandidate", "targetTransform", &target, &ts) ||
        !reflected_field(T, "keen::ecs::HitCandidate", "sourceTransform", &source, &ss))
        return *why = "keen::ecs::HitCandidate has no targetTransform / sourceTransform on this build", out;
    const auto fits = [record_size](int64_t off, uint32_t n) {
        return off >= 0 && n == sizeof(WorldTransform) && record_size >= n && off <= record_size - static_cast<int64_t>(n);
    };
    if (!fits(target, ts) || !fits(source, ss))
        return *why = "the HitCandidate's transforms are not WorldTransforms inside the hit record", out;
    out.target_transform = target, out.source_transform = source, out.ok = true;
    return out;
}

// The keen::ecs::HitEventFlags bits Kiln sets or tests, by name; 0 = the name is not on this build.
inline HitBits hit_bits(const KilnTypesApi* T) {
    HitBits b;
    b.killing_blow = static_cast<uint32_t>(kiln::game_enum::bit(T, "keen::ecs::HitEventFlags", "WasKillingBlow"));
    b.healing = static_cast<uint32_t>(kiln::game_enum::bit(T, "keen::ecs::HitEventFlags", "WasHealing"));
    b.force_interrupt = static_cast<uint32_t>(kiln::game_enum::bit(T, "keen::ecs::HitEventFlags", "ForceInterrupt"));
    return b;
}

// Whether a damage request can be written on this build: the record's transforms, and the flag bits this request sets
// (a heal needs WasHealing, a forced interrupt ForceInterrupt). Other requests do not need the bits they do not set.
inline bool damage_writable(const DamageLayout& dl, const HitBits& b, bool heal, bool force_interrupt) {
    return dl.ok && (!heal || b.healing) && (!force_interrupt || b.force_interrupt);
}

// One name of keen::FactionType: its number when it fits the Faction component's byte, else -1.
inline int32_t faction_value(const KilnTypesApi* T, const char* name) {
    const int64_t v = kiln::game_enum::value(T, "keen::FactionType", name);
    return v >= 0 && v <= 255 ? static_cast<int32_t>(v) : -1;
}

// keen::FactionType's numbers by name (factions.h).
inline Factions read_factions(const KilnTypesApi* T) {
    Factions f;
    f.player = faction_value(T, "Player");
    f.automated_player = faction_value(T, "AutomatedPlayer");
    f.player_ally = faction_value(T, "PlayerAlly");
    f.environment = faction_value(T, "Environment");
    f.hit_all = faction_value(T, "HitAll");
    f.hit_others = faction_value(T, "HitOthers");
    return f;
}

}  // namespace kc
