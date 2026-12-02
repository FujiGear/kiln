// SPDX-License-Identifier: MIT
// A failed join check is not evidence that its caller reset the tree.
#pragma once
#include <cstdint>
namespace kiln::skills::diagnostic {
// The saved slot can keep an id at level zero; only the upper three bits encode the unlocked level.
inline bool unlocked_slot(uint32_t id, uint8_t level) { return id != 0 && (level >> 5) != 0; }
inline bool reset_cleared(int before, int after) { return before > 0 && after == 0; }
inline const char* rejection_suffix(bool foreign_reset_call) {
    return foreign_reset_call
        ? "foreign patch at skills/LoginResetCall; a reset is not observed (the patch may keep an over-budget tree)"
        : "a reset is not observed yet; Kiln reports it only if the reset actually clears the saved nodes";
}
}  // namespace kiln::skills::diagnostic
