// SPDX-License-Identifier: MIT
// Private kiln-core / kiln-shroudtopia channel over the existing service lookup. Not an SDK service or public ABI.
#pragma once
#include "../../core/abi/kiln_api.h"
namespace kiln::compat {
inline constexpr uint32_t kOriginalCodeVersion = 3;
inline constexpr const char* kOriginalCodeService = "kiln.internal.original-code";
struct OriginalCodeApi {
    KilnServiceHeader header;
    KilnStr (KILN_CALL* rule)(KilnStr mod);  // shroudtopia:<id> -> matching rule id, empty when none
    void (KILN_CALL* used)(uint32_t rva);   // first shim substitution, for kiln.log
    bool (KILN_CALL* read)(uintptr_t address, uint8_t* out, size_t size); // bounded, relocated file bytes from sigdb
    // v3 (Kiln 0.2.0-dev.32.19), for kiln-shroudforge's host table: Kiln's own changes to the exe's code (kiln.hooks'
    // detours and patches; kiln-content's guards are kiln.hooks patches too), which hosted ShroudForge reads as the
    // file's bytes where they hold exactly (the fork's abi/runtime_host.h code_changes_generation and code_changes, same
    // contract). generation: moves before Kiln writes or puts back a change it lists; no lock. code_changes: the list
    // (records `uint32 rva, uint32 size, original[size], installed[size]`), written only when `capacity` holds it all;
    // returns its size; takes kiln.hooks' code lock. Never throw (0: an empty list).
    uint64_t (KILN_CALL* code_changes_generation)(void);
    size_t (KILN_CALL* code_changes)(uint8_t* out, size_t capacity, uint64_t* generation);
};
}
