// SPDX-License-Identifier: MIT
// A failed join check is not evidence that its caller reset the tree.
#pragma once
namespace kiln::skills::diagnostic {
inline bool reset_cleared(int before, int after) { return before > 0 && after == 0; }
inline const char* rejection_suffix(bool foreign_reset_call) {
    return foreign_reset_call
        ? "foreign patch at skills/LoginResetCall; a reset is not observed (the patch may keep an over-budget tree)"
        : "a reset is not observed yet; Kiln reports it only if the reset actually clears the saved nodes";
}
}  // namespace kiln::skills::diagnostic
