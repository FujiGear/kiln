// SPDX-License-Identifier: MIT
// kiln.render v7's world faces (faces.cpp): the depth test against Kiln's copy of the game's scene depth (reverse Z,
// finite planes, render size; faces_core.h linear_depth / covered / face_alpha / depth_texel). The sky (0) covers
// nothing. Compiled by gen_faces.sh into faces_spv.h.
#version 450
#ifdef KILN_HDR_OUTPUT
#extension GL_GOOGLE_include_directive : require
#include "overlay_color.glsl"
layout(constant_id = 0) const uint output_mode = 1;
#endif
layout(set = 0, binding = 0, r32f) uniform readonly image2D scene;
layout(push_constant) uniform P {
    vec4 r0, r1, r2;
    vec4 proj;   // .w: occluded alpha
    vec4 depth;  // the game's two planes, bias (m), bias share of the distance
    vec2 scale;
    uint flags;
    uint pad;
} p;
layout(location = 0) in vec4 v_color;
layout(location = 1) in float v_dist;
layout(location = 0) out vec4 o;
void main() {
    float a = v_color.a;
    if ((p.flags & 1u) != 0u) {
        ivec2 size = imageSize(scene);
        ivec2 t = clamp(ivec2(floor(gl_FragCoord.xy * p.scale)), ivec2(0), size - 1);
        float d = imageLoad(scene, t).r;
        if (d > 0.0) {
            float n = min(p.depth.x, p.depth.y), f = max(p.depth.x, p.depth.y);
            float z = n * f / (n + d * (f - n));
            if (v_dist > z + p.depth.z + p.depth.w * v_dist) a *= p.proj.w;
        }
    }
    if (a <= 0.0) discard;
    o = vec4(v_color.rgb, a);
#ifdef KILN_HDR_OUTPUT
    o.rgb = overlay_output(o.rgb, output_mode);
#endif
}
