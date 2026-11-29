// SPDX-License-Identifier: MIT
// kiln-emf: world_setting_set's check of a mod's value (api_game.cpp api_ws_set; host-tested by tests/ws_value_test.cpp).
// Kiln 0.2.0-dev.32, owner decisions of 2026-11-27: "no limits for mods, allow them to break things", and EMF mods are mods
// and get no limits either. No range: info's min/max are the game's own range, a value outside it is set as it is. Refused only
// what kiln.settings cannot take: a value that is not a finite number, a fraction for a whole-number setting, and a whole number
// or a duration whose 64-bit count (nanoseconds for a duration) cannot hold it (review of OWNER-CALLS: such a value went to
// llround, whose result is unspecified past the count, and kiln.settings wrote whatever came back).
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

#include "services/kiln_settings.h"

namespace kemf {

// Why world_setting_set refuses `value` (EMF units: minutes for a duration) for a setting of `kind` (KILN_SETTING_*), or "".
inline std::string ws_value_refusal(uint32_t kind, double value) {
    const bool whole = kind != KILN_SETTING_FLOAT && kind != KILN_SETTING_DURATION;
    if (!std::isfinite(value)) return "not a finite number";
    if (whole && value != std::floor(value)) return "needs a whole number";
    if (kind == KILN_SETTING_FLOAT) return "";
    const double count = kind == KILN_SETTING_DURATION ? std::round(value * 60e9) : value;  // EMF's minutes, kiln.settings' ns
    if (!(count >= -9223372036854775808.0 && count < 9223372036854775808.0))
        return kind == KILN_SETTING_DURATION ? "beyond what the game's 64-bit nanosecond count holds" : "beyond what the game's 64-bit whole number holds";
    return "";
}

}  // namespace kemf
