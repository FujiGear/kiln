// SPDX-License-Identifier: MIT
// A service-owned Impact program, using the existing verified program/native contract; no raw engine access.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include "services/kiln_abilities.h"
namespace kab::buff_item {
// kiln-game-value: not a game value: Kiln's own content id for its registered item-aware buff program.
inline constexpr uint8_t guid[16] = {0x6e, 0x6c, 0x69, 0x6b, 0x75, 0x62, 0x66, 0x46, 0x80, 0, 0, 0, 0, 0, 0, 3};
// kiln-game-value: kept: content identity, the existing Abilities.GenericImpactTemplate, resolved by kiln.spawn.
inline constexpr uint8_t impact_template[16] = {0xa4, 0x20, 0x7a, 0xe9, 0xa2, 0x4e, 0x67, 0x47,
                                                0x89, 0xae, 0xc4, 0x1f, 0xf4, 0x58, 0x48, 0xc1};
inline uint32_t hash(const void *data, size_t size) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < size; ++i)
        h = (h ^ static_cast<const uint8_t *>(data)[i]) * 0x01000193u;
    return h;
}
inline constexpr uint32_t native = KILN_NATIVE_APPLY_BUFF;
inline constexpr uint32_t buff = 0, target = 1, duration = 2, applied = 3, done = 4, item = 5;
inline uint32_t id() { return hash(guid, sizeof guid); }
template <class T> inline void put(std::vector<uint8_t> &b, size_t off, T value) {
    std::memcpy(b.data() + off, &value, sizeof value);
}
inline std::vector<uint8_t> program() {
    // applyBuff(Buff, Target, -, Item, Duration), keep its answer for the caller, then self-destruct.
    const auto h = [](uint32_t i) { return 0xffff0000u | i; };
    std::vector<uint32_t> code = {11, h(duration), 11,     h(item), 12,         11, h(target), 11,     h(buff),
                                  19, 0x6b696203,  native, 24,      h(applied), 13, 24,        h(done)};
    for (int i = 0; i < 30; ++i)
        code.push_back(28);
    code.push_back(29);
    code.push_back(30);
    struct Var {
        const char *name;
        uint32_t type;
        uint16_t size;
    };
    const auto type = [](const char *name) { return hash(name, std::strlen(name)); };
    const Var vars[] = {{"Buff::value", type("BuffTypeReference"), 16}, {"Target::value", type("ecs.EntityId"), 4},
                        {"Duration::value", KILN_IMPACT_TYPE_TIME, 8},  {"Applied::value", KILN_IMPACT_TYPE_BOOL, 1},
                        {"Done::value", KILN_IMPACT_TYPE_BOOL, 1},      {"Item::value", type("ItemId"), 4}};
    const size_t shutdown = 64 + code.size() * 4, layout = shutdown + 4,
                 names = layout + sizeof(vars) / sizeof(vars[0]) * 24;
    size_t data = names;
    for (const auto &v : vars)
        data += std::strlen(v.name);
    std::vector<uint8_t> b((data + 34 + 3) & ~size_t{3}, 0);
    put(b, 0, id());
    std::memcpy(b.data() + 4, guid, 16);
    put<uint16_t>(b, 0x14, 256);
    auto arr = [&](size_t at, size_t off, size_t count) {
        put<int32_t>(b, at, static_cast<int32_t>(off - at));
        put<uint32_t>(b, at + 4, static_cast<uint32_t>(count));
    };
    arr(0x18, 64, code.size());
    arr(0x20, shutdown, 1);
    arr(0x28, layout, 6);
    arr(0x30, data, 34);
    for (size_t i = 0; i < code.size(); ++i)
        put(b, 64 + i * 4, code[i]);
    put<uint32_t>(b, shutdown, 30);
    size_t name = names;
    uint16_t offset = 0;
    for (size_t i = 0; i < 6; ++i) {
        const auto &v = vars[i];
        const auto at = layout + i * 24;
        const size_t len = std::strlen(v.name);
        put(b, at, hash(v.name, len));
        put(b, at + 8, v.type);
        put(b, at + 12, v.size);
        put(b, at + 14, offset);
        put<int32_t>(b, at + 16, static_cast<int32_t>(name - at - 16));
        put<uint32_t>(b, at + 20, static_cast<uint32_t>(len));
        std::memcpy(b.data() + name, v.name, len);
        name += len;
        offset += v.size;
    }
    return b;
}
} // namespace kab::buff_item
