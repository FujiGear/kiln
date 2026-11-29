// SPDX-License-Identifier: MIT
// kiln-emf: which owner an EMF package runs under (dev.32 round 3, lane G5b; review of G5b, coordinator 11-29: "a switched-off
// EMF package behaves like a .disabled Kiln mod"). Pure (no Windows): tests/package_owner_test.cpp includes it with a fake
// KilnApi.
//  - a package that is on at this start (pending, and later loaded, failed or rejected) gets its kiln.gate sub-owner
//    "emf:<id>" (bind_foreign under kiln-emf's owner, compat/gate_owner.h). kiln.gate's hosted_state counts the packages
//    kiln-emf bound as there: their saved rows are re-armed or kept;
//  - a package that is switched off (off in the Kiln profile, or its own switch enabled=0 in emf/config/<id>.ini) gets the
//    plain core owner of the same name instead, as on a core without kiln.gate: it does not run, so it writes nothing, and
//    hosted_state counts it absent, as Kiln.Saves counts a Kiln mod switched off with a .disabled file (gate_save_abi.h
//    OWNER_ABSENT): its saved rows revert at the world's load (or are kept where they asked), and its widened settings
//    bounds get no layer (settings_bounds.cpp).
#pragma once

#include <cstdint>
#include <string_view>

#include "../../compat/gate_owner.h"
#include "emf/emf_api.h"

namespace kemf {

// Switched off at this start: off in the profile (discovery says EMF_MOD_DISABLED) or by its own switch (still pending, the
// ini's enabled=0). A package that failed or was rejected is not switched off: it is installed and did not load (Q2).
inline bool switched_off(uint32_t status, bool enabled) {
    return status == EMF_MOD_DISABLED || (status == EMF_MOD_PENDING && !enabled);
}

// The package's owner (see the top): its Gate sub-owner while it is on, else the plain core owner "emf:<id>".
inline KilnOwner package_owner(const KilnApi* api, KilnOwner host, std::string_view id, bool off) {
    if (!off) return kcompat::gate::sub_owner(api, host, "emf", id);
    return kcompat::gate::plain_owner(api, "emf", id);
}

}  // namespace kemf
