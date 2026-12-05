// SPDX-License-Identifier: MIT
// ImGui's texture/vertex interface, HDR only. SDR uses the unchanged vendored fragment shader.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay_color.glsl"
layout(constant_id = 0) const uint output_mode = 1;
layout(location = 0) out vec4 fColor;
layout(set = 0, binding = 0) uniform texture2D _Texture;
layout(set = 1, binding = 0) uniform sampler _Sampler;
layout(location = 0) in struct { vec4 Color; vec2 UV; } In;
void main() {
    vec4 c = In.Color * texture(sampler2D(_Texture, _Sampler), In.UV.st);
    c.rgb = overlay_output(c.rgb, output_mode);
    fColor = c; // alpha is coverage, never gamma-corrected or paper-white scaled
}
