// SPDX-License-Identifier: MIT
// gate: binder creatureState (guarded mod callback at the inline before-hit seam)
#include <windows.h>
#include "inline_hit.h"
namespace kc::inlinehit {
bool guarded(KilnInlineHitFn fn, const KilnInlineHit *facts, KilnInlineHitChange *change, void *user) {
    __try {
        fn(facts, change, user);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace kc::inlinehit
