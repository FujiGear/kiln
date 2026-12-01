// SPDX-License-Identifier: MIT
#pragma once
#include "kiln_api.h"

// Private bootstrap handshake. A proxy that finds this export lets the core decide whether to load the
// chain. The proxy retains its original kiln_boot path for an older core, including a staged rollback.
#define KILN_BOOT_WITH_CHAIN "kiln_boot_with_chain"
using PrepareChainFn = void (KILN_CALL*)(bool allow_mods, bool allow_profile);
using BootWithChainFn = KilnResult (KILN_CALL*)(const KilnBootInfo*, PrepareChainFn);
