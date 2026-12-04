// SPDX-License-Identifier: MIT
// gate: binder worldState (kiln.build's prop scale: the layouts it reads from the build's reflection)
// Props placed at a scale (since 0.2.0-dev.32.17, KilnBuildProp.scale, the kiln.caps row build.prop_scale).
//   - The scale a place request asks for: one uniform float, absolute (the scale prop_info reads back); the older
//     104-byte record and 0 leave the template's own scale untouched (a template may have its own, as 1.4); anything
//     not finite or not above 0 is refused, and so is a reserved field that is not 0. No upper limit: mechanism, not
//     policy (what a huge scale does is the calling mod's to judge).
//   - Kiln's view of keen::WorldTransform (the CurrentTransform a prop is spawned with: props.cpp) and the place of
//     keen::ecs::ScaleComponent.uniformScale, both checked against the build's reflection (kiln.types) by name. A view
//     that differs, or a name the build lacks, turns off only build.prop_scale with the reason; nothing falls back to a
//     compiled value, and placement at the template's own size is not affected.
// Why uniform (docs/re/build.md "Prop scale"): the game builds a prop's collider once, when the prop is made, from the
// transform's position, scale x and rotation (INIT programs static_collider and static_collider_client); its scale_init
// (INIT) sets x, y and z from ScaleComponent.uniformScale. Header-only so tests/prop_scale_test.cpp runs it over a fake
// kiln.types.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "kiln_game_enum.hpp"
#include "services/kiln_build.h"
#include "services/kiln_types.h"

namespace kb {

// The absolute scale `p` asks for in *out; 0 = the template's own, untouched (also a zeroed record and the older one).
// KILN_ERR_INVALID_ARGUMENT when it is not finite or not above 0, or `reserved` is not 0.
inline KilnResult prop_scale_arg(const KilnBuildProp* p, float* out) {
    *out = 0.f;
    if (p->size < offsetof(KilnBuildProp, scale) + sizeof(float)) return KILN_OK;
    if (p->size >= offsetof(KilnBuildProp, reserved) + sizeof(uint32_t) && p->reserved != 0)
        return KILN_ERR_INVALID_ARGUMENT;
    const float s = p->scale;
    if (s == 0.f) return KILN_OK;
    if (!std::isfinite(s) || !(s > 0.f)) return KILN_ERR_INVALID_ARGUMENT;
    *out = s;
    return KILN_OK;
}

struct PropScaleView {
    bool ok = false;
    uint64_t scale_component_offset = 0;  // keen::ecs::ScaleComponent.uniformScale
    uint32_t scale_component_size = 0;    // the component's size
    std::string why;                      // when !ok
};

namespace prop_scale_detail {
// The type of `type`'s own field `name`, its typedefs taken off (null when missing).
inline const KilnType* field_type(const KilnTypesApi* T, std::string_view type, std::string_view name) {
    const KilnType* t = T->type_by_name(KilnStr{type.data(), type.size()});
    KilnTypeInfo ti{};
    for (int i = 0; t && i < 8; ++i) {
        ti = KilnTypeInfo{};
        ti.size = sizeof ti;
        if (T->type_info(t, &ti) != KILN_OK) return nullptr;
        if (ti.kind != KILN_TYPE_TYPEDEF) break;
        t = ti.inner;
    }
    if (!t || ti.kind != KILN_TYPE_STRUCT) return nullptr;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnTypeField f{};
        if (T->type_field(t, i, &f) != KILN_OK || !f.name.ptr || f.name.len != name.size() ||
            std::memcmp(f.name.ptr, name.data(), name.size()) != 0)
            continue;
        const KilnType* ft = f.type;
        for (int k = 0; ft && k < 8; ++k) {
            KilnTypeInfo fi{};
            fi.size = sizeof fi;
            if (T->type_info(ft, &fi) != KILN_OK) return nullptr;
            if (fi.kind != KILN_TYPE_TYPEDEF) return ft;
            ft = fi.inner;
        }
        return nullptr;
    }
    return nullptr;
}
inline bool is_float32(const KilnTypesApi* T, const KilnType* t) {
    KilnTypeInfo ti{};
    ti.size = sizeof ti;
    return t && T->type_info(t, &ti) == KILN_OK && ti.kind == KILN_TYPE_F32 && ti.type_size == 4;
}
inline bool at(const KilnTypesApi* T, const char* type, const char* name, uint64_t offset, uint32_t size) {
    uint64_t off = 0;
    uint32_t n = 0;
    return kiln::game_enum::field(T, type, name, &off, &n) && off == offset && n == size;
}
}  // namespace prop_scale_detail

// Kiln's view of keen::WorldTransform (`transform_size` bytes, position at `position`, orientation at `orientation`,
// scale at `scale`: three float32 at 0, 4, 8 of a keen::float3) and keen::ecs::ScaleComponent.uniformScale (a float32
// inside the component) on this build.
inline PropScaleView prop_scale_view(const KilnTypesApi* T, size_t transform_size, size_t position, size_t orientation,
                                     size_t scale) {
    namespace d = prop_scale_detail;
    PropScaleView v;
    if (!T || !T->type_by_name || !T->type_info || !T->type_field) return v.why = "kiln.types is not available", v;
    if (kiln::game_enum::type_size(T, "keen::WorldTransform") != transform_size)
        return v.why = "keen::WorldTransform is not the size of Kiln's view of it", v;
    if (!d::at(T, "keen::WorldTransform", "position", position, 24) ||
        !d::at(T, "keen::WorldTransform", "orientation", orientation, 16))
        return v.why = "keen::WorldTransform's position or orientation is not where Kiln writes it", v;
    const KilnType* s = d::field_type(T, "keen::WorldTransform", "scale");
    KilnTypeInfo si{};
    si.size = sizeof si;
    if (!d::at(T, "keen::WorldTransform", "scale", scale, 12) || !s || T->type_info(s, &si) != KILN_OK ||
        si.kind != KILN_TYPE_STRUCT || std::string_view(si.qualified_name.ptr ? si.qualified_name.ptr : "",
                                                        si.qualified_name.len) != "keen::float3")
        return v.why = "keen::WorldTransform.scale is not a keen::float3 where Kiln writes it", v;
    for (const auto& [axis, off] : {std::pair<const char*, uint64_t>{"x", 0}, {"y", 4}, {"z", 8}})
        if (!d::at(T, "keen::float3", axis, off, 4) || !d::is_float32(T, d::field_type(T, "keen::float3", axis)))
            return v.why = "keen::float3 is not three float32 at 0, 4 and 8", v;
    const uint32_t size = kiln::game_enum::type_size(T, "keen::ecs::ScaleComponent");
    uint64_t off = 0;
    uint32_t n = 0;
    if (!size || !kiln::game_enum::field(T, "keen::ecs::ScaleComponent", "uniformScale", &off, &n) ||
        n != sizeof(float) || off + n > size ||
        !d::is_float32(T, d::field_type(T, "keen::ecs::ScaleComponent", "uniformScale")))
        return v.why = "keen::ecs::ScaleComponent has no float32 uniformScale on this build", v;
    v.ok = true;
    v.scale_component_offset = off;
    v.scale_component_size = size;
    return v;
}

}  // namespace kb
