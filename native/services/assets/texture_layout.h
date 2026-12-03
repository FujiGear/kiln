// SPDX-License-Identifier: MIT
// Texture resource fields come from kiln.types, never from a serialized-header fallback.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "services/kiln_types.h"

namespace ka::texture_layout {

constexpr uint32_t fnv1a(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}
constexpr uint32_t kUiTexture = fnv1a("keen::UiTextureResource");
constexpr uint32_t kRenderTexture = fnv1a("keen::RenderTextureResource");

struct Layout {
    size_t size = 0, hash = 0, width = 0, height = 0, format = 0, levels = 0;
    bool wide_dimensions = false;
};

inline std::string_view text(KilnStr s) { return s.ptr ? std::string_view(s.ptr, s.len) : std::string_view{}; }
inline KilnStr name_of(const char* s) { return {s, std::strlen(s)}; }

inline const KilnTypesApi* type_api(const KilnApi* api) {
    if (!api || !api->service) return nullptr;
    const auto* t = static_cast<const KilnTypesApi*>(api->service(name_of(KILN_TYPES_SERVICE), KILN_TYPES_VERSION));
    return t && t->header.version == KILN_TYPES_VERSION && t->header.size >= offsetof(KilnTypesApi, type_enum) + sizeof(t->type_enum) &&
                   t->type_by_name && t->type_info && t->type_field && t->type_enum ? t : nullptr;
}

// Match both the field name and the type/width actually copied by the reader or writer. Out-of-bounds,
// duplicate or unreadable fields are not usable. The provider owns the immutable type graph.
inline bool field(const KilnTypesApi* api, const KilnType* owner, const char* name, const char* type,
                  size_t width, size_t* offset, std::string* why) {
    KilnTypeInfo info{sizeof info};
    if (!owner || api->type_info(owner, &info) != KILN_OK || info.kind != KILN_TYPE_STRUCT || info.field_count > 4096) {
        *why = "texture reflection: unreadable struct";
        return false;
    }
    bool found = false;
    for (uint32_t i = 0; i < info.field_count; ++i) {
        KilnTypeField f{};
        if (api->type_field(owner, i, &f) != KILN_OK) {
            *why = "texture reflection: unreadable field";
            return false;
        }
        if (text(f.name) != name) continue;
        KilnTypeInfo member{sizeof member};
        if (found || !f.type || api->type_info(f.type, &member) != KILN_OK || text(member.qualified_name) != type ||
            member.type_size != width || f.offset > info.type_size || width > info.type_size - f.offset) {
            *why = std::string("texture reflection: unsupported field ") + name;
            return false;
        }
        *offset = static_cast<size_t>(f.offset);
        found = true;
    }
    if (!found) *why = std::string("texture reflection: missing field ") + name;
    return found;
}

inline bool enum_byte(const KilnTypesApi* api, const char* type, const char* name, uint8_t* value, std::string* why) {
    const KilnType* t = api->type_by_name(name_of(type));
    KilnTypeInfo info{sizeof info};
    if (!t || api->type_info(t, &info) != KILN_OK || info.kind != KILN_TYPE_ENUM || info.type_size != sizeof(uint8_t) ||
        info.field_count > 4096) {
        *why = std::string("texture reflection: unavailable enum ") + type;
        return false;
    }
    bool found = false;
    for (uint32_t i = 0; i < info.field_count; ++i) {
        KilnStr n{};
        int64_t v = 0;
        if (api->type_enum(t, i, &n, &v) != KILN_OK) {
            *why = std::string("texture reflection: unreadable enum ") + type;
            return false;
        }
        if (text(n) != name) continue;
        if (found || v < 0 || v > UINT8_MAX) {
            *why = std::string("texture reflection: unsupported enum value ") + name;
            return false;
        }
        *value = static_cast<uint8_t>(v);
        found = true;
    }
    if (!found) *why = std::string("texture reflection: missing enum value ") + name;
    return found;
}

inline bool load_layout(const KilnTypesApi* api, uint32_t type, Layout* out, std::string* why) {
    if (!api) return *why = "texture reflection: kiln.types unavailable", false;
    const bool ui = type == kUiTexture;
    if (!ui && type != kRenderTexture) return *why = "unrecognised texture resource", false;
    const auto* t = api->type_by_name(name_of(ui ? "keen::UiTextureResource" : "keen::RenderTextureResource"));
    KilnTypeInfo info{sizeof info};
    if (!t || api->type_info(t, &info) != KILN_OK || !info.type_size || info.type_size > (1u << 20))
        return *why = "texture reflection: resource type unavailable", false;
    Layout l;
    l.size = info.type_size;
    l.wide_dimensions = ui;
    const auto* ref = api->type_by_name(name_of("keen::ResourceContentReference"));
    KilnTypeInfo ri{sizeof ri};
    size_t content = 0, hash = 0;
    if (!ref || api->type_info(ref, &ri) != KILN_OK)
        return *why = "texture reflection: content reference type unavailable", false;
    if (!field(api, t, ui ? "data" : "content", "keen::ResourceContentReference", ri.type_size, &content, why) ||
        !field(api, ref, "hash", "keen::ContentHash", sizeof(uint32_t[4]), &hash, why)) return false;
    l.hash = content + hash;
    if (ui) {  // keen::uint2 size: both lanes by name (x = width, y = height), never "width + 4"
        const auto* lanes = api->type_by_name(name_of("keen::uint2"));
        size_t dims = 0, x = 0, y = 0;
        if (!field(api, t, "size", "keen::uint2", sizeof(uint32_t[2]), &dims, why) ||
            !field(api, lanes, "x", "keen::uint32", sizeof(uint32_t), &x, why) ||
            !field(api, lanes, "y", "keen::uint32", sizeof(uint32_t), &y, why)) return false;
        l.width = dims + x;
        l.height = dims + y;
    } else if (!field(api, t, "width", "keen::uint16", sizeof(uint16_t), &l.width, why) ||
               !field(api, t, "height", "keen::uint16", sizeof(uint16_t), &l.height, why)) return false;
    if (!field(api, t, "format", "keen::PixelFormat", sizeof(uint8_t), &l.format, why) ||
        !field(api, t, "levelCount", "keen::uint8", sizeof(uint8_t), &l.levels, why)) return false;
    *out = l;
    return true;
}

// A client retexture reads the original header without applying the pixel decoder's side/mip limits.
struct Header {
    uint32_t w = 0, h = 0, format = 0, levels = 1;
    uint32_t hash[4] = {};
};
inline bool read_header(const Layout& l, const uint8_t* bytes, size_t n, Header* out) {
    if (!bytes || !out || n < l.size) return false;
    Header h;
    std::memcpy(h.hash, bytes + l.hash, sizeof h.hash);
    if (l.wide_dimensions) {
        std::memcpy(&h.w, bytes + l.width, sizeof h.w);
        std::memcpy(&h.h, bytes + l.height, sizeof h.h);
    } else {
        uint16_t w = 0, height = 0;
        std::memcpy(&w, bytes + l.width, sizeof w);
        std::memcpy(&height, bytes + l.height, sizeof height);
        h.w = w;
        h.h = height;
    }
    h.format = bytes[l.format];
    h.levels = bytes[l.levels] ? bytes[l.levels] : 1;
    *out = h;
    return true;
}

}  // namespace ka::texture_layout
