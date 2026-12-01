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

// ---- the controller glyphs (inputAssets.gamepadButtons.<family>.<button>): recognisable stand-ins ----
// Each button a light grey shape with its name in dark letters, as the game's pictures are shaped: face buttons a disc
// with the family's letter (PlayStation: its symbol drawn), shoulders and triggers a wide pill (LB, R2, ZL...), the menu
// buttons a smaller pill, the d-pad a plus (the pressed direction dark), the sticks a ring with L or R (arrows beside
// the directional ones). Grey, like every placeholder: not the game's art, but a hint bar's layout reads true.

// A 5x7 letter for the names (the ones the glyphs use): seven rows of five, top first, '#' ink; null for others.
inline const char* pad_letter(char ch) {
    switch (ch) {
        case 'A': return ".###." "#...#" "#...#" "#####" "#...#" "#...#" "#...#";
        case 'B': return "####." "#...#" "#...#" "####." "#...#" "#...#" "####.";
        case 'L': return "#...." "#...." "#...." "#...." "#...." "#...." "#####";
        case 'R': return "####." "#...#" "#...#" "####." "#.#.." "#..#." "#...#";
        case 'T': return "#####" "..#.." "..#.." "..#.." "..#.." "..#.." "..#..";
        case 'X': return "#...#" "#...#" ".#.#." "..#.." ".#.#." "#...#" "#...#";
        case 'Y': return "#...#" "#...#" ".#.#." "..#.." "..#.." "..#.." "..#..";
        case 'Z': return "#####" "....#" "...#." "..#.." ".#..." "#...." "#####";
        case 'M': return "#...#" "##.##" "#.#.#" "#.#.#" "#...#" "#...#" "#...#";
        case 'V': return "#...#" "#...#" "#...#" "#...#" "#...#" ".#.#." "..#..";
        case '1': return "..#.." ".##.." "..#.." "..#.." "..#.." "..#.." ".###.";
        case '2': return ".###." "#...#" "....#" "...#." "..#.." ".#..." "#####";
        case '+': return "....." "..#.." "..#.." "#####" "..#.." "..#.." ".....";
        case '-': return "....." "....." "....." "#####" "....." "....." ".....";
        default: return nullptr;
    }
}
// Ink coverage of `text` laid out centred at (cx, cy), `h` pixels tall (letters 5x7 with one column between), at (x, y).
inline float pad_text_ink(const char* text, float cx, float cy, float h, float x, float y) {
    const size_t n = std::char_traits<char>::length(text);
    if (!n) return 0;
    const float cell = h / 7, w = cell * (6 * static_cast<float>(n) - 1);
    const float lx = (x - (cx - w * 0.5f)) / cell, ly = (y - (cy - h * 0.5f)) / cell;
    if (lx < 0 || ly < 0 || ly >= 7) return 0;
    const int col = static_cast<int>(lx), row = static_cast<int>(ly), k = col / 6, in = col % 6;
    if (k >= static_cast<int>(n) || in == 5) return 0;
    const char* g = pad_letter(text[k]);
    return g && g[row * 5 + in] == '#' ? 1.0f : 0.0f;
}

inline Art pad_placeholder(const std::string& path) {
    const size_t dot = path.rfind('.');
    const std::string button = dot == std::string::npos ? path : path.substr(dot + 1);
    const bool ps = path.find(".playstation.") != std::string::npos, nx = path.find(".nintendoSwitch.") != std::string::npos;
    auto is = [&](const char* s) { return button == s; };
    auto starts = [&](const char* s) { return button.rfind(s, 0) == 0; };
    enum class Shape { disc, pill, small_pill, dpad, stick };
    Shape shape = Shape::disc;
    const char* name = "";
    int symbol = -1;  // PlayStation's face symbols: 0 cross, 1 circle, 2 square, 3 triangle
    int dir = -1;     // the d-pad's pressed direction (0 up, 1 down, 2 left, 3 right), the sticks' arrows (4 vertical, 5 horizontal)
    bool press = false;
    const char* face[4] = {"faceBottom", "faceRight", "faceLeft", "faceTop"};
    for (int i = 0; i < 4; ++i)
        if (is(face[i])) {
            static const char* const kXbox[4] = {"A", "B", "X", "Y"};
            static const char* const kSwitch[4] = {"B", "A", "Y", "X"};
            if (ps) symbol = i;
            else name = nx ? kSwitch[i] : kXbox[i];
        }
    if (starts("shoulder")) {
        shape = Shape::pill;
        const bool left = starts("shoulderLeft"), upper = button.find("Upper") != std::string::npos;
        if (ps) name = left ? (upper ? "L1" : "L2") : (upper ? "R1" : "R2");
        else if (nx) name = left ? (upper ? "L" : "ZL") : (upper ? "R" : "ZR");
        else name = left ? (upper ? "LB" : "LT") : (upper ? "RB" : "RT");
    }
    if (starts("system")) shape = Shape::small_pill, name = is("systemLeft") ? (nx ? "-" : "V") : (nx ? "+" : "M");
    if (starts("dpad")) {
        shape = Shape::dpad;
        dir = is("dpadUp") ? 0 : is("dpadDown") ? 1 : is("dpadLeft") ? 2 : is("dpadRight") ? 3 : -1;
    }
    if (starts("leftStick") || starts("rightStick")) {
        shape = Shape::stick;
        name = starts("leftStick") ? "L" : "R";
        press = button.find("Press") != std::string::npos;
        dir = button.find("Vertical") != std::string::npos ? 4 : button.find("Horizontal") != std::string::npos ? 5 : -1;
    }
    const bool arrows = shape == Shape::stick && dir >= 4;
    const uint32_t W = shape == Shape::pill ? 128 : shape == Shape::small_pill ? 96 : arrows ? 88 : 64, H = 64;
    Painter p(W, H);
    constexpr float kBody = 0.82f, kInk = 0.16f;
    p.fill([&](float, float, float px, float py, float* c) {
        float body = 0, ink = 0;
        for (int sy = 0; sy < 3; ++sy)  // 3x3 samples a pixel
            for (int sx = 0; sx < 3; ++sx) {
                const float x = px - 0.5f + (sx + 0.5f) / 3, y = py - 0.5f + (sy + 0.5f) / 3;
                const float cx = arrows ? 32 : W * 0.5f, cy = 32;
                bool b = false, k = false;
                switch (shape) {
                    case Shape::disc: b = std::hypot(x - cx, y - cy) < 27; break;
                    case Shape::pill: b = box_sd(x, y, cx, cy, 58, 22, 22) < 0; break;
                    case Shape::small_pill: b = box_sd(x, y, cx, cy, 40, 18, 18) < 0; break;
                    case Shape::dpad: {
                        const bool arm_v = std::fabs(x - cx) < 10 && std::fabs(y - cy) < 28, arm_h = std::fabs(y - cy) < 10 && std::fabs(x - cx) < 28;
                        b = arm_v || arm_h;
                        const bool rim = b && !((std::fabs(x - cx) < 6.5f && std::fabs(y - cy) < 24.5f) || (std::fabs(y - cy) < 6.5f && std::fabs(x - cx) < 24.5f));
                        const bool lit = (dir == 0 && y < cy - 10) || (dir == 1 && y > cy + 10) || (dir == 2 && x < cx - 10) || (dir == 3 && x > cx + 10);
                        k = b && (rim || lit);
                        break;
                    }
                    case Shape::stick: {
                        const float r = std::hypot(x - cx, y - cy);
                        b = r < 28;
                        k = press ? false : (r > 22 && r < 28);
                        if (arrows) {  // two small triangles beside the ring
                            const float u = x - 76, v = y - cy;
                            const bool up = dir == 4 ? (v < -4 && v > -22 && std::fabs(u) < (v + 22) * 0.55f) : (u > -12 && u < 0 && std::fabs(v) < 10 + u * 0.8f);
                            const bool dn = dir == 4 ? (v > 4 && v < 22 && std::fabs(u) < (22 - v) * 0.55f) : (u < 12 && u > 0 && std::fabs(v) < 10 - u * 0.8f);
                            if (up || dn) b = k = true;
                        }
                        break;
                    }
                }
                if (b && *name) k = k || pad_text_ink(name, cx, cy, shape == Shape::small_pill ? 20 : 26, x, y) > 0;
                if (b && symbol >= 0) {  // PlayStation's symbols as strokes
                    const float u = x - cx, v = y - cy;
                    switch (symbol) {
                        case 0: k = k || (std::fabs(std::fabs(u) - std::fabs(v)) < 3.5f && std::fabs(u) < 12); break;
                        case 1: k = k || std::fabs(std::hypot(u, v) - 11) < 2.5f; break;
                        case 2: k = k || (std::max(std::fabs(u), std::fabs(v)) < 12 && std::max(std::fabs(u), std::fabs(v)) > 7.5f); break;
                        default: {
                            const float d = std::max(v - 9, std::fabs(u) * 1.7f - v - 11);
                            k = k || (d < 0 && d > -4.5f);
                        }
                    }
                }
                body += b ? 1.0f / 9 : 0, ink += k ? 1.0f / 9 : 0;
            }
        const float g = ink > 0 ? kBody + (kInk - kBody) * std::min(1.0f, ink / std::max(body, 1e-3f)) : kBody;
        c[0] = c[1] = c[2] = g, c[3] = body;
    });
    return p.done(0, 0, 0, 0);
}

inline Art placeholder_art(const std::string& path) {
    auto has = [&](const char* s) { return path.find(s) != std::string::npos; };
    auto white = [](float alpha, float* c) { c[0] = c[1] = c[2] = 1, c[3] = alpha; };
    if (has("gamepadButtons")) return pad_placeholder(path);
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
    if (has("sliderKnob") || has("circle") || has("holdProgress") || has("isNew")) {
        const bool ring = has("Outline") || has("Range"), soft = has("SoftGlow");
        Painter p(64, 64);
        p.fill([&](float, float, float x, float y, float* c) {
            const float d = std::hypot(x - 32, y - 32) - 26;
            if (soft) return white(1 - smooth(-26, 6, d), c);
            white(ring ? 1 - smooth(1.5f, 3, std::fabs(d)) : 1 - smooth(-1, 1, d), c);
            if (has("sliderKnob")) c[0] = c[1] = c[2] = 0.82f;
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
