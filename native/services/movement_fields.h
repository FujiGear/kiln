// SPDX-License-Identifier: MIT
// gate: binder frame (read-only, reflected movement facts; no engine offsets are compiled into these reads)
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include "kiln_game_enum.hpp"
#include "services/kiln_world.h"
#include "services/kiln_creatures.h"
#include "services/kiln_content.h"

namespace kiln::movement {
inline KilnStr str(const std::string& s) { return {s.data(), s.size()}; }
class Fields {
public:
    const KilnApi* api;
    const KilnWorldApi* world;
    const KilnTypesApi* types;
    std::function<bool(const void*, void*, size_t)> copy;
    std::string why;
    Fields(const KilnApi* a, const KilnWorldApi* w, std::function<bool(const void*, void*, size_t)> c)
        : api(a), world(w), types(game_enum::types(a)), copy(std::move(c)) {}
    const KilnType* info(const KilnType* t, KilnTypeInfo& i) {
        for (unsigned n = 0; t && n < 32; ++n) {
            i = {}; i.size = sizeof i;
            if (types->type_info(t, &i) != KILN_OK) return nullptr;
            if (i.kind != KILN_TYPE_TYPEDEF) return t;
            t = i.inner;
        }
        return nullptr;
    }
    bool layout(const std::string& component, const std::string& path, uint64_t& offset, uint32_t& size) {
        why.clear();
        if (!types || !types->type_field) return why = "kiln.types fields unavailable", false;
        const std::string q = component.find("::") == std::string::npos ? "keen::ecs::" + component : component;
        auto* t = types->type_by_name(str(q));
        KilnTypeInfo ti{};
        t = info(t, ti);
        if (!t) return why = q + " is missing", false;
        const uint32_t root_size = ti.type_size;
        offset = 0;
        size_t pos = 0;
        while (pos < path.size()) {
            size_t end = path.find_first_of(".[", pos);
            if (end == std::string::npos) end = path.size();
            const std::string name = path.substr(pos, end - pos);
            bool found = false;
            auto* st = t;
            KilnTypeInfo si = ti;
            for (unsigned base = 0; st && base < 32 && !found; ++base) {
                for (uint32_t i = 0; i < si.field_count; ++i) {
                    KilnTypeField f{};
                    if (types->type_field(st, i, &f) != KILN_OK) return false;
                    if (f.name.ptr && std::string(f.name.ptr, f.name.len) == name) {
                        offset += f.offset; t = info(f.type, ti); found = t != nullptr; break;
                    }
                }
                if (!found) st = info(si.inner, si);
            }
            if (!found) return why = q + "." + path + " is missing", false;
            pos = end;
            while (pos < path.size() && path[pos] == '[') {
                const size_t close = path.find(']', pos);
                if (close == std::string::npos || ti.kind != KILN_TYPE_STATIC_ARRAY) return false;
                const auto digits = path.substr(pos + 1, close - pos - 1);
                if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) return false;
                const uint64_t index = std::stoull(digits);
                const auto* element = ti.inner;
                const auto array_bytes = ti.type_size;
                t = info(element, ti);
                if (!t || !ti.type_size || array_bytes % ti.type_size || index >= array_bytes / ti.type_size)
                    return why = q + "." + path + ": invalid reflected array extent", false;
                offset += index * ti.type_size;
                pos = close + 1;
            }
            if (pos < path.size()) {
                if (path[pos] != '.') return false;
                ++pos;
            }
        }
        size = ti.type_size;
        return offset <= root_size && size <= root_size - offset;
    }
    bool has(KilnEntity entity, const char* component, bool tpl = false) {
        if (!world || !world->component_hash) return false;
        const auto hash = world->component_hash(str(component));
        uint32_t size = 0;
        if (tpl) return world->header.size >= offsetof(KilnWorldApi, template_component) + sizeof(void*) &&
            world->template_component && world->template_component(entity, hash, &size);
        return world->component && world->component(entity, hash, &size);
    }
    template<class T> bool read(KilnEntity entity, const char* component, const char* path, T& value, bool tpl = false) {
        uint64_t offset = 0; uint32_t bytes = 0;
        if (!world || !world->component_hash || !layout(component, path, offset, bytes) || bytes != sizeof value) {
            if (why.empty()) why = std::string(component) + "." + path + ": field size differs";
            return false;
        }
        uint32_t size = 0;
        const uint32_t hash = world->component_hash(str(component));
        const void* data = nullptr;
        if (tpl) {
            if (world->header.size >= offsetof(KilnWorldApi, template_component) + sizeof(void*) && world->template_component)
                data = world->template_component(entity, hash, &size);
        } else if (world->component) data = world->component(entity, hash, &size);
        if (!data || offset > size || bytes > size - offset || !copy(static_cast<const uint8_t*>(data) + offset, &value, sizeof value))
            return why = std::string(component) + "." + path + ": component unavailable", false;
        return true;
    }
    int64_t number(const char* type, const char* name) { return game_enum::value(types, type, name); }
    void name(KilnEntity entity, char* out, size_t cap, const char* fallback) {
        std::snprintf(out, cap, "%s %u", fallback, entity);
        // The game's text first when its Name tag is exposed, then the creature catalog, then readable derivation.
        uint8_t tag[16]{};
        const auto* content = api && api->service ? static_cast<const KilnContentApi*>(api->service(str(KILN_CONTENT_SERVICE), 1)) : nullptr;
        if (content && content->header.size >= offsetof(KilnContentApi, text) + sizeof(void*) && content->text &&
            read(entity, "Name", "name", tag, true)) {
            uint32_t h = 0x811c9dc5u; for (auto b : tag) h = (h ^ b) * 0x01000193u;
            size_t n = 0;
            if (content->text(h, out, cap, &n) == KILN_OK && n && out[0]) return;
        }
        const auto* cr = api && api->service ? static_cast<const KilnCreaturesApi*>(api->service(str(KILN_CREATURES_SERVICE), 1)) : nullptr;
        KilnCreatureInfo i{}; i.size = sizeof i;
        KilnCreatureTemplate t{}; t.size = sizeof t;
        if (cr && cr->inspect && cr->template_get && cr->inspect(entity, &i) == KILN_OK && cr->template_get(&i.template_guid, &t) == KILN_OK) {
            if (t.display[0]) std::snprintf(out, cap, "%s", t.display);
            else if (t.name[0]) { std::snprintf(out, cap, "%s", t.name); for (size_t n = 0; out[n]; ++n) if (out[n] == '_') out[n] = ' '; }
        }
        if (!out[0]) std::snprintf(out, cap, "%s %u", fallback, entity);
    }
};
} // namespace kiln::movement
