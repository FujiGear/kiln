// SPDX-License-Identifier: MIT
// kiln-emf world_setting_set's value check (src/ws_value.h). Owner 2026-11-27: EMF mods are mods and get no limits: no range,
// only what kiln.settings can take.
#include <cmath>
#include <cstdio>
#include <string>

#include "ws_value.h"

static int checks = 0, failed = 0;
static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) ++failed, std::printf("FAIL %s\n", what);
}

int main() {
    using kemf::ws_value_refusal;
    // no range (the game's xp_combat range is 0.25 to 2; day_minutes 2 to 60)
    check(ws_value_refusal(KILN_SETTING_FLOAT, 99).empty(), "xp_combat 99: outside the game's range, set as it is");
    check(ws_value_refusal(KILN_SETTING_FLOAT, -4).empty(), "a negative factor too");
    check(ws_value_refusal(KILN_SETTING_DURATION, 600).empty(), "a 600-minute day");
    check(ws_value_refusal(KILN_SETTING_DURATION, 0.5).empty(), "half a minute (whole nanoseconds)");
    check(ws_value_refusal(KILN_SETTING_INT, 200).empty(), "altar_shroud_level 200 (kiln.settings: the byte holds it)");
    // what kiln.settings cannot take
    check(!ws_value_refusal(KILN_SETTING_FLOAT, std::nan("")).empty(), "NaN");
    check(!ws_value_refusal(KILN_SETTING_FLOAT, INFINITY).empty(), "infinity");
    check(ws_value_refusal(KILN_SETTING_INT, 1.5) == "needs a whole number", "a fraction for a whole number");
    check(ws_value_refusal(KILN_SETTING_ENUM, 2.5) == "needs a whole number", "a fraction for an option");
    // review of OWNER-CALLS: a value past the 64-bit count (minutes * 60e9 for a duration) went to llround, whose result is
    // unspecified there, and kiln.settings wrote whatever came back (a negative day): refused instead
    check(ws_value_refusal(KILN_SETTING_DURATION, 1e12).find("64-bit") != std::string::npos, "a day of 1e12 minutes: past the 64-bit nanoseconds");
    check(ws_value_refusal(KILN_SETTING_DURATION, -1e12).find("64-bit") != std::string::npos, "and below it");
    check(ws_value_refusal(KILN_SETTING_DURATION, 1.5e8).empty(), "1.5e8 minutes (285 years) fits");
    check(ws_value_refusal(KILN_SETTING_INT, 1e19).find("64-bit") != std::string::npos, "a whole number past 2^63");
    check(ws_value_refusal(KILN_SETTING_INT, 9.2e18).empty(), "9.2e18 fits (kiln.settings then says what the field holds)");
    std::printf("emf-ws-value-test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
