// SPDX-License-Identifier: MIT
// The component a loose item pickup is spawned with, per build, from the game's reflection (kiln.types): what the game's
// own spawnPickupItem passes to createEntity besides CurrentTransform.
//   - server 27054986: keen::ecs::DynamicRuntimePickupItem (8 bytes) { data: PickupItemData { itemId u32 +0, level u8 +4,
//     rarity +5, pickupAmount u16 +6 } } (spawnPickupItem 0x1699a0; keen::ecs::PickupItem is 20 bytes there, without
//     itemId, and the engine refuses a spawn that names it: "Could not find component 08775a90");
//   - server 26430253 / client 26430625: keen::ecs::PickupItem (28 bytes) { itemId u32 +0, item +4, level u32 +20,
//     rarity +24, pickupAmount u16 +26 } (spawnPickupItem 0x166760).
// The first of those two the build's reflection has, with its fields where they are on that build, sized as there; the
// level is clamped to its field (the game clamps it to 255 itself where it is a u8). Nothing is compiled in: a build with
// neither shape has no item pickups from Kiln (kiln.spawn answers unavailable and says why once).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "services/kiln_types.h"

namespace kspawn::pickup {

struct Layout {
    uint32_t hash = 0;  // the component's hash (the type's, FNV-1a-32 of its qualified name)
    uint32_t size = 0;  // its bytes
    std::string name;   // its qualified name, for kiln.log
    int64_t item_id = -1, level = -1, rarity = -1, amount = -1;  // byte offsets in the component
    uint32_t level_size = 0, amount_size = 0, item_id_size = 0;
    bool ok() const { return hash && size && size <= 64 && item_id >= 0 && amount >= 0; }
};

namespace detail {
inline bool same(KilnStr a, std::string_view b) { return a.ptr && a.len == b.size() && std::memcmp(a.ptr, b.data(), b.size()) == 0; }
// The type without its typedefs; null when it cannot be read.
inline const KilnType* strip(const KilnTypesApi* t, const KilnType* ty, KilnTypeInfo* info) {
    for (int i = 0; ty && i < 8; ++i) {
        KilnTypeInfo ti{};
        ti.size = sizeof ti;
        if (t->type_info(ty, &ti) != KILN_OK) return nullptr;
        if (ti.kind != KILN_TYPE_TYPEDEF) {
            *info = ti;
            return ty;
        }
        ty = ti.inner;
    }
    return nullptr;
}
// An own field of a struct: its offset and its type's size (false when missing).
inline bool field(const KilnTypesApi* t, const KilnType* st, std::string_view name, uint64_t* offset, uint32_t* size,
                  const KilnType** type = nullptr) {
    KilnTypeInfo ti{};
    st = strip(t, st, &ti);
    if (!st || ti.kind != KILN_TYPE_STRUCT || !t->type_field) return false;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnTypeField f{};
        if (t->type_field(st, i, &f) != KILN_OK || !same(f.name, name)) continue;
        KilnTypeInfo fi{};
        const KilnType* ft = strip(t, f.type, &fi);
        if (!ft) return false;
        *offset = f.offset;
        *size = fi.type_size;
        if (type) *type = ft;
        return true;
    }
    return false;
}
// The four item fields of `st` (PickupItemData, or the old PickupItem) at `base` into *L.
inline bool item_fields(const KilnTypesApi* t, const KilnType* st, uint64_t base, Layout* L) {
    uint64_t o = 0;
    uint32_t n = 0;
    if (!field(t, st, "itemId", &o, &n) || n != 4) return false;
    L->item_id = static_cast<int64_t>(base + o), L->item_id_size = n;
    if (!field(t, st, "pickupAmount", &o, &n) || (n != 2 && n != 4)) return false;
    L->amount = static_cast<int64_t>(base + o), L->amount_size = n;
    if (field(t, st, "level", &o, &n) && (n == 1 || n == 2 || n == 4)) L->level = static_cast<int64_t>(base + o), L->level_size = n;
    if (field(t, st, "rarity", &o, &n) && n == 1) L->rarity = static_cast<int64_t>(base + o);
    return true;
}
inline bool component(const KilnTypesApi* t, std::string_view qname, Layout* L) {
    const KilnType* ty = t->type_by_name(KilnStr{qname.data(), qname.size()});
    KilnTypeInfo ti{};
    ty = ty ? strip(t, ty, &ti) : nullptr;
    if (!ty || ti.kind != KILN_TYPE_STRUCT || !ti.type_size || !ti.hash) return false;
    Layout l;
    l.hash = ti.hash;
    l.size = ti.type_size;
    l.name = std::string(qname);
    uint64_t o = 0;
    uint32_t n = 0;
    const KilnType* data = nullptr;
    if (field(t, ty, "data", &o, &n, &data)) {
        if (!item_fields(t, data, o, &l)) return false;  // DynamicRuntimePickupItem { PickupItemData data }
    } else if (!item_fields(t, ty, 0, &l)) {
        return false;  // PickupItem with its own itemId
    }
    if (!l.ok() || l.item_id + l.item_id_size > l.size || l.amount + l.amount_size > l.size ||
        (l.level >= 0 && l.level + l.level_size > l.size) || (l.rarity >= 0 && l.rarity + 1 > l.size))
        return false;
    *L = l;
    return true;
}
}  // namespace detail

// The build's pickup component. False (with why) when kiln.types is missing or the build has neither shape.
inline bool resolve(const KilnTypesApi* t, Layout* out, std::string* why) {
    *out = Layout{};
    if (!t || !t->type_by_name || !t->type_info) {
        if (why) *why = "kiln.types is not loaded";
        return false;
    }
    if (detail::component(t, "keen::ecs::DynamicRuntimePickupItem", out)) return true;
    if (detail::component(t, "keen::ecs::PickupItem", out)) return true;
    if (why)
        *why = "this game build's reflection has neither keen::ecs::DynamicRuntimePickupItem { PickupItemData data } nor "
               "keen::ecs::PickupItem with an itemId";
    return false;
}

// The component's bytes (L.size of them) for `amount` of `item_id` at `level` (0: the game's own); rarity 0, as the
// game's drop code leaves it.
inline void fill(const Layout& L, uint8_t* buf, uint32_t item_id, uint32_t amount, int32_t level) {
    std::memset(buf, 0, L.size);
    std::memcpy(buf + L.item_id, &item_id, 4);
    const uint32_t a = amount > 0xffff && L.amount_size == 2 ? 0xffff : amount;
    std::memcpy(buf + L.amount, &a, L.amount_size);
    if (L.level >= 0) {
        uint32_t v = level > 0 ? static_cast<uint32_t>(level) : 0;
        const uint32_t max = L.level_size >= 4 ? 0xffffffffu : (1u << (8 * L.level_size)) - 1;
        if (v > max) v = max;
        std::memcpy(buf + L.level, &v, L.level_size);
    }
}

}  // namespace kspawn::pickup
