// SPDX-License-Identifier: MIT
// A native mod's Gate generation (dev.32 round 3, DESIGN 3.3 row 4): native.json's "gate" member, 0 (built before the
// Gate: its relative writes keep the game's value as their base) or 1 (built for it: they stack on the value beneath).
// native_mods.cpp declares it for the mod's owner (kiln.gate declare_generation) once the Gate runs; without the member
// the Gate counts the mod as generation 0, as before. Header-only (tests/native_gate_test.cpp).
#pragma once
#include <string>

#include "nlohmann/json.hpp"

namespace kiln::native_mods {

// -1: no "gate" member; 0 or 1: as written. *problem (may be NULL): why a "gate" member that is there was not taken
inline int gate_generation(const nlohmann::json& doc, std::string* problem) {
    if (problem) problem->clear();
    if (!doc.is_object()) return -1;
    const auto it = doc.find("gate");
    if (it == doc.end() || it->is_null()) return -1;
    if (it->is_number_integer()) {
        const auto g = it->get<int64_t>();
        if (g == 0 || g == 1) return static_cast<int>(g);
    }
    if (problem) *problem = "\"gate\" must be 0 or 1 (" + it->dump() + "): taken as generation 0";
    return -1;
}

}  // namespace kiln::native_mods
