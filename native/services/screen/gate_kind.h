// SPDX-License-Identifier: MIT
// kiln.screen's client-owned kind on the Gate (schema/registry/localScreen.json, lane G15): its actions' arguments (already
// checked against the schema by the actions framework, gate_actions.h) read into the service's own records. No game memory,
// no Vulkan: the host test runs it (core/tests/client_gate_test.cpp).
//   localScreen[world].play {strength, fadeIn, seconds, fadeOut, exposure, contrast, saturation, gamma, temperature,
//                           tint: [r, g, b, a], vignette: [r, g, b, a], vignetteRadius, vignetteSoftness, fill: [r, g, b, a], order}
//   localScreen[world].stop {handle, immediate}   (no handle: every effect of the calling mod)
// What the schema cannot say (a colour is four numbers 0..1) is checked here and refused gate:range, never clamped.
#pragma once
#include <cmath>
#include <string>

#include "../../core/src/gate_actions.h"
#include "services/kiln_screen.h"

namespace kscreen {

// a colour argument: [r, g, b, a], each 0..1 (absent: left as it is)
inline bool color_arg(const kiln::gate::actions::Args& a, const char* name, float out[4], std::string* why) {
    const auto& v = a.json(name);
    if (v.is_null()) return true;
    if (!v.is_array() || v.size() != 4) return *why = std::string("gate:range: play: \"") + name + "\" is [r, g, b, a]", false;
    float c[4];
    for (size_t i = 0; i < 4; ++i) {
        if (!v[i].is_number() || !std::isfinite(v[i].get<double>()) || v[i].get<double>() < 0 || v[i].get<double>() > 1)
            return *why = std::string("gate:range: play: \"") + name + "\" holds four numbers in [0, 1]", false;
        c[i] = static_cast<float>(v[i].get<double>());
    }
    for (size_t i = 0; i < 4; ++i) out[i] = c[i];
    return true;
}

inline bool effect_from_args(const kiln::gate::actions::Args& a, KilnScreenEffect* out, std::string* why) {
    KilnScreenEffect e = kiln_screen_effect_defaults();
    e.order = static_cast<int32_t>(a.integer("order", 0));
    e.strength = static_cast<float>(a.number("strength", 1.0));
    e.fade_in = static_cast<float>(a.number("fadeIn", 0));
    e.seconds = static_cast<float>(a.number("seconds", -1));
    e.fade_out = static_cast<float>(a.number("fadeOut", 0));
    e.exposure = static_cast<float>(a.number("exposure", 0));
    e.contrast = static_cast<float>(a.number("contrast", 1));
    e.saturation = static_cast<float>(a.number("saturation", 1));
    e.gamma = static_cast<float>(a.number("gamma", 1));
    e.temperature = static_cast<float>(a.number("temperature", 0));
    e.vignette_radius = static_cast<float>(a.number("vignetteRadius", 0.5));
    e.vignette_softness = static_cast<float>(a.number("vignetteSoftness", 0.5));
    if (!color_arg(a, "tint", e.tint, why) || !color_arg(a, "vignette", e.vignette, why) || !color_arg(a, "fill", e.fill, why)) return false;
    *out = e;
    return true;
}

}  // namespace kscreen
