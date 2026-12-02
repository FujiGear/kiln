// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.speed's weapon classes: the game's own WeaponCategory entries, read from its data)
// kiln.combat.speed's weapon classes (since 0.2.0-dev.32.9, kiln#172): which game weapon class an item belongs to, read
// from the game's own data, never from a list compiled into Kiln. Portable (no Windows headers), so
// tests/speed_test.cpp runs the same code on synthetic bytes and, with KILN_ITEMREG_RESOURCE, on the real resource.
//
// The data (reflection + resources, server 27054986 and 26430253 / client 26430625; docs/re/action-speed.md, "Weapon
// classes"):
//  - keen::ItemRegistryResource.weaponCategories = BlobArray<keen::WeaponCategoryResource {Guid guid; WeaponCategory
//    weaponCategory}>; WeaponCategory.categoryType is keen::WeaponCategoryType (u8 enum: OneHandAxe .. Gem, 16 values on
//    these builds), one entry per type. The category's id is FNV-1a-32 of its GUID bytes (keen::WeaponCategoryId, what a
//    HitEvent carries).
//  - keen::ItemInfo.weaponCategoryReference = the category's GUID (16 bytes; all zero: no category).
// A class's Kiln id is 1 + its categoryType value (0 = none), so it fits KilnActionItemKind.reserved[0]; its name is the
// enum value's name from the game's reflection ("GreatSword"). Offsets and sizes come from kiln.types at run time
// (action_speed.cpp read_classes); a layout left at its zero defaults is refused.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace kc::wclass {

constexpr uint32_t kMaxClasses = 32;  // KILN_ACTION_CLASSES: Kiln ids 1..32 (categoryType 0..31)

inline uint32_t fnv1a(const uint8_t* p, size_t n) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

// A GUID's id (FNV-1a-32 of its 16 bytes); 0 for the all-zero GUID (no reference).
inline uint32_t guid_id(const uint8_t* guid) {
    for (int i = 0; i < 16; ++i)
        if (guid[i]) return fnv1a(guid, 16);
    return 0;
}

// Every member from kiln.types (field offsets by name, the element's type size).
struct RegistryLayout {
    uint32_t categories = 0;  // ItemRegistryResource.weaponCategories (a BlobArray: s32 offset from the field, u32 count)
    uint32_t elem_size = 0;   // the size of WeaponCategoryResource
    uint32_t guid = 0;        // WeaponCategoryResource.guid (16 bytes)
    uint32_t type = 0;        // WeaponCategoryResource.weaponCategory.categoryType (u8)
};

struct Category {
    uint32_t id = 0;      // WeaponCategoryId: FNV-1a-32 of the GUID
    uint8_t type = 0;     // WeaponCategoryType value
    uint8_t klass = 0;    // Kiln's class id: type + 1 (0 when type >= kMaxClasses)
};

// The categories in the registry resource's bytes. false (with `why`) when the array is outside the buffer, an entry's
// type is out of Kiln's range, or two entries share an id or a type (a shape this parser does not know).
inline bool parse_categories(const uint8_t* d, size_t n, const RegistryLayout& L, std::vector<Category>* out, std::string* why) {
    out->clear();
    if (L.elem_size < 17 || L.guid + 16 > L.elem_size || L.type >= L.elem_size || (L.type >= L.guid && L.type < L.guid + 16))
        return *why = "the category layout is not usable", false;
    if (static_cast<size_t>(L.categories) + 8 > n) return *why = "the category array is outside the resource", false;
    int32_t rel = 0;
    uint32_t count = 0;
    std::memcpy(&rel, d + L.categories, 4);
    std::memcpy(&count, d + L.categories + 4, 4);
    if (count == 0) return true;
    const int64_t at = static_cast<int64_t>(L.categories) + rel;
    if (at < 0 || static_cast<uint64_t>(at) > n || count > 1024 || count > (n - static_cast<size_t>(at)) / L.elem_size)
        return *why = "the category array is outside the resource", false;
    std::vector<Category> parsed;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = d + static_cast<size_t>(at) + static_cast<size_t>(i) * L.elem_size;
        Category c;
        c.id = guid_id(e + L.guid);
        c.type = e[L.type];
        if (!c.id) return *why = "a category has no GUID", false;
        if (c.type >= kMaxClasses) return *why = "a category's type is past Kiln's " + std::to_string(kMaxClasses) + " classes", false;
        c.klass = static_cast<uint8_t>(c.type + 1);
        for (const Category& o : parsed)
            if (o.id == c.id || o.type == c.type) return *why = "two categories share an id or a type", false;
        parsed.push_back(c);
    }
    out->swap(parsed);  // a refused registry never exposes its partial prefix to read_classes
    return true;
}

// The class of an item from its ItemInfo bytes: weaponCategoryReference at `ref` (16 bytes), looked up in `cats`.
// 0: no category, or one the registry does not list.
inline uint8_t class_of_item(const uint8_t* info, size_t n, uint32_t ref, const std::vector<Category>& cats) {
    if (!info || static_cast<size_t>(ref) + 16 > n) return 0;
    const uint32_t id = guid_id(info + ref);
    if (!id) return 0;
    for (const Category& c : cats)
        if (c.id == id) return c.klass;
    return 0;
}

}  // namespace kc::wclass
