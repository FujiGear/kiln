// SPDX-License-Identifier: MIT
// A small software rasteriser for Dear ImGui's draw data: textured, vertex-coloured triangles with bilinear sampling
// (clamp to edge, texel centres at +0.5, as ImGui's Vulkan backend samples) and straight-alpha "over" blending into an
// RGBA8 picture. Close to the GPU result, not equal (no sRGB conversion, no MSAA). The same rules as tools/ui-preview's
// shim; kept here so the render harness has no dependency on the preview tool.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "imgui.h"

namespace harness {

struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // RGBA, rows top down
    void resize(int width, int height) {
        w = width, h = height;
        px.assign(static_cast<size_t>(w) * h * 4, 0);
    }
    uint8_t* at(int x, int y) { return &px[(static_cast<size_t>(y) * w + x) * 4]; }
};

struct Tex {
    const uint8_t* px = nullptr;
    int w = 0, h = 0, bpp = 0;
};

inline Tex tex_of(ImTextureID id) {
    auto* t = reinterpret_cast<ImTextureData*>(static_cast<uintptr_t>(id));
    if (!t || !t->Pixels) return {};
    return {static_cast<const uint8_t*>(t->Pixels), t->Width, t->Height, t->BytesPerPixel};
}

inline void sample(const Tex& t, float u, float v, float out[4]) {
    if (!t.px) {
        out[0] = out[1] = out[2] = out[3] = 1;
        return;
    }
    const float x = u * t.w - 0.5f, y = v * t.h - 0.5f;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    float acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const int xx = std::clamp(x0 + i, 0, t.w - 1), yy = std::clamp(y0 + j, 0, t.h - 1);
            const float wgt = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            const uint8_t* p = t.px + (static_cast<size_t>(yy) * t.w + xx) * t.bpp;
            if (t.bpp == 4) {
                for (int k = 0; k < 4; ++k) acc[k] += wgt * p[k] / 255.f;
            } else {
                acc[0] += wgt;
                acc[1] += wgt;
                acc[2] += wgt;
                acc[3] += wgt * p[0] / 255.f;
            }
        }
    for (int k = 0; k < 4; ++k) out[k] = acc[k];
}

inline void unpack(ImU32 col, float o[4]) {
    o[0] = ((col >> IM_COL32_R_SHIFT) & 0xFF) / 255.f;
    o[1] = ((col >> IM_COL32_G_SHIFT) & 0xFF) / 255.f;
    o[2] = ((col >> IM_COL32_B_SHIFT) & 0xFF) / 255.f;
    o[3] = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f;
}

inline void triangle(Picture& pic, const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c, const ImVec4& clip, const Tex& tex) {
    const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
    if (std::fabs(area) < 1e-8f) return;
    const int x0 = static_cast<int>(std::floor(std::max({std::min({a.pos.x, b.pos.x, c.pos.x}), clip.x, 0.f})));
    const int y0 = static_cast<int>(std::floor(std::max({std::min({a.pos.y, b.pos.y, c.pos.y}), clip.y, 0.f})));
    const int x1 = static_cast<int>(std::ceil(std::min({std::max({a.pos.x, b.pos.x, c.pos.x}), clip.z, static_cast<float>(pic.w)})));
    const int y1 = static_cast<int>(std::ceil(std::min({std::max({a.pos.y, b.pos.y, c.pos.y}), clip.w, static_cast<float>(pic.h)})));
    if (x0 >= x1 || y0 >= y1) return;
    const float inv = 1.0f / area;
    float ca[4], cb[4], cc[4];
    unpack(a.col, ca);
    unpack(b.col, cb);
    unpack(c.col, cc);
    const bool flat = a.col == b.col && b.col == c.col;
    const bool same_uv = a.uv.x == b.uv.x && b.uv.x == c.uv.x && a.uv.y == b.uv.y && b.uv.y == c.uv.y;
    float solid[4] = {1, 1, 1, 1};
    if (same_uv) sample(tex, a.uv.x, a.uv.y, solid);
    for (int y = y0; y < y1; ++y) {
        const float py = y + 0.5f;
        for (int x = x0; x < x1; ++x) {
            const float px = x + 0.5f;
            const float w0 = ((b.pos.x - px) * (c.pos.y - py) - (b.pos.y - py) * (c.pos.x - px)) * inv;
            const float w1 = ((c.pos.x - px) * (a.pos.y - py) - (c.pos.y - py) * (a.pos.x - px)) * inv;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float col[4];
            if (flat) std::memcpy(col, ca, sizeof col);
            else
                for (int k = 0; k < 4; ++k) col[k] = w0 * ca[k] + w1 * cb[k] + w2 * cc[k];
            float t[4];
            if (same_uv) std::memcpy(t, solid, sizeof t);
            else sample(tex, w0 * a.uv.x + w1 * b.uv.x + w2 * c.uv.x, w0 * a.uv.y + w1 * b.uv.y + w2 * c.uv.y, t);
            const float sa = col[3] * t[3];
            if (sa <= 0.0005f) continue;
            uint8_t* d = pic.at(x, y);
            for (int k = 0; k < 3; ++k) {
                const float s = col[k] * t[k];
                d[k] = static_cast<uint8_t>(std::clamp((s * sa + (d[k] / 255.f) * (1 - sa)) * 255.f + 0.5f, 0.f, 255.f));
            }
            d[3] = 255;
        }
    }
}

// What a renderer backend does with ImGui's textures each frame: create (here: the pixels stay where they are) and destroy.
inline void update_textures(ImDrawData* dd) {
    if (!dd->Textures) return;
    for (ImTextureData* t : *dd->Textures) {
        if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) {
            t->SetTexID(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(t)));
            t->SetStatus(ImTextureStatus_OK);
        } else if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames > 0) {
            t->SetTexID(ImTextureID_Invalid);
            t->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

inline void rasterise(Picture& pic, ImDrawData* dd) {
    for (ImDrawList* dl : dd->CmdLists) {
        const ImDrawVert* vb = dl->VtxBuffer.Data;
        const ImDrawIdx* ib = dl->IdxBuffer.Data;
        for (const ImDrawCmd& cmd : dl->CmdBuffer) {
            if (cmd.UserCallback) continue;
            const Tex tex = tex_of(cmd.GetTexID());
            for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawIdx* idx = ib + cmd.IdxOffset + i;
                triangle(pic, vb[cmd.VtxOffset + idx[0]], vb[cmd.VtxOffset + idx[1]], vb[cmd.VtxOffset + idx[2]], cmd.ClipRect, tex);
            }
        }
    }
}

}  // namespace harness
