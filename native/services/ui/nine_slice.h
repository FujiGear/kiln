// SPDX-License-Identifier: MIT
// kiln.ui.theme's nine-slice drawing (kiln_ui_theme.h KilnUiNineSlice): where the nine pieces of an image go on the screen
// and which part of the texture each one samples. Pure: no ImGui; theme.cpp adds the quads to a draw list,
// tests/theme_test.cpp checks the maths.
//
// The game's art keeps its nine-slice borders as fractions of the texture (keen::UiBorder): a button's 25 % caps, a
// frame's 25 % corners. The corners keep their shape, the edges stretch along their side, the centre both ways. Two rules
// the sampler needs (kiln.ui's textures are sampled bilinear with clamp-to-edge, one mip level):
//  - a piece never samples less than one texel across: a border of 50 % top and 50 % bottom (the game's buttons) leaves no
//    centre in the source, so the centre row samples the one texel row at the cut, inset half a texel each way, instead of
//    a zero-height row that blends the two halves (the design's "slight vertical inset ... sampling seam");
//  - borders drawn thicker than the rectangle shrink together, keeping their proportions (CSS border-image's rule).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace kui::nine {

struct Quad {
    float x0, y0, x1, y1;  // screen
    float u0, v0, u1, v1;  // texture
};

struct Input {
    float x0, y0, x1, y1;                // destination
    float tw, th;                        // the texture's size, pixels
    float su0 = 0, sv0 = 0, su1 = 1, sv1 = 1;  // the source rectangle, 0..1
    float border[4] = {0, 0, 0, 0};      // left, top, right, bottom: fractions of the source rectangle
    float edge[4] = {0, 0, 0, 0};        // drawn thickness, pixels (all 0: source pixels x scale)
    float scale = 1;                     // drawn pixels per source pixel when edge is all 0
    bool center = true;                  // draw the middle piece
    bool flip_x = false, flip_y = false;
};

struct Result {
    std::array<Quad, 9> quads{};
    size_t count = 0;
};

inline bool finite(float v) { return std::isfinite(v); }

// One axis: the drawn positions a0 < a1 < a2 < a3 and the texture coordinates t0..t3 of the three pieces.
struct Axis {
    float d[4];  // drawn
    float t[4];  // texture
};

inline Axis axis(float d0, float d1, float s0, float s1, float texels, float b0, float b1, float e0, float e1) {
    Axis a{};
    const float span = s1 - s0;         // source span, 0..1 of the texture
    const float src_px = span * texels;  // source span in pixels
    // the cuts in the source, fractions of the source span, each side at most the whole and both together at most 1
    b0 = std::clamp(finite(b0) ? b0 : 0.0f, 0.0f, 1.0f);
    b1 = std::clamp(finite(b1) ? b1 : 0.0f, 0.0f, 1.0f);
    if (b0 + b1 > 1.0f) {
        const float k = 1.0f / (b0 + b1);
        b0 *= k;
        b1 *= k;
    }
    // drawn thicknesses that do not fit shrink together
    const float len = std::max(0.0f, d1 - d0);
    e0 = std::max(0.0f, e0), e1 = std::max(0.0f, e1);
    if (e0 + e1 > len && e0 + e1 > 0) {
        const float k = len / (e0 + e1);
        e0 *= k;
        e1 *= k;
    }
    a.d[0] = d0;
    a.d[1] = d0 + e0;
    a.d[2] = d1 - e1;
    a.d[3] = d1;
    float c0 = s0 + b0 * span, c1 = s1 - b1 * span;
    // the centre samples at least one texel: cuts that meet (or nearly) sample the texel row at the cut
    const float texel = texels > 0 ? 1.0f / texels : 0.0f;
    if (src_px > 0 && (c1 - c0) < texel) {
        const float mid = std::clamp((c0 + c1) * 0.5f, s0 + texel * 0.5f, s1 - texel * 0.5f);
        c0 = mid - texel * 0.5f;
        c1 = mid + texel * 0.5f;
    }
    a.t[0] = s0;
    a.t[1] = c0;
    a.t[2] = c1;
    a.t[3] = s1;
    return a;
}

inline Result slice(const Input& in) {
    Result r;
    if (!(finite(in.x0) && finite(in.y0) && finite(in.x1) && finite(in.y1))) return r;
    if (!(in.x1 > in.x0 && in.y1 > in.y0) || !(in.tw > 0 && in.th > 0)) return r;
    const float su0 = std::clamp(in.su0, 0.0f, 1.0f), su1 = std::clamp(in.su1, 0.0f, 1.0f);
    const float sv0 = std::clamp(in.sv0, 0.0f, 1.0f), sv1 = std::clamp(in.sv1, 0.0f, 1.0f);
    if (!(su1 > su0 && sv1 > sv0)) return r;
    const bool one = in.border[0] <= 0 && in.border[1] <= 0 && in.border[2] <= 0 && in.border[3] <= 0;
    if (one) {  // stretched: a mask, a gradient, a glow
        Quad q{in.x0, in.y0, in.x1, in.y1, su0, sv0, su1, sv1};
        if (in.flip_x) std::swap(q.u0, q.u1);
        if (in.flip_y) std::swap(q.v0, q.v1);
        r.quads[r.count++] = q;
        return r;
    }
    const bool edges = in.edge[0] > 0 || in.edge[1] > 0 || in.edge[2] > 0 || in.edge[3] > 0;
    const float sc = finite(in.scale) && in.scale > 0 ? in.scale : 1.0f;
    const float sw = (su1 - su0) * in.tw, sh = (sv1 - sv0) * in.th;  // source pixels
    auto thick = [&](int i, float src) { return edges ? (finite(in.edge[i]) ? in.edge[i] : 0.0f) : std::clamp(in.border[i], 0.0f, 1.0f) * src * sc; };
    // flipping mirrors the art: the left border's art lands on the right, drawn with the right side's thickness
    const int L = in.flip_x ? 2 : 0, R = in.flip_x ? 0 : 2, T = in.flip_y ? 3 : 1, B = in.flip_y ? 1 : 3;
    const Axis ax = axis(in.x0, in.x1, su0, su1, in.tw, in.border[L], in.border[R], thick(L, sw), thick(R, sw));
    const Axis ay = axis(in.y0, in.y1, sv0, sv1, in.th, in.border[T], in.border[B], thick(T, sh), thick(B, sh));
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            if (!in.center && i == 1 && j == 1) continue;
            Quad q{ax.d[i], ay.d[j], ax.d[i + 1], ay.d[j + 1], ax.t[i], ay.t[j], ax.t[i + 1], ay.t[j + 1]};
            if (!(q.x1 > q.x0 && q.y1 > q.y0)) continue;  // a border drawn 0 thick, or a rectangle the edges fill
            if (in.flip_x) {  // the same pieces, sampled mirrored: u runs from the source's right to its left
                q.u0 = su0 + su1 - q.u0;
                q.u1 = su0 + su1 - q.u1;
            }
            if (in.flip_y) {
                q.v0 = sv0 + sv1 - q.v0;
                q.v1 = sv0 + sv1 - q.v1;
            }
            r.quads[r.count++] = q;
        }
    return r;
}

}  // namespace kui::nine
