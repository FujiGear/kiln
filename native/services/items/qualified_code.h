// SPDX-License-Identifier: MIT
#pragma once
#include "services/kiln_hooks.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kitems {
// Both approved builds use this entry for the equipment-selection helper.
inline constexpr uint8_t kSelectEquipmentCode[] = {
    0x48,0x89,0x6c,0x24,0x18,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x83,
    0xec,0x30,0x4c,0x8b,0xa4,0x24,0x98,0x00,0x00,0x00,0x4c,0x8d,0xba,0x98,0x00,0x00,0x00
};
// #139: EquipItem's location-kind leaf (items/EquipLocationKind) on both approved builds, up to its range check:
// movzx eax, byte [rcx+0x104]; cmp eax, 0x26; ja +0x21. The jump table after it is build-relative.
inline constexpr uint8_t kEquipLocationKindCode[] = {0x0f,0xb6,0x81,0x04,0x01,0x00,0x00,0x83,0xf8,0x26,0x77,0x21};
// Resolved symbols are file identities, not proof of live-code ownership. Keep registry-owned detours compatible,
// but fail closed on a foreign patch, unreadable bytes or a hooks table too old to qualify them.
template<size_t N>
bool qualified_code(const KilnHooksApi* hooks, uintptr_t address, const uint8_t (&expected)[N]) {
    if (!hooks || hooks->header.size < offsetof(KilnHooksApi, code_state) + sizeof(hooks->code_state) ||
        !hooks->read_original || !hooks->code_state || !address) return false;
    uint8_t original[N]{};
    uint32_t state = KILN_CODE_UNKNOWN;
    uint64_t generation = 0;
    return hooks->read_original(address, original, N) == KILN_OK && std::memcmp(original, expected, N) == 0 &&
        hooks->code_state(address, N, &state, &generation) == KILN_OK &&
        (state == KILN_CODE_ORIGINAL || state == KILN_CODE_MANAGED);
}
// Since 0.2.0-dev.32.14, for a site whose sigdb pattern is the byte check: the exe file's bytes in [address, end) are the
// pattern's (end is the build's symbol that closes the relied-on code), so only the live code is asked about. An end that is
// not after the address (lost, moved) or a range kiln.hooks cannot check at once refuses.
inline bool qualified_range(const KilnHooksApi* hooks, uintptr_t address, uintptr_t end) {
    if (!hooks || hooks->header.size < offsetof(KilnHooksApi, code_state) + sizeof(hooks->code_state) || !hooks->code_state ||
        !address || end <= address || end - address > KILN_HOOKS_CODE_RANGE_MAX) return false;
    uint32_t state = KILN_CODE_UNKNOWN;
    uint64_t generation = 0;
    return hooks->code_state(address, end - address, &state, &generation) == KILN_OK &&
        (state == KILN_CODE_ORIGINAL || state == KILN_CODE_MANAGED);
}
} // namespace kitems
