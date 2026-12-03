// SPDX-License-Identifier: MIT
// FallSpeed's arithmetic (kiln.rules falls.cpp; docs/kiln/services/rules.md "Falling"), kept free of the game so the host
// tests run it. gravity_apply_velocity_actor (docs/re/rules.md 7.2) picks a falling gravity when the velocity's y is not
// above 0 (PlayerLocomotion's own value for a player), adds it over the step, then holds the y to minus a top falling
// speed. The rule scales that falling gravity and that top speed by one factor, so the whole fall runs at that fraction
// of the game's speed: the shape of the game's fall, slower or faster. A rising character (a jump) keeps the game's
// gravity, so jumps are as high as before.
#pragma once
#include <algorithm>
#include <cmath>

namespace kiln_fall {

// Kiln's bound on the factor (as on the glider's sink): a hook never makes a fall the game cannot handle.
constexpr float kMaxFactor = 10.0f;

// A caller's factor as the hooks use it: not finite or negative is the game's own (1), above the bound is the bound.
inline float clean(float v) { return std::isfinite(v) && v >= 0.0f ? std::min(v, kMaxFactor) : 1.0f; }

// The gravity the game picked for this step, `g`, for a character whose velocity's y is `vy`. True when it changed.
inline bool gravity(float vy, float factor, float* g) {
    if (factor == 1.0f || !std::isfinite(vy) || vy > 0.0f || !std::isfinite(*g)) return false;
    const float r = *g * factor;
    if (!std::isfinite(r) || r == *g) return false;
    *g = r;
    return true;
}

// The top falling speed the game holds the velocity to (positive; the game negates it), `top`. True when it changed.
inline bool limit(float factor, float* top) {
    if (factor == 1.0f || !std::isfinite(*top) || *top < 0.0f) return false;
    const float r = *top * factor;
    if (!std::isfinite(r) || r == *top) return false;
    *top = r;
    return true;
}

}  // namespace kiln_fall
