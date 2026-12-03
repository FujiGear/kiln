// SPDX-License-Identifier: MIT
// gate: binder frame (reflected transform byte access for kiln.world and its frame binder)
// Since 0.2.0-dev.32.15: transform fields come from kiln.types by name, without historical-offset fallbacks.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

#include "ai_target_layout.h"
#include "services/kiln_world.h"

namespace kw {

constexpr uint32_t kCurrentTransformHash = 0x027ac564u;  // FNV-1a("keen::ecs::CurrentTransform")
constexpr uint32_t kTransformMinSize = 52;  // capacity of the existing transform byte codecs, not an offset fallback

struct TransformSource {
    int64_t position[3] = {-1, -1, -1}, rotation = -1, scale = -1;
    bool fits(int64_t offset, uint32_t width, uint32_t size) const {
        return offset >= 0 && size >= width && static_cast<uint64_t>(offset) <= size - width;
    }
    bool positions(uint32_t size) const {
        return fits(position[0], 8, size) && fits(position[1], 8, size) && fits(position[2], 8, size);
    }
    bool complete(uint32_t size) const { return positions(size) && fits(rotation, 16, size) && fits(scale, 12, size); }
};
inline TransformSource g_transform_source, g_teleport_source;

// Resolve each field independently: a missing orientation must not hold position reads or scale writes.
inline bool read_transform_source(const KilnTypesApi* api, const char* owner, const char* member, uint32_t capacity,
                                  TransformSource* out, std::string* why) {
    using namespace aitarget::reflect;
    *out = TransformSource{};
    auto no = [&](const std::string& reason) { if (why) *why = reason; return false; };
    if (!api || api->header.size < offsetof(KilnTypesApi, type_field) + sizeof(api->type_field) ||
        !api->type_by_name || !api->type_info || !api->type_field) return no("kiln.types is not loaded");
    const Type root = named(api, owner);
    Type wt;
    size_t base = 0;
    if (!root.handle || !field(api, root, member, &base, &wt) || wt.info.kind != KILN_TYPE_STRUCT ||
        base > root.info.type_size || wt.info.type_size > root.info.type_size - base)
        return no(std::string(owner) + "." + member + " is not a reflected transform");
    Type part;
    size_t at = 0;
    if (field(api, wt, "position", &at, &part) && part.info.kind == KILN_TYPE_STRUCT &&
        at <= wt.info.type_size && part.info.type_size <= wt.info.type_size - at) {
        const char* names[] = {"x", "y", "z"};
        for (unsigned i = 0; i < 3; ++i) {
            Type scalar_type;
            size_t offset = 0;
            if (field(api, part, names[i], &offset, &scalar_type) && scalar(api, scalar_type, KILN_TYPE_S64, 8) &&
                offset <= part.info.type_size && 8 <= part.info.type_size - offset &&
                base + at + offset <= capacity && 8 <= capacity - (base + at + offset))
                out->position[i] = static_cast<int64_t>(base + at + offset);
        }
    }
    // The vector codecs copy contiguous float lanes: check their names, scalar kinds and actual lane offsets too.
    auto vector = [&](const char* name, unsigned lanes, int64_t* result) {
        Type v;
        size_t offset = 0;
        if (!field(api, wt, name, &offset, &v) || v.info.kind != KILN_TYPE_STRUCT || v.info.type_size != lanes * 4 ||
            offset > wt.info.type_size || v.info.type_size > wt.info.type_size - offset ||
            base + offset > capacity || v.info.type_size > capacity - (base + offset)) return;
        const char* names[] = {"x", "y", "z", "w"};
        for (unsigned i = 0; i < lanes; ++i) {
            Type lane;
            size_t lane_at = 0;
            if (!field(api, v, names[i], &lane_at, &lane) || lane_at != i * 4 || !scalar(api, lane, KILN_TYPE_F32, 4)) return;
        }
        *result = static_cast<int64_t>(base + offset);
    };
    vector("orientation", 4, &out->rotation);
    vector("scale", 3, &out->scale);
    if (!out->complete(capacity)) return no(std::string(owner) + "." + member + ": missing or incompatible transform field");
    if (why) why->clear();
    return true;
}

inline double fixed_to_metres(int64_t v) { return static_cast<double>(v) / 4294967296.0; }

inline bool transform_position(const uint8_t* p, uint32_t size, KilnVec3* out) {
    if (!p || !out || !g_transform_source.positions(size)) return false;
    int64_t xyz[3];
    for (unsigned i = 0; i < 3; ++i) std::memcpy(&xyz[i], p + g_transform_source.position[i], sizeof xyz[i]);
    *out = {fixed_to_metres(xyz[0]), fixed_to_metres(xyz[1]), fixed_to_metres(xyz[2])};
    return true;
}

// False leaves out untouched. Position-only consumers use transform_position instead.
inline bool transform_decode(const uint8_t* p, uint32_t size, KilnTransform* out) {
    if (!p || !out || !g_transform_source.complete(size)) return false;
    KilnTransform result{};
    transform_position(p, size, &result.position);
    std::memcpy(result.rotation, p + g_transform_source.rotation, sizeof result.rotation);
    std::memcpy(result.scale, p + g_transform_source.scale, sizeof result.scale);
    *out = result;
    return true;
}

}  // namespace kw
