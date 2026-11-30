// SPDX-License-Identifier: MIT
// The render harness's placeholders for when the game is not installed (CI): a synthetic UI configuration with the same
// field paths kiln.ui.theme reads (fake_game.h), neutral grey procedural art of the same kind as each field's (frames with
// transparent middles, stones, white masks, glows, gradients) with nine-slice borders like the game's, sound events with
// made-up GUIDs, and a font resource whose four faces are the system's serif (Noto Serif / Liberation Serif / DejaVu) so
// the italic and bold paths run. None of it resembles the game's art; it shows layout, slicing and tinting only.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "fake_game.h"

namespace harness {

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float smooth(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}

struct Painter {
    Art a;
    Painter(uint32_t w, uint32_t h) {
        a.w = w, a.h = h;
        a.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    }
    template <class F>  // f(u, v, x, y) -> {r, g, b, a} 0..1, over the pixel centres
    void fill(F f) {
        for (uint32_t y = 0; y < a.h; ++y)
            for (uint32_t x = 0; x < a.w; ++x) {
                float c[4] = {0, 0, 0, 0};
                f((x + 0.5f) / a.w, (y + 0.5f) / a.h, x + 0.5f, y + 0.5f, c);
                uint8_t* p = &a.rgba[(static_cast<size_t>(y) * a.w + x) * 4];
                for (int k = 0; k < 4; ++k) p[k] = static_cast<uint8_t>(std::lround(clamp01(c[k]) * 255));
            }
    }
    Art done(float l, float t, float r, float b) {
        a.border[0] = l, a.border[1] = t, a.border[2] = r, a.border[3] = b;
        return a;
    }
};

// distance from a point to a rounded box of half size (hx, hy), radius rad, centred at (cx, cy): < 0 inside
inline float box_sd(float x, float y, float cx, float cy, float hx, float hy, float rad) {
    const float qx = std::fabs(x - cx) - hx + rad, qy = std::fabs(y - cy) - hy + rad;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - rad;
}

inline Art placeholder_art(const std::string& path) {
    auto has = [&](const char* s) { return path.find(s) != std::string::npos; };
    auto white = [](float alpha, float* c) { c[0] = c[1] = c[2] = 1, c[3] = alpha; };
    if (has("fancyBox.frame")) {  // a double grey rule with corner studs, transparent middle
        const bool tb_only = path == "menu.fancyBox.frame" || has("frameTopMinimal");
        Painter p(256, tb_only ? 128 : 256);
        const float W = static_cast<float>(p.a.w), H = static_cast<float>(p.a.h);
        p.fill([&](float, float, float x, float y, float* c) {
            const float dx = std::min(x, W - x), dy = std::min(y, H - y), d = tb_only ? dy : std::min(dx, dy);
            float a = 0;
            a = std::max(a, 1 - smooth(1.0f, 2.2f, std::fabs(d - 9)));
            a = std::max(a, 0.6f * (1 - smooth(0.4f, 1.4f, std::fabs(d - 15))));
            if (!tb_only && dx < 26 && dy < 26) a = std::max(a, 1 - smooth(5, 6.5f, std::hypot(dx - 11, dy - 11)));
            c[0] = c[1] = c[2] = 0.78f, c[3] = a;
        });
        return tb_only ? p.done(0.25f, 0.5f, 0.25f, 0.5f) : p.done(0.25f, 0.25f, 0.25f, 0.25f);
    }
    if (has("backgroundPattern")) {  // rings
        Painter p(256, 256);
        p.fill([&](float u, float v, float, float, float* c) {
            const float r = std::hypot(u - 0.5f, v - 0.5f) * 10;
            white(0.6f * (1 - smooth(0.05f, 0.18f, std::fabs(r - std::round(r)))), c);
        });
        return p.done(0, 0, 0, 0);
    }
    if (has("backgroundShape") || has("basicWidgetBackground") || (has("roundedBoxSmall") && !has("Outline"))) {  // filled masks
        Painter p(128, 128);
        const float rad = has("roundedBox") ? 18.f : 4.f;
        p.fill([&](float, float, float x, float y, float* c) { white(1 - smooth(-1, 1, box_sd(x, y, 64, 64, 62, 62, rad)), c); });
        const float b = has("roundedBox") ? 0.4f : has("basicWidget") ? 0.1f : 0.25f;
        return p.done(b, b, b, b);
    }
    if (has("Outline") || has("outline") || has("HighlightOutline")) {
        Painter p(128, 128);
        const float rad = has("rounded") ? 18.f : has("circle") ? 0.f : 4.f;
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = has("circle") ? std::hypot(x - 64, y - 64) - 58 : box_sd(x, y, 64, 64, 60, 60, rad);
            white(1 - smooth(1.5f, 3.0f, std::fabs(d)), c);
        });
        const float b = has("circle") || has("itemSlot") ? 0 : has("rounded") ? 0.4f : 0.1f;
        return p.done(b, b, b, b);
    }
    if (has("button.") || has("Button")) {  // a stone: grey body, darker rim, a lighter rail; pointed or square ends
        const bool glow = has("backGlow"), orn = has("ornament"), destr = has("Destructive"), plain = has("standaloneSmall");
        Painter p(272, 96);
        p.fill([&](float, float, float x, float y, float* c) {
            const float point = plain ? 0 : std::max(0.0f, 24 - std::min(x, 272 - x)) * 0.9f;  // pointed ends
            const float d = box_sd(x, y, 136, 48, 128, 30 - point * 0.6f, plain ? 3 : 10);
            if (glow) return white(0.8f * (1 - smooth(-24, 10, d)), c);
            if (orn) return white((1 - smooth(0.6f, 1.6f, std::fabs(d + 4))) + (1 - smooth(2, 4, std::hypot(x - 136, y - 18))), c);
            const float in = 1 - smooth(-1, 1, d), rim = 1 - smooth(1, 3, std::fabs(d + 2.5f));
            const float g = 0.42f + 0.08f * (1 - std::fabs(y - 48) / 30) + 0.12f * rim;
            c[0] = destr ? g + 0.12f : g, c[1] = destr ? g * 0.85f : g, c[2] = destr ? g * 0.85f : g + 0.02f, c[3] = in;
        });
        return p.done(0.25f, 0.5f, 0.25f, 0.5f);
    }
    if (has("toggle")) {
        const bool on = has("toggleOn"), glow = has("backGlow");
        Painter p(135, 90);
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = box_sd(x, y, 67.5f, 45, 52, 20, 20);
            if (glow) return white(0.7f * (1 - smooth(-20, 12, d)), c);
            const float dot = std::hypot(x - (on ? 92 : 43), y - 45) - 16;
            const float body = 1 - smooth(-1, 1, d);
            const float g = on ? 0.62f : 0.38f;
            c[0] = c[1] = c[2] = dot < 0 ? 0.9f : g, c[3] = std::max(body, 1 - smooth(-1, 1, dot));
        });
        return p.done(0, 0, 0, 0);
    }
    if (has("sliderKnob") || has("circle") || has("holdProgress") || has("isNew") || has("gamepadButtons")) {
        const bool ring = has("Outline") || has("Range"), soft = has("SoftGlow");
        Painter p(64, 64);
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = std::hypot(x - 32, y - 32) - 26;
            if (soft) return white(1 - smooth(-26, 6, d), c);
            white(ring ? 1 - smooth(1.5f, 3, std::fabs(d)) : 1 - smooth(-1, 1, d), c);
            if (has("sliderKnob") || has("gamepad")) c[0] = c[1] = c[2] = 0.82f;
        });
        return p.done(0, 0, 0, 0);
    }
    if (has("diamond") || has("triangle")) {
        Painter p(100, 100);
        const bool tri = has("triangle");
        p.fill([&](float u, float v, float, float, float* c) {
            const float d = tri ? std::max(-v + 0.1f, std::fabs(u - 0.5f) * 1.8f + v - 0.95f) : std::fabs(u - 0.5f) + std::fabs(v - 0.5f) - 0.45f;
            white(1 - smooth(-0.01f, 0.01f, d), c);
        });
        return p.done(0, 0, 0, 0);
    }
    if (has("scrollbar.slider")) {
        Painter p(64, 256);
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = box_sd(x, y, 32, 128, 14, 124, 12);
            c[0] = c[1] = c[2] = 0.72f + 0.1f * (1 - std::fabs(x - 32) / 14), c[3] = 1 - smooth(-1, 1, d);
        });
        return p.done(0.5f, 0.25f, 0.5f, 0.25f);
    }
    if (has("scrollbar.range") || has("loadingBar") || has("topTabBackground") || has("headline")) {
        const bool bar = has("loadingBar.bar");
        Painter p(256, has("scrollbar") ? 480 : 64);
        const bool vertical = has("scrollbar");
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = vertical ? box_sd(x, y, 128, 240, 10, 236, 8) : box_sd(x, y, 128, 32, 124, 14, 6);
            const float g = bar ? 0.75f : 0.16f;
            c[0] = c[1] = c[2] = g, c[3] = (1 - smooth(-1, 1, d)) * (bar ? 1 : 0.9f);
        });
        return vertical ? p.done(0.5f, 0.2f, 0.5f, 0.2f) : p.done(0.1f, 0.5f, 0.1f, 0.5f);
    }
    if (has("gradients.alphaToRight") || has("EntryHighlight") || has("tabHighlight")) {
        Painter p(256, 16);
        p.fill([&](float u, float, float, float, float* c) { white(1 - u, c); });
        return p.done(0, 0, 0, 0);
    }
    if (has("gradients.alphaToBottom")) {
        Painter p(16, 256);
        p.fill([&](float, float v, float, float, float* c) { white(1 - v, c); });
        return p.done(0, 0, 0, 0);
    }
    if (has("Glow") || has("glow")) {
        Painter p(128, 128);
        const bool inner = has("Inner");
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = box_sd(x, y, 64, 64, 50, 50, 10);
            white(inner ? smooth(-24, 0, d) * (1 - smooth(0, 1, d)) : 1 - smooth(-18, 14, d), c);
        });
        return p.done(0.5f, 0.5f, 0.5f, 0.5f);
    }
    if (has("separator") || has("Separator")) {
        const bool vert = has("Vertical");
        Painter p(vert ? 8 : 480, vert ? 240 : 8);
        p.fill([&](float u, float v, float, float, float* c) {
            const float along = vert ? v : u, across = vert ? u : v;
            const float fade = has("LeftHeavy") ? 1 - along : 1 - std::fabs(along - 0.5f) * 2;
            white(fade * (1 - smooth(0.05f, 0.25f, std::fabs(across - 0.5f))), c);
        });
        return p.done(0, 0, 0, 0);
    }
    if (has("shapeBase") || has("itemSlot")) {
        Painter p(128, 128);
        p.fill([&](float, float, float x, float y, float* c) { white(1 - smooth(-1, 1, box_sd(x, y, 64, 64, 58, 58, 6)), c); });
        return p.done(0, 0, 0, 0);
    }
    Painter p(32, 32);  // anything else: a grey square
    p.fill([&](float, float, float, float, float* c) { c[0] = c[1] = c[2] = 0.5f, c[3] = 1; });
    return p.done(0, 0, 0, 0);
}

// The synthetic configuration over `art_paths` and `sound_paths`; fonts from the system's serif when found.
inline void load_placeholders(const std::vector<std::string>& art_paths, const std::vector<std::string>& sound_paths) {
    Game& g = G();
    g.source = "placeholders";
    FType* bundle = g.type("keen::FbUiBundle");
    bundle->kind = KILN_TYPE_STRUCT;
    bundle->hash = kBundleType;
    FType* ref = g.type("keen::UiImageReference");
    ref->size = 16, ref->kind = KILN_TYPE_TYPEDEF;
    FType* sref = g.type("keen::SoundContainerReference");
    sref->size = 16, sref->kind = KILN_TYPE_TYPEDEF;
    FType* f32 = g.type("keen::float32");
    f32->size = 4, f32->kind = KILN_TYPE_F32;
    FType* border = g.type("keen::UiBorder");
    border->size = 16;
    border->fields = {{"left", f32, 0}, {"top", f32, 4}, {"right", f32, 8}, {"bottom", f32, 12}};
    FType* nine = g.type("keen::UiNineSliceTexture");
    nine->size = 32;
    nine->fields = {{"image", ref, 0}, {"border", border, 16}};
    FType* plain = g.type("keen::UiTexture");
    plain->size = 16;
    plain->fields = {{"image", ref, 0}};
    uint64_t at = 64;
    std::vector<uint8_t> bytes(64, 0);
    for (const std::string& p : art_paths) {
        const Art a = placeholder_art(p);
        const bool sliced = a.border[0] > 0 || a.border[1] > 0 || a.border[2] > 0 || a.border[3] > 0;
        put_path(p, sliced ? nine : plain, at);
        bytes.resize(at + 32, 0);
        uint8_t guid[16];
        for (int i = 0; i < 4; ++i) {
            const uint32_t h = fnv1a((p + std::to_string(i)).c_str());
            std::memcpy(guid + i * 4, &h, 4);
        }
        std::memcpy(bytes.data() + at, guid, 16);
        std::memcpy(bytes.data() + at + 16, a.border, 16);
        put_resource_texture(guid, a);
        at += 32;
    }
    for (const std::string& p : sound_paths) {
        put_path(p, sref, at);
        bytes.resize(at + 16, 0);
        for (int i = 0; i < 4; ++i) {
            const uint32_t h = fnv1a((p + "#" + std::to_string(i)).c_str());
            std::memcpy(bytes.data() + at + i * 4, &h, 4);
        }
        at += 16;
    }
    g.bundle = bytes;
    bundle->size = static_cast<uint32_t>(bytes.size());

    // the font resource: fonts {off, count} of 32-byte records (a content hash first), one default language group whose
    // glyph sets are fonts 0..3 with variant masks 0 (regular), 1 (bold), 2 (italic), 3 (bold italic)
    const char* dirs[] = {"/usr/share/fonts/noto/NotoSerif-", "/usr/share/fonts/TTF/NotoSerif-", "/usr/share/fonts/liberation/LiberationSerif-",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSerif-"};
    const char* faces[] = {"Regular", "Bold", "Italic", "BoldItalic"};
    for (const char* d : dirs) {
        std::vector<std::vector<uint8_t>> ttf(4);
        bool all = true;
        for (int i = 0; i < 4; ++i) all = all && read_file(std::string(d) + faces[i] + ".ttf", ttf[i]);
        if (!all) continue;
        std::vector<uint8_t> res(16 + 4 * 32 + 24 + 4 * 20, 0);
        auto put = [&](size_t o, uint32_t v) { std::memcpy(&res[o], &v, 4); };
        put(0, 16);  // fonts at 16
        put(4, 4);
        const size_t groups = 16 + 4 * 32;
        put(8, static_cast<uint32_t>(groups - 8));
        put(12, 1);
        const size_t sets = groups + 24;
        put(groups + 8, static_cast<uint32_t>(sets - (groups + 8)));
        put(groups + 12, 4);
        res[groups + 0x14] = 1;  // the default language group
        for (int i = 0; i < 4; ++i) {
            KilnContentHash h{static_cast<uint32_t>(ttf[i].size()), 0xf0f0u + i, 2, 3};
            std::memcpy(&res[16 + i * 32], &h, sizeof h);
            g.blobs[blob_name(h)] = ttf[i];
            put(sets + i * 20, static_cast<uint32_t>(i));  // font index
            res[sets + i * 20 + 0x10] = static_cast<uint8_t>(i);  // variant mask
        }
        g.fonts = res;
        break;
    }
}

}  // namespace harness
