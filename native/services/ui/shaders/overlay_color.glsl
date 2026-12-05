// SPDX-License-Identifier: MIT
// HDR only: sRGB -> linear -> 200-nit paper white. Shared by ImGui and world faces; alpha stays coverage.
vec3 overlay_output(vec3 srgb, uint mode) {
    vec3 s = clamp(srgb, 0.0, 1.0);
    vec3 linear = mix(pow((s + 0.055) / 1.055, vec3(2.4)), s / 12.92, lessThanEqual(s, vec3(0.04045)));
    if (mode == 1u) {
        // Linear Rec.709 -> Rec.2020; paper white relative to PQ's 10,000 nits.
        linear = mat3(0.627404, 0.069097, 0.016391,
                      0.329283, 0.919540, 0.088013,
                      0.043313, 0.011362, 0.895595) * linear;
        vec3 p = pow(linear * (200.0 / 10000.0), vec3(2610.0 / 16384.0));
        return pow((3424.0 / 4096.0 + (2413.0 / 128.0) * p) /
                   (1.0 + (2392.0 / 128.0) * p), vec3(2523.0 / 32.0));
    }
    return linear * (200.0 / 80.0); // scRGB: 1.0 is 80 nits, still Rec.709.
}
