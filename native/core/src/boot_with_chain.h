// SPDX-License-Identifier: MIT
#pragma once
#include "kiln_api.h"

// Private bootstrap handshake. A proxy that finds this export lets the core decide whether to load the
// chain. The proxy retains its original kiln_boot path for an older core, including a staged rollback.
#define KILN_BOOT_WITH_CHAIN "kiln_boot_with_chain"
using PrepareChainFn = void (KILN_CALL*)(bool allow_mods, bool allow_profile);
using BootWithChainFn = KilnResult (KILN_CALL*)(const KilnBootInfo*, PrepareChainFn);

// Private proxy result and process-local handoff to kiln-emf's startup notice, not a mod API.
inline constexpr uint32_t kEmfChainRefusal = 8;
inline constexpr wchar_t kEmfChainNotice[] = L"KILN_INTERNAL_EMF_CHAIN_REFUSED";
inline bool skipped_emf_chain(const KilnBootInfo& boot) {
    for (uint32_t i = 0; i < boot.chain_count; ++i)
        if (boot.chain[i].status == KILN_CHAIN_REFUSED && boot.chain[i].detail == kEmfChainRefusal) return true;
    return false;
}
