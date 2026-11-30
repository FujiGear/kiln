// SPDX-License-Identifier: MIT
// kiln.ui.theme's one UI scale (kiln_ui_theme.h KilnUiScale): the game's own pixels per UI unit, read each game UI frame
// (ui_scale.cpp; the same canvas fields menu_page.cpp and menu_footer.cpp read: docs/re/game-ui.md "Canvas"), times the
// player's Kiln size. Pure: no game, no ImGui; tests/theme_test.cpp checks it.
//
// The game lays its UI out on a canvas of 1920x1080 units times its UI-scale setting s, grown along the window's longer
// side, and draws a unit as min(w / 1920s, h / 1080s) pixels. Before the game's UI ran (or where the read fails) Kiln uses
// the same rule at s = 1: min(w / 1920, h / 1080), what the design's plates use (1 at 1080p, 4/3 at 3440x1440, 2 at 4K).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "services/kiln_ui_theme.h"

namespace kui::uiscale {

struct Metrics {
    float canvas_w = 0, canvas_h = 0;    // units
    float vx = 0, vy = 0, vw = 0, vh = 0;  // pixels
    float ppu = 0;                        // pixels per unit
};

// The game's values make sense (the same bounds as menu_page.cpp's plausible(), and canvas x ppu close to the viewport,
// which the game's own update guarantees: docs/re/game-ui.md).
inline bool plausible(const Metrics& m) {
    auto in = [](float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    if (!(in(m.ppu, 0.05f, 50.0f) && in(m.canvas_w, 100.0f, 100000.0f) && in(m.canvas_h, 100.0f, 100000.0f) &&
          in(m.vw, 1.0f, 65536.0f) && in(m.vh, 1.0f, 65536.0f) && in(m.vx, -65536.0f, 65536.0f) && in(m.vy, -65536.0f, 65536.0f)))
        return false;
    return std::fabs(m.canvas_w * m.ppu - m.vw) <= std::max(2.0f, m.vw * 0.01f) &&
           std::fabs(m.canvas_h * m.ppu - m.vh) <= std::max(2.0f, m.vh * 0.01f);
}

// The display rule at UI scale 1 for a picture of w x h pixels (0 for nonsense).
inline float display_ppu(float w, float h) {
    if (!(std::isfinite(w) && std::isfinite(h)) || w < 1 || h < 1) return 0;
    return std::min(w / 1920.0f, h / 1080.0f);
}

// The canvas the game would make at UI scale s for w x h pixels (docs/re/game-ui.md: 1920s * max(1, a), 1080s * max(1, 1/a)
// with a = (w / h) / (1920 / 1080)), and its ppu.
inline Metrics display_metrics(float w, float h, float s = 1.0f) {
    Metrics m;
    const float ppu = display_ppu(w, h);
    if (!(ppu > 0) || !(s > 0)) return m;
    const float a = (w / h) / (1920.0f / 1080.0f);
    m.canvas_w = 1920.0f * s * std::max(1.0f, a);
    m.canvas_h = 1080.0f * s * std::max(1.0f, 1.0f / a);
    m.ppu = ppu / s;
    m.vw = w;
    m.vh = h;
    return m;
}

// How long the game's last metrics stay in use without a new UI frame (a loading screen, a hitch) before the display
// rule takes over: one second.
inline constexpr uint64_t kFreshMs = 1000;

// The scale from what is known: the game's metrics read `age_ms` ago (`have`), the overlay's size, the player's Kiln size
// and text step.
inline KilnUiScale compute(bool have, const Metrics& game, uint64_t age_ms, uint64_t ui_frame, float overlay_w, float overlay_h,
                           float player_scale, float text_scale) {
    KilnUiScale s{};
    s.size = sizeof s;
    const float player = std::isfinite(player_scale) ? std::clamp(player_scale, 0.5f, 2.0f) : 1.0f;
    s.player_scale = player;
    s.text_scale = std::isfinite(text_scale) && text_scale > 0 ? text_scale : 1.0f;
    const bool use_game = have && age_ms <= kFreshMs && plausible(game);
    Metrics m = use_game ? game : display_metrics(overlay_w, overlay_h);
    if (!(m.ppu > 0)) m = display_metrics(1920, 1080);  // nothing known yet: the design's own canvas
    s.source = use_game ? KILN_UI_SCALE_GAME : KILN_UI_SCALE_DISPLAY;
    s.pixels_per_unit = m.ppu;
    const float base = display_ppu(m.vw, m.vh);
    s.game_scale = base > 0 ? m.ppu / base : 1.0f;  // 1 / s: above 1 when the game draws its UI larger than its default
    s.scale = m.ppu * player;
    s.canvas_width = m.canvas_w;
    s.canvas_height = m.canvas_h;
    s.viewport_x = m.vx;
    s.viewport_y = m.vy;
    s.viewport_width = m.vw;
    s.viewport_height = m.vh;
    s.ui_frame = use_game ? ui_frame : 0;
    return s;
}

}  // namespace kui::uiscale
