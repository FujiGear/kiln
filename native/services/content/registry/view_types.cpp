// SPDX-License-Identifier: MIT
// kiln.content registry views: the game's reflection as views.h's plain types (view_service.h describe_type), over gamedata's
// type graph (gamedata_types.cpp). Leaves are what gd::leaf_of calls leaves, so a view reads a member exactly as the walker
// (and every data pack path) does: a struct of one scalar is that scalar, keen::Time is seconds, an enum is its value's name.
#include "view_service.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>

#include "../gamedata.h"
#include "services/kiln_types.h"

namespace kc::registry::views {

namespace {

constexpr int kDescribeDepth = kMaxDepth + 2;  // deeper than derive() walks, so derive names the cut-off

// dev.32 J1d: the kinds a variant of a base type can hold: every struct type of the game's reflection whose base chain reaches
// it, the base too (a variant may hold its base). Built once per process from kiln.types' table (each type's base is its inner
// type): one pass over every type, then one list per base. Empty without kiln.types (the variant's kinds are not known here).
const std::vector<std::pair<std::string, uint32_t>>& kinds_of_base(uint32_t base) {
    static std::mutex mu;
    static bool built = false;
    static std::unordered_map<uint32_t, std::vector<std::pair<std::string, uint32_t>>> by_base;
    static const std::vector<std::pair<std::string, uint32_t>> none;
    std::lock_guard lock(mu);
    if (!built) {
        built = true;
        const auto* T = g_api ? static_cast<const KilnTypesApi*>(g_api->service(KilnStr{KILN_TYPES_SERVICE, sizeof(KILN_TYPES_SERVICE) - 1}, 1)) : nullptr;
        if (T && T->type_count && T->type_at && T->type_info) {
            struct Rec {
                uint32_t hash = 0;
                const KilnType* inner = nullptr;
                std::string name;
            };
            std::unordered_map<const KilnType*, Rec> structs;
            const uint32_t n = T->type_count();
            for (uint32_t i = 0; i < n && i < (1u << 20); ++i) {
                const KilnType* t = T->type_at(i);
                KilnTypeInfo info{};
                info.size = sizeof info;
                if (!t || T->type_info(t, &info) != KILN_OK || info.kind != KILN_TYPE_STRUCT) continue;
                structs[t] = Rec{info.hash, info.inner, info.qualified_name.ptr ? std::string(info.qualified_name.ptr, info.qualified_name.len) : ""};
            }
            for (const auto& [t, r] : structs) {
                if (r.name.empty()) continue;
                const KilnType* b = t;
                for (int depth = 0; b && depth < 32; ++depth) {
                    const auto it = structs.find(b);
                    if (it == structs.end()) break;
                    by_base[it->second.hash].emplace_back(r.name, r.hash);
                    b = it->second.inner;
                }
            }
            for (auto& [_, list] : by_base) std::sort(list.begin(), list.end());
        }
    }
    const auto it = by_base.find(base);
    return it == by_base.end() ? none : it->second;
}

// whole: the type is described as its members even when it is a struct of one scalar (dev.32 J1d: a resource type or a kind of a
// variant, a component of one member such as StaticGravityModifier {modifier}, is a struct whose member is the field; inside, a
// struct of one scalar is that scalar, as the walker reads it)
std::shared_ptr<const TypeDesc> desc(const gd::TType* decl, int depth, bool whole = false) {
    auto d = std::make_shared<TypeDesc>();
    const gd::TType* t = decl ? decl->resolved() : nullptr;
    if (!t) return d;  // Other
    d->name = t->name;
    d->hash = t->hash;
    kc::Field f;
    if (t->kind != gd::K_BLOBVAR && !(whole && t->kind == gd::K_STRUCT) && gd::leaf_of(decl, &f)) {
        if (t->kind == gd::K_STRUCT && t->fields.size() == 1) d->leaf_member = t->fields[0].name;  // a struct of one scalar
        switch (f.vt) {
            case KILN_CV_BOOL: d->kind = TypeKind::Bool; break;
            case KILN_CV_FLOAT: d->kind = TypeKind::Float; break;
            case KILN_CV_TIME: d->kind = TypeKind::Time; break;
            case KILN_CV_GUID:
                d->kind = f.ref ? TypeKind::Ref : TypeKind::Guid;
                if (f.ref && t->kind == gd::K_REF && t->inner()) d->target = t->inner()->resolved() ? t->inner()->resolved()->name : t->inner()->name;
                break;
            case KILN_CV_INT:
                d->kind = f.enum_kind == KILN_CONTENT_ENUM ? TypeKind::Enum : f.enum_kind == KILN_CONTENT_FLAGS ? TypeKind::Flags : TypeKind::Int;
                if (f.en && d->kind != TypeKind::Int)
                    for (const auto& [n, _] : f.en->values) d->values.push_back(n);
                break;
            default: break;
        }
        return d;
    }
    switch (t->kind) {
        case gd::K_BLOBSTRING: d->kind = TypeKind::Text; return d;
        case gd::K_BLOBVAR: {
            d->kind = TypeKind::Variant;
            const gd::TType* base = t->inner() ? t->inner()->resolved() : nullptr;
            if (base && base->kind == gd::K_STRUCT) d->kinds = kinds_of_base(base->hash);
            return d;
        }
        case gd::K_BLOBOPT: d->kind = TypeKind::Optional; return d;
        case gd::K_ARRAY:
        case gd::K_BLOBARRAY:
            d->kind = TypeKind::List;
            d->fixed = t->kind == gd::K_ARRAY ? t->count : 0;
            if (depth < kDescribeDepth) d->element = desc(t->inner(), depth + 1);
            return d;
        case gd::K_STRUCT:
            if (t->name == "keen::impact::Configurations") {
                d->kind = TypeKind::Configs;
                return d;
            }
            d->kind = TypeKind::Struct;
            if (depth < kDescribeDepth)
                for (const gd::TField& m : t->fields) d->fields.emplace_back(m.name, desc(m.type(), depth + 1));
            return d;
        default: return d;
    }
}

}  // namespace

std::optional<TypeDesc> describe_type(const std::string& qualified) {
    const gd::TType* t = gd::type_named(qualified);
    const gd::TType* r = t ? t->resolved() : nullptr;
    if (!r || r->kind != gd::K_STRUCT) return std::nullopt;
    TypeDesc out = *desc(r, 0, true);
    out.name = qualified;
    return out;
}

}  // namespace kc::registry::views
