// SPDX-License-Identifier: MIT
// Where keen::ItemInfo keeps what kiln.items reads per build, from the running game's reflection (kiln.types), instead of
// an offset compiled in. itemLevelRange (two u32: min, max): 0x674 on server 26430253 / client 26430625, 0x678 on server
// 27054986, which grew the struct's middle by 4 bytes (sequences .. armorSetup moved; its size, rarity 0x17, category
// 0xcc, equipment 0x104 and debugName 0x820 stayed). The items catalog (engine.cpp) and gear writes (gear.cpp) both read
// it here, so they agree by construction. Host test: tests/item_info_test.cpp.
#pragma once
#include <array>
#include <cstdint>

#include "kiln_game_enum.hpp"

namespace kitems::item_info {

// The byte offset of ItemInfo.itemLevelRange, or -1 when kiln.types or the field is missing or it is not 8 bytes.
inline int64_t level_range(const KilnTypesApi* t) {
    uint64_t at = 0;
    uint32_t size = 0;
    return kiln::game_enum::field(t, "keen::ItemInfo", "itemLevelRange", &at, &size) && size == 8 && at <= 0x10000
               ? static_cast<int64_t>(at)
               : -1;
}

// createPide's spawn site as kiln.items qualifies it before it hooks there (items/PideSpawn, pide.cpp): mov rcx,
// [rbp+pide.list]; lea rdx,[rdi+ItemInfo.pidEntity]; mov [rbp+0x80],rcx; mov r9d,r12d; mov rcx,[rbp+pide.count];
// mov r8d,ebx; mov [rbp+0x88],rcx. pidEntity (a TemplateReference) is +0x54c on 26430253 / client 26430625 and +0x550 on
// 27054986, captured per build by the site's own pattern (sigdb items/item.pid_entity); `list` and `count` are the d8
// captures items/pide.list and items/pide.count.
inline std::array<uint8_t, 35> pide_spawn_code(int64_t list, int64_t count, uint32_t pid_entity) {
    return {0x48, 0x8b, 0x4d, static_cast<uint8_t>(list), 0x48, 0x8d, 0x97, static_cast<uint8_t>(pid_entity),
            static_cast<uint8_t>(pid_entity >> 8), static_cast<uint8_t>(pid_entity >> 16), static_cast<uint8_t>(pid_entity >> 24),
            0x48, 0x89, 0x8d, 0x80, 0x00, 0x00, 0x00, 0x45, 0x8b, 0xcc, 0x48, 0x8b, 0x4d, static_cast<uint8_t>(count),
            0x44, 0x8b, 0xc3, 0x48, 0x89, 0x8d, 0x88, 0x00, 0x00, 0x00};
}

}  // namespace kitems::item_info
