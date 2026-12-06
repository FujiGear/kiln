// SPDX-License-Identifier: MIT
// gate: binder creatureState (guarded mod callback at the inline before-hit
// seam)
#include "combat_internal.h"
#include "inline_hit.h"
#include <windows.h>
namespace kc::inlinehit {
const void *template_component(uintptr_t world, uint32_t entity) {
    if (!get_template || !world || !entity)
        return nullptr;
    __try {
        return get_template(world, fnv1a("keen::ecs::Destructible"), entity);
    } // keen::ecs::Destructible (FNV-1a)
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
bool guarded(KilnInlineHitFn fn, const KilnInlineHit *facts, KilnInlineHitChange *change, void *user) {
    __try {
        fn(facts, change, user);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace kc::inlinehit

#include "environment_damage.h"
namespace kc::environment {
bool guarded(KilnEnvironmentDamageFn fn, const KilnEnvironmentDamage *event, void *user) {
    __try {
        fn(event, user);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace kc::environment
