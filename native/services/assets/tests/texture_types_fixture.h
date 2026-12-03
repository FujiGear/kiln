// SPDX-License-Identifier: MIT
// Hand-made type-provider fixture. Numeric offsets here describe test bytes, never runtime fallbacks.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "services/kiln_types.h"

namespace texture_fixture {
struct Field { std::string name, type; uint64_t offset; };
struct Value { std::string name; int64_t value; };
struct Type {
    std::string name;
    uint32_t size;
    uint8_t kind;
    std::vector<Field> fields;
    std::vector<Value> values;
};
inline bool available = true;
inline std::map<std::string, Type>& types() {
    static std::map<std::string, Type> t = [] {
        std::map<std::string, Type> m;
        auto add = [&](const char* name, uint32_t size, uint8_t kind, std::vector<Field> fields = {}, std::vector<Value> values = {}) {
            m.emplace(name, Type{name, size, kind, std::move(fields), std::move(values)});
        };
        add("keen::uint8", 1, KILN_TYPE_U8);
        add("keen::uint16", 2, KILN_TYPE_U16);
        add("keen::uint32", 4, KILN_TYPE_U32);
        add("keen::uint2", 8, KILN_TYPE_STRUCT, {{"x", "keen::uint32", 0}, {"y", "keen::uint32", 4}});
        add("keen::bool", 1, KILN_TYPE_BOOL);
        add("keen::ContentHash", 16, KILN_TYPE_STRUCT);
        add("keen::ResourceContentReference", 32, KILN_TYPE_STRUCT, {{"hash", "keen::ContentHash", 0}});
        add("keen::TextureType", 1, KILN_TYPE_ENUM, {}, {{"Texture2D", 1}});
        add("keen::PixelFormat", 1, KILN_TYPE_ENUM, {}, {{"R8G8B8A8_unorm", 37}});
        add("keen::UiTextureResource", 56, KILN_TYPE_STRUCT,
            {{"data", "keen::ResourceContentReference", 0}, {"size", "keen::uint2", 40}, {"type", "keen::TextureType", 48},
             {"format", "keen::PixelFormat", 49}, {"levelCount", "keen::uint8", 50}, {"isTiled", "keen::bool", 51}});
        add("keen::RenderTextureResource", 72, KILN_TYPE_STRUCT,
            {{"width", "keen::uint16", 0}, {"height", "keen::uint16", 2}, {"levelCount", "keen::uint8", 8},
             {"format", "keen::PixelFormat", 10}, {"content", "keen::ResourceContentReference", 16}});
        return m;
    }();
    return t;
}
inline KilnStr str(const std::string& s) { return {s.data(), s.size()}; }
inline const KilnType* KILN_CALL by_name(KilnStr name) {
    auto& t = types();
    auto it = t.find(std::string(name.ptr, name.len));
    return it == t.end() ? nullptr : reinterpret_cast<const KilnType*>(&it->second);
}
inline KilnResult KILN_CALL info(const KilnType* p, KilnTypeInfo* out) {
    if (!p || !out) return KILN_ERR_NOT_FOUND;
    const auto& t = *reinterpret_cast<const Type*>(p);
    out->qualified_name = str(t.name);
    out->type_size = t.size;
    out->kind = t.kind;
    out->field_count = static_cast<uint32_t>(t.kind == KILN_TYPE_ENUM ? t.values.size() : t.fields.size());
    return KILN_OK;
}
inline KilnResult KILN_CALL field(const KilnType* p, uint32_t i, KilnTypeField* out) {
    const auto& t = *reinterpret_cast<const Type*>(p);
    if (i >= t.fields.size()) return KILN_ERR_NOT_FOUND;
    const auto& f = t.fields[i];
    out->name = str(f.name);
    out->type = by_name(str(f.type));
    out->offset = f.offset;
    return out->type ? KILN_OK : KILN_ERR_NOT_FOUND;
}
inline KilnResult KILN_CALL value(const KilnType* p, uint32_t i, KilnStr* name, int64_t* out) {
    const auto& t = *reinterpret_cast<const Type*>(p);
    if (i >= t.values.size()) return KILN_ERR_NOT_FOUND;
    *name = str(t.values[i].name);
    *out = t.values[i].value;
    return KILN_OK;
}
inline const KilnTypesApi* api() {
    static const KilnTypesApi a = [] {
        KilnTypesApi a{};
        a.header = {sizeof a, KILN_TYPES_VERSION};
        a.type_by_name = by_name;
        a.type_info = info;
        a.type_field = field;
        a.type_enum = value;
        return a;
    }();
    return available ? &a : nullptr;
}
}  // namespace texture_fixture
