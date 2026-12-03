// SPDX-License-Identifier: MIT
// kiln.combat's reflected layouts (reflected_hit.h, since 0.2.0-dev.32.14), on the host over a fake kiln.types: Kiln's
// WorldTransform view, the HitCandidate transforms a damage request writes and the HitEventFlags bits, as the reflection
// of every supported build has them (sigdb/types: client 26430625 .. server 27094742 agree). A name a build lacks or
// moves turns off only what reads it: the transform view, damage requests, or one flag bit; never the others.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../reflected_hit.h"

using namespace kc;

static int g_fail = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            ++g_fail;                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

namespace fake {
struct Field {
    std::string name, type;
    uint64_t offset;
};
struct Value {
    std::string name;
    int64_t value;
};
struct Type {
    std::string qname;
    uint32_t size = 0;
    uint8_t kind = KILN_TYPE_STRUCT;
    std::string base;  // a struct's base class (KilnTypeInfo.inner)
    std::vector<Field> fields;
    std::vector<Value> values;
};
std::map<std::string, Type> g_types;
const KilnType* handle(const Type* t) { return reinterpret_cast<const KilnType*>(t); }
const Type* of(const KilnType* t) { return reinterpret_cast<const Type*>(t); }
const Type* find(const std::string& n) {
    auto it = g_types.find(n);
    return it == g_types.end() ? nullptr : &it->second;
}
const KilnType* KILN_CALL by_name(KilnStr n) { return handle(find(std::string(n.ptr, n.len))); }
KilnResult KILN_CALL info(const KilnType* type, KilnTypeInfo* out) {
    const Type* t = of(type);
    if (!t || !out || out->size < sizeof(KilnTypeInfo)) return KILN_ERR_INVALID_ARGUMENT;
    out->qualified_name = KilnStr{t->qname.data(), t->qname.size()};
    out->type_size = t->size;
    out->kind = t->kind;
    out->field_count = static_cast<uint32_t>(t->kind == KILN_TYPE_STRUCT ? t->fields.size() : t->values.size());
    out->inner = t->base.empty() ? nullptr : handle(find(t->base));
    return KILN_OK;
}
KilnResult KILN_CALL field(const KilnType* type, uint32_t i, KilnTypeField* out) {
    const Type* t = of(type);
    if (!t || t->kind != KILN_TYPE_STRUCT || i >= t->fields.size()) return KILN_ERR_NOT_FOUND;
    const Type* ft = find(t->fields[i].type);
    if (!ft) return KILN_ERR_NOT_FOUND;  // as the real service: a field whose type is not in the table is not listed
    out->name = KilnStr{t->fields[i].name.data(), t->fields[i].name.size()};
    out->type = handle(ft);
    out->offset = t->fields[i].offset;
    return KILN_OK;
}
KilnResult KILN_CALL value(const KilnType* type, uint32_t i, KilnStr* name, int64_t* v) {
    const Type* t = of(type);
    if (!t || i >= t->values.size()) return KILN_ERR_NOT_FOUND;
    *name = KilnStr{t->values[i].name.data(), t->values[i].name.size()};
    *v = t->values[i].value;
    return KILN_OK;
}
const KilnTypesApi* api() {
    static KilnTypesApi a = [] {
        KilnTypesApi x{};
        x.header.size = sizeof x;
        x.header.version = KILN_TYPES_VERSION;
        x.type_by_name = &by_name;
        x.type_info = &info;
        x.type_field = &field;
        x.type_enum = &value;
        return x;
    }();
    return &a;
}

// The reflection every supported build has (sigdb/types/*: the same on all 7): targetTransform two bases up.
void build() {
    g_types.clear();
    auto add = [](Type t) { g_types[t.qname] = std::move(t); };
    add({"float", 4, KILN_TYPE_F32, "", {}, {}});
    add({"keen::WorldPosition", 24, KILN_TYPE_STRUCT, "", {}, {}});
    add({"keen::float3", 12, KILN_TYPE_STRUCT, "", {}, {}});
    add({"keen::Quaternion", 16, KILN_TYPE_STRUCT, "", {{"x", "float", 0}, {"y", "float", 4}, {"z", "float", 8}, {"w", "float", 12}}, {}});
    add({"keen::WorldTransform", 56, KILN_TYPE_STRUCT, "",
         {{"position", "keen::WorldPosition", 0}, {"orientation", "keen::Quaternion", 24}, {"scale", "keen::float3", 40}}, {}});
    add({"keen::ecs::BaseHitEvent", 0x68, KILN_TYPE_STRUCT, "", {{"targetTransform", "keen::WorldTransform", 8}}, {}});
    add({"keen::ecs::HitEvent", 0xF8, KILN_TYPE_STRUCT, "keen::ecs::BaseHitEvent", {}, {}});
    add({"keen::ecs::HitCandidate", 0x150, KILN_TYPE_STRUCT, "keen::ecs::HitEvent", {{"sourceTransform", "keen::WorldTransform", 0x108}}, {}});
    add({"keen::ecs::HitEventFlags", 4, KILN_TYPE_BITMASK32, "", {},
         {{"WasBlocked", 0}, {"WasParried", 1}, {"WasKillingBlow", 13}, {"WasHealing", 14}, {"ForceInterrupt", 23}}});
}
void drop_value(const std::string& type, const std::string& name) {
    auto& v = g_types[type].values;
    for (auto it = v.begin(); it != v.end(); ++it)
        if (it->name == name) {
            v.erase(it);
            return;
        }
}
}  // namespace fake

struct Result {
    bool transform_ok;
    DamageLayout dl;
    HitBits bits;
    std::string why;
};
// what combat.cpp's resolve_reflected() decides, for a hit record of `size` bytes (combat.hits on)
static Result resolve(const KilnTypesApi* T, int64_t size = 0x150) {
    Result r{};
    std::string why;
    r.transform_ok = check_transform_layout(T, &why);
    r.bits = hit_bits(T);
    r.dl = check_damage_layout(T, r.transform_ok, size, &why);
    r.why = why;
    return r;
}
static bool all_bits(const HitBits& b) {
    return b.killing_blow == 0x2000 && b.healing == 0x4000 && b.force_interrupt == 0x800000;
}

int main() {
    // every supported build: everything on, the values Kiln compiled in before 0.2.0-dev.32.14
    fake::build();
    Result r = resolve(fake::api());
    CHECK(r.transform_ok && r.dl.ok && r.dl.target_transform == 0x8 && r.dl.source_transform == 0x108 && all_bits(r.bits));
    CHECK(damage_writable(r.dl, r.bits, false, false) && damage_writable(r.dl, r.bits, true, true));

    // no kiln.types: transforms, damage requests and the bits are off, with a reason
    r = resolve(nullptr);
    CHECK(!r.transform_ok && !r.dl.ok && !r.bits.killing_blow && !r.bits.healing && !r.bits.force_interrupt);
    CHECK(!r.why.empty() && !damage_writable(r.dl, r.bits, false, false));

    // the orientation moved: Kiln's transform view and damage requests off; the flag bits stay
    fake::build();
    fake::g_types["keen::WorldTransform"].fields[1].offset = 28;
    r = resolve(fake::api());
    CHECK(!r.transform_ok && !r.dl.ok && all_bits(r.bits));
    CHECK(r.why.find("WorldTransform") != std::string::npos);

    // a WorldTransform of another size: the same
    fake::build();
    fake::g_types["keen::WorldTransform"].size = 64;
    r = resolve(fake::api());
    CHECK(!r.transform_ok && !r.dl.ok && all_bits(r.bits));

    // the HitCandidate has no sourceTransform: damage requests off; the transform view (event positions) and the bits stay
    fake::build();
    fake::g_types["keen::ecs::HitCandidate"].fields.clear();
    r = resolve(fake::api());
    CHECK(r.transform_ok && !r.dl.ok && all_bits(r.bits));
    CHECK(r.why.find("sourceTransform") != std::string::npos);

    // the base chain lost (targetTransform not found): the same
    fake::build();
    fake::g_types["keen::ecs::HitEvent"].base.clear();
    r = resolve(fake::api());
    CHECK(r.transform_ok && !r.dl.ok && all_bits(r.bits));

    // a transform past the record's end (captured size), or one that is no WorldTransform: damage requests off
    fake::build();
    fake::g_types["keen::ecs::HitCandidate"].fields[0].offset = 0x120;
    r = resolve(fake::api());
    CHECK(r.transform_ok && !r.dl.ok);
    fake::build();
    r = resolve(fake::api(), 0x13F);
    CHECK(r.transform_ok && !r.dl.ok);
    fake::build();
    fake::g_types["keen::ecs::HitCandidate"].fields[0].type = "keen::Quaternion";
    r = resolve(fake::api());
    CHECK(r.transform_ok && !r.dl.ok);

    // WasHealing gone: heals refuse, damage and forced interrupts still write; the other bits stay
    fake::build();
    fake::drop_value("keen::ecs::HitEventFlags", "WasHealing");
    r = resolve(fake::api());
    CHECK(r.transform_ok && r.dl.ok && !r.bits.healing && r.bits.killing_blow == 0x2000 && r.bits.force_interrupt == 0x800000);
    CHECK(damage_writable(r.dl, r.bits, false, false) && damage_writable(r.dl, r.bits, false, true));
    CHECK(!damage_writable(r.dl, r.bits, true, false));

    // ForceInterrupt gone: only forced-interrupt requests refuse
    fake::build();
    fake::drop_value("keen::ecs::HitEventFlags", "ForceInterrupt");
    r = resolve(fake::api());
    CHECK(r.dl.ok && !r.bits.force_interrupt && r.bits.healing == 0x4000);
    CHECK(damage_writable(r.dl, r.bits, true, false) && !damage_writable(r.dl, r.bits, false, true));

    // renumbered (a game update): the bit follows the name
    fake::build();
    for (auto& v : fake::g_types["keen::ecs::HitEventFlags"].values)
        if (v.name == "WasKillingBlow") v.value = 15;
    r = resolve(fake::api());
    CHECK(r.bits.killing_blow == 0x8000);

    std::printf("reflected_test: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
