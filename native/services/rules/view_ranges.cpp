// SPDX-License-Identifier: MIT
// gate: binder playerState (rules.*: the local viewer's HUD distances)
// EMBER #16 step 1: client 26430625, compass at 0xbe3915 (xmm7, horizontal distance squared), nameplate at
// 0xb6d763 (xmm6, radius before the game's square), near flag at 0x2bb577 and 0x2bb7be (xmm0, distance squared).
// Only the scalar lane changes. Never patch the shared 50 / 2500 getters: inventory transfers and the nameplate fade
// also use them. These hooks read the local viewer's snapshot, never the displayed player's server-world rules.
#include <windows.h>

#include <cmath>
#include <cstring>
#include <string>

#include "creative.h"
#include "kiln_hook.hpp"
#include "safetyhook.hpp"

namespace kiln_rules_view_ranges {
namespace {
kiln::MidHook2 h_compass, h_nameplate, h_near, h_near_extra;

void substitute(float& scalar, float KilnRulesPlayer::*field, float vanilla, bool squared) {
    KilnRulesPlayer r;
    if (!kiln_rules_bridge::local_rules(&r)) return;
    const float d = r.*field;
    if (!std::isfinite(d) || d <= 0.0f || d == vanilla) return;
    scalar = squared ? d * d : d;
}

// Sigdb pins the RIP operands and helper fingerprints. Also verify the read-only literal values before installing:
// a changed literal pool is not permission to override an unrelated threshold on an otherwise matching executable.
bool literal_value(uintptr_t at, float expected) {
    __try {
        float value;
        std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof value);
        return value == expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

void hk_compass(safetyhook::Context& c) { substitute(c.xmm7.f32[0], &KilnRulesPlayer::player_compass_distance, 200.0f, true); }
void hk_nameplate(safetyhook::Context& c) { substitute(c.xmm6.f32[0], &KilnRulesPlayer::player_nameplate_distance, 70.0f, false); }
void hk_near(safetyhook::Context& c) { substitute(c.xmm0.f32[0], &KilnRulesPlayer::player_near_distance, 50.0f, true); }
void hk_near_extra(safetyhook::Context& c) { hk_near(c); }

uint32_t install(const KilnApi* api, KilnOwner owner, std::string& off) {
    if (api->side() != KILN_SIDE_CLIENT) return 0;
    auto symbol = [api](const char* name, uintptr_t* at) {
        return api->symbol(KilnStr{name, std::strlen(name)}, at) == KILN_OK && *at;
    };
    auto literal = [&](const char* name, float expected) {
        uintptr_t at = 0;
        return symbol(name, &at) && literal_value(at, expected);
    };
    uint32_t bits = 0;
    auto one = [&](kiln::MidHook2& hook, const char* feature, const char* site, uint32_t bit,
                   void (*handler)(safetyhook::Context&), const char* value, float expected,
                   const char* extra = nullptr, float extra_expected = 0.0f) {
        uintptr_t at = 0;
        if (api->feature(KilnStr{feature, std::strlen(feature)}) && symbol(site, &at) && literal(value, expected) &&
            (!extra || literal(extra, extra_expected))) {
            if (hook.install(api, owner, at, handler, site)) bits |= bit;
            else kiln_rules_bridge::log(KILN_LOG_ERROR, (std::string("hooking ") + site + " failed").c_str());
        }
        if (!(bits & bit)) off += (off.empty() ? std::string() : ", ") + feature;
    };
    one(h_compass, "rules.player_compass", "rules/client.PlayerCompassDistance", KILN_RULES_HOOK_PLAYER_COMPASS,
        &hk_compass, "rules/client.CompassLiteral", 40000.0f);
    one(h_nameplate, "rules.player_nameplate", "rules/client.PlayerNameplateDistance", KILN_RULES_HOOK_PLAYER_NAMEPLATE,
        &hk_nameplate, "rules/client.NameplateBaseLiteral", 50.0f, "rules/client.NameplateExtraLiteral", 20.0f);
    one(h_near, "rules.player_near", "rules/client.PlayerNearDistance", KILN_RULES_HOOK_PLAYER_NEAR,
        &hk_near, "rules/client.NearLiteral", 2500.0f);
    one(h_near_extra, "rules.player_near_extra", "rules/client.PlayerNearDistanceExtra", KILN_RULES_HOOK_PLAYER_NEAR_EXTRA,
        &hk_near_extra, "rules/client.NearExtraLiteral", 2500.0f);
    return bits;
}
}  // namespace kiln_rules_view_ranges
