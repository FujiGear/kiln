// SPDX-License-Identifier: MIT
// gate: binder definitions (kiln.content's guard code bytes; game.cpp's guarded read and write)
// kiln.content: the guards' code bytes (store.cpp: the stack and level guards) through kiln.internal.hooks v2 patch_code
// (../../core/src/hooks_protect_internal.h). kiln.hooks records them as Kiln's own change, so code_state reads them
// MANAGED and hosted ShroudForge reads the exe file's byte there (since 0.2.0-dev.32.19; before, the unrecorded byte made
// ShroudForge refuse the whole file and its spawns stayed "not ready"). Switching a guard back off undoes that patch.
// Without the table, or when kiln.hooks refuses, the byte is written directly as before, with a warning (once each).
// game.cpp's patch_code_byte supplies the game-memory reads and writes; tests/guard_code_test.cpp a fake table.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <vector>

#include "../../core/src/hooks_protect_internal.h"

namespace kc::guard_code {

// The table when it has both v2 members, else nullptr.
inline const KilnHooksInternalApi* usable(const KilnHooksInternalApi* t) {
    return t && t->header.size >= offsetof(KilnHooksInternalApi, unpatch_code) + sizeof(t->unpatch_code) && t->patch_code &&
                   t->unpatch_code
               ? t
               : nullptr;
}

struct Patch {
    uintptr_t address;
    uint8_t original, installed;
    KilnHandle handle;
};

struct State {
    std::mutex mu;
    std::vector<Patch> patches;  // under mu; newest last
    std::atomic<bool> warned_missing{false}, warned_refused{false};
};

// The byte at `address` from `expect` to `value` (already `value`: done; neither: false). Our own newest patch there
// that put `expect` over `value` is undone through kiln.hooks (the byte goes back through it); otherwise kiln.hooks
// patches it. read(uintptr_t, uint8_t&) -> bool and write(uintptr_t, uint8_t) -> bool touch game memory directly;
// warn(const char*) logs.
template <class Read, class Write, class Warn>
bool patch_byte(State& state, const KilnHooksInternalApi* table, uint64_t owner, uintptr_t address, uint8_t expect,
                uint8_t value, Read&& read, Write&& write, Warn&& warn) {
    uint8_t now = 0;
    if (!read(address, now) || (now != expect && now != value)) return false;
    if (now == value) return true;
    std::lock_guard lock(state.mu);
    const KilnHooksInternalApi* t = usable(table);
    for (auto it = state.patches.rbegin(); it != state.patches.rend(); ++it) {
        if (it->address != address) continue;
        if (t && it->installed == now && it->original == value) {
            const KilnResult rc = t->unpatch_code(it->handle);
            state.patches.erase(std::next(it).base());
            if (rc == KILN_OK && read(address, now) && now == value) return true;
            if (!read(address, now) || (now != expect && now != value)) return false;
            if (now == value) return true;
        }
        break;
    }
    if (!t) {
        if (!state.warned_missing.exchange(true))
            warn("kiln.hooks' internal table (kiln.internal.hooks v2) is not there: a guard's code byte is written "
                 "directly, and hosted ShroudForge reads it as another module's change (its spawns may stay \"not ready\")");
        return write(address, value);
    }
    KilnHandle h = 0;
    const KilnResult rc = t->patch_code(owner, address, &value, 1, &h);
    if (rc == KILN_OK && h) {
        state.patches.push_back({address, now, value, h});
        return true;
    }
    if (!state.warned_refused.exchange(true)) {
        char text[256];
        std::snprintf(text, sizeof text,
                      "kiln.hooks did not record a guard's code byte (result %d): it is written directly, and hosted "
                      "ShroudForge reads it as another module's change (its spawns may stay \"not ready\")",
                      static_cast<int>(rc));
        warn(text);
    }
    return write(address, value);
}

}  // namespace kc::guard_code
