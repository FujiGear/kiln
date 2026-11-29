// SPDX-License-Identifier: MIT
// Host test of kiln.json's "impacts" section (impact_settings.h, since 0.2.0-dev.31.33, kiln#116): the defaults, each
// switch, the cleanup's delay and its bounds, and what a wrong value falls back to (with its note).
#include <cstdio>
#include <string>

#include "impact_settings.h"

using namespace kab::iw;

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    const ImpactSettings d = impact_settings("");
    check(d.stamina_lifetime && !d.orphan_cleanup && d.cleanup_after_s == 60 && d.note.empty(),
          "no kiln.json: stamina LifeTime on, cleanup off, 60 s");
    check(impact_settings("not json").stamina_lifetime && !impact_settings("not json").orphan_cleanup, "unreadable: the defaults");
    check(impact_settings(R"({"policy": "any"})").stamina_lifetime, "no impacts section: the defaults");
    const ImpactSettings off = impact_settings(R"({"impacts": {"staminaLifeTime": false}})");
    check(!off.stamina_lifetime && !off.orphan_cleanup && off.note.empty(), "staminaLifeTime false switches the LifeTime off");
    const ImpactSettings on = impact_settings(R"({
        // comments, as the core reads kiln.json
        "impacts": {"orphanCleanup": true, "orphanCleanupAfter": 120} /* and block comments */
    })");
    check(on.stamina_lifetime && on.orphan_cleanup && on.cleanup_after_s == 120 && on.note.empty(),
          "orphanCleanup true with 120 s (comments allowed)");
    const ImpactSettings low = impact_settings(R"({"impacts": {"orphanCleanup": true, "orphanCleanupAfter": 2}})");
    check(low.orphan_cleanup && low.cleanup_after_s == 10 && low.note.find("orphanCleanupAfter") != std::string::npos,
          "under 10 s: 10 s, with a note");
    const ImpactSettings high = impact_settings(R"({"impacts": {"orphanCleanupAfter": 99999}})");
    check(high.cleanup_after_s == 3600 && !high.note.empty(), "over an hour: an hour, with a note");
    const ImpactSettings wrong = impact_settings(R"({"impacts": {"orphanCleanup": "yes", "staminaLifeTime": 0}})");
    check(!wrong.orphan_cleanup && wrong.stamina_lifetime && wrong.note.find("orphanCleanup") != std::string::npos &&
              wrong.note.find("staminaLifeTime") != std::string::npos,
          "not booleans: the defaults, each named in the note");
    check(!impact_settings(R"({"impacts": true})").orphan_cleanup && !impact_settings(R"({"impacts": true})").note.empty(),
          "an impacts that is no object: the defaults, with a note");
    check(impact_settings(R"({"impacts": {"orphanCleanupAfter": 30.5}})").cleanup_after_s == 30, "a fraction: whole seconds");
    if (g_fail) {
        std::printf("impact_settings_test: %d failure(s)\n", g_fail);
        return 1;
    }
    std::puts("impact_settings_test: defaults, staminaLifeTime, orphanCleanup and its delay, bounds, wrong values");
    return 0;
}
