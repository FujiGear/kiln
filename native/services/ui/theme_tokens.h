// SPDX-License-Identifier: MIT
// kiln.ui.theme's design tokens (kiln_ui_theme.h): the approved design's colours, type scale, spacing, sizes and motion as
// one object, Kiln's defaults, a mod's overrides, the player's text scale, and the easing curve. Pure: no ImGui, no game.
// theme.cpp turns the tokens in effect into Dear ImGui's style and kiln.render's text styles; tests/theme_test.cpp checks
// these rules. The values are Kiln's design decisions (the round 2 mock's style.css, the pixel reference); none of the
// game's assets are here.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "services/kiln_render.h"
#include "services/kiln_ui.h"
#include "services/kiln_ui_theme.h"

namespace kui::theme {

// ---- colours ----
inline constexpr uint32_t kDefaultColors[KILN_UI_TOKEN_COLOR_COUNT] = {
    0xfffbecffu,  // INK
    0xc0cdd5ffu,  // SUB
    0xa8b2c2ffu,  // MUTED
    0x313146ffu,  // PANEL
    0x252531ffu,  // PANEL_DARK
    0x2e3042ffu,  // LIST_TOP
    0x262b3affu,  // LIST_BOTTOM
    0x202431ffu,  // FIELD
    0x1c202dffu,  // RAIL
    0x1b202dffu,  // BAR
    0x565a69ffu,  // EDGE
    0x636575ffu,  // FIELD_EDGE
    0x5c5d6affu,  // RULE
    0x393e50ffu,  // HOVER
    0x464756ffu,  // HOVER_CONTROL
    0x424454ffu,  // SELECTED
    0xcfb481ffu,  // SELECTED_BAR
    0xffcb8bffu,  // TRIM
    0xf5c558ffu,  // GOLD
    0xdfbd7cffu,  // TAB_RULE
    0xd6d5c6ffu,  // FOCUS_FILL
    0x222635ffu,  // FOCUS_INK
    0x3d4550ffu,  // FOCUS_SUB
    0xed854affu,  // EMBER
    0xa1d59dffu,  // OK
    0xa7d5edffu,  // INFO
    0xffe09bffu,  // WARN
    0xff9c99ffu,  // BAD
    0x51587718u,  // PATTERN (about 10 %)
    0xfff1baffu,  // BUTTON_LABEL
    0xffaeaeffu,  // DESTRUCTIVE_LABEL
    0xff6060ffu,  // DESTRUCTIVE
    0x111522a6u,  // SCRIM
    0x191e2dffu,  // TOOLTIP
    0xad9671ffu,  // TOOLTIP_EDGE
    0xdadbd6ffu,  // KEYCAP
    0x222634ffu,  // KEYCAP_INK
    0xa7a9a9ffu,  // KEYCAP_SHADE
    0xd9bc8affu,  // CAPTION_GOLD
    0xc9a86affu,  // SLIDER_FILL
    0xadb6c3ffu,  // PLACEHOLDER
    0x84806effu,  // DIVIDER
    0x282d3dffu,  // TOAST
    0x74717affu,  // TOAST_EDGE
    0x292d39ffu,  // BADGE
    0xa89772ffu,  // SCROLL_THUMB
};
static_assert(KILN_UI_TOKEN_COLOR_COUNT <= KILN_UI_TOKEN_COLORS && KILN_UI_TOKEN_COLOR_COUNT <= 64, "colour mask is 64 bits");

// The token names (Kiln.Ui's UiToken enum spells the same ones), for logs and the harness.
inline constexpr const char* kColorNames[KILN_UI_TOKEN_COLOR_COUNT] = {
    "ink", "sub", "muted", "panel", "panelDark", "listTop", "listBottom", "field", "rail", "bar", "edge", "fieldEdge",
    "rule", "hover", "hoverControl", "selected", "selectedBar", "trim", "gold", "tabRule", "focusFill", "focusInk",
    "focusSub", "ember", "ok", "info", "warn", "bad", "pattern", "buttonLabel", "destructiveLabel", "destructive", "scrim",
    "tooltip", "tooltipEdge", "keycap", "keycapInk", "keycapShade", "captionGold", "sliderFill", "placeholder", "divider",
    "toast", "toastEdge", "badge", "scrollThumb",
};

// ---- type: the design's type scale, as kiln.render's text styles KILN_TEXT_STYLE_UI_FIRST + i ----
inline constexpr int kTypeCount = KILN_TEXT_STYLE_UI_LAST - KILN_TEXT_STYLE_UI_FIRST + 1;
static_assert(kTypeCount <= KILN_UI_TYPE_STYLES, "KilnUiTokens.type holds them");
inline constexpr bool is_ui_style(uint32_t id) { return id >= KILN_TEXT_STYLE_UI_FIRST && id <= KILN_TEXT_STYLE_UI_LAST; }
inline constexpr int type_index(uint32_t id) { return static_cast<int>(id) - KILN_TEXT_STYLE_UI_FIRST; }

constexpr KilnUiTypeToken tt(float size, float tracking, float line, uint8_t face, uint8_t upper, uint8_t color) {
    return KilnUiTypeToken{size, tracking, line, face, upper, color, 0};
}
inline constexpr KilnUiTypeToken kDefaultType[kTypeCount] = {
    tt(46, 0.035f, 1.10f, KILN_UI_FACE_BOLD, 1, KILN_UI_TOKEN_INK),          // SCREEN_TITLE: "INSTALLED MODS"
    tt(43, 0.0f, 1.10f, KILN_UI_FACE_BOLD, 0, KILN_UI_TOKEN_INK),            // WINDOW_TITLE: window and detail titles
    tt(30, 0.0f, 1.15f, KILN_UI_FACE_BOLD, 0, KILN_UI_TOKEN_INK),            // SUBSECTION
    tt(25, 0.0f, 1.20f, KILN_UI_FACE_BOLD, 0, KILN_UI_TOKEN_INK),            // LIST_NAME: a row's name
    tt(24, 0.0f, 1.36f, KILN_UI_FACE_REGULAR, 0, KILN_UI_TOKEN_INK),         // BODY
    tt(21, 0.0f, 1.26f, KILN_UI_FACE_REGULAR, 0, KILN_UI_TOKEN_INK),         // CONTROL: values, choices, hints
    tt(18, 0.0f, 1.26f, KILN_UI_FACE_REGULAR, 0, KILN_UI_TOKEN_SUB),         // SECONDARY: second lines, metadata
    tt(16, 0.095f, 1.20f, KILN_UI_FACE_BOLD, 1, KILN_UI_TOKEN_SUB),          // CAPTION: caps captions
    tt(14, 0.095f, 1.20f, KILN_UI_FACE_BOLD, 1, KILN_UI_TOKEN_CAPTION_GOLD), // MARK: small origin marks and labels
    tt(18, 0.045f, 1.20f, KILN_UI_FACE_BOLD, 1, KILN_UI_TOKEN_MUTED),        // TAB: state tabs (chosen: INK)
    tt(21, 0.0f, 1.08f, KILN_UI_FACE_BOLD, 0, KILN_UI_TOKEN_BUTTON_LABEL),   // BUTTON: a button's label
    tt(15, 0.0f, 1.15f, KILN_UI_FACE_BOLD, 0, KILN_UI_TOKEN_KEYCAP_INK),     // KEYCAP: a key cap's legend
    tt(22, 0.0f, 1.26f, KILN_UI_FACE_ITALIC, 0, KILN_UI_TOKEN_PLACEHOLDER),  // PLACEHOLDER: an empty field's hint
};

// ---- metrics (UI units) ----
inline constexpr float kDefaultMetrics[KILN_UI_METRIC_COUNT] = {
    4, 8, 12, 16, 24, 32,  // the spacing scale
    32,                    // PANEL_PADDING
    22,                    // GUTTER
    30,                    // RAIL_GAP
    72,                    // OUTER_INSET
    254,                   // SIDEBAR_WIDTH
    66,                    // SIDEBAR_ROW
    82,                    // LIBRARY_ROW
    78,                    // PROPERTY_ROW
    112,                   // HEADER_HEIGHT
    84,                    // FOOTER_HEIGHT
    47,                    // CONTROL_HEIGHT
    49,                    // BUTTON_HEIGHT
    2,                     // FOCUS_WIDTH
    3,                     // FOCUS_OFFSET
    3,                     // KEYCAP_RADIUS
    0,                     // CORNER_RADIUS
    36,                    // SCROLL_MIN_THUMB
    17,                    // CUT_FADE
    56,                    // LIST_ICON
    25,                    // SCROLLBAR_WIDTH
    35,                    // FRAME_EDGE
    25,                    // BUTTON_EDGE
    3,                     // SELECTED_BAR
    1992,                  // WORK_MAX_WIDTH
    1,                     // HAIRLINE
};

// ---- motion ----
inline constexpr float kDefaultMotion[KILN_UI_MOTION_COUNT] = {
    220, 150, 140, 100, 70, 160, 4800, 200,  // durations, ms
    1000,                                    // HOVER_SOUND_MS (a cooldown: kept with reduced motion)
    6, 6, 1, 7,                              // travel, units
};
inline constexpr float kDefaultEasing[KILN_UI_EASINGS][4] = {
    {0.2f, 0.75f, 0.22f, 1.0f},   // STANDARD
    {0.42f, 0.0f, 1.0f, 1.0f},    // CLOSE (ease-in)
    {0.0f, 0.0f, 1.0f, 1.0f},     // LINEAR
    {0.25f, 0.1f, 0.25f, 1.0f},   // PRESS (ease)
};

// The motion entries reduced motion zeroes: every duration and travel, not the hover sound's cooldown.
inline constexpr bool reducible(int m) { return m != KILN_UI_MOTION_HOVER_SOUND_MS; }

// ---- the player's text scale ----
inline constexpr float kTextSteps[] = {0.8f, 1.0f, 1.2f, 1.4f};
inline float snap_text_scale(float v) {
    if (!std::isfinite(v)) return 1.0f;
    float best = 1.0f, gap = 1e9f;
    for (float s : kTextSteps)
        if (std::fabs(s - v) < gap) gap = std::fabs(s - v), best = s;
    return best;
}

struct Player {
    float text_scale = 1.0f;
    bool sounds = true;
    bool reduced_motion = false;
};

// Kiln's tokens with the player's settings.
inline KilnUiTokens defaults(const Player& p = {}, uint32_t revision = 0) {
    KilnUiTokens t{};
    t.size = sizeof t;
    t.revision = revision;
    std::memcpy(t.colors, kDefaultColors, sizeof kDefaultColors);
    std::memcpy(t.type, kDefaultType, sizeof kDefaultType);
    std::memcpy(t.metrics, kDefaultMetrics, sizeof kDefaultMetrics);
    std::memcpy(t.motion, kDefaultMotion, sizeof kDefaultMotion);
    std::memcpy(t.easing, kDefaultEasing, sizeof kDefaultEasing);
    t.text_scale = snap_text_scale(p.text_scale);
    if (p.reduced_motion) {
        t.flags |= KILN_UI_TOKENS_REDUCED_MOTION;
        for (int m = 0; m < KILN_UI_MOTION_COUNT; ++m)
            if (reducible(m)) t.motion[m] = 0;
    }
    if (!p.sounds) t.flags |= KILN_UI_TOKENS_SOUNDS_OFF;
    return t;
}

// A type token a caller gave, made safe: a size and spacing that are finite and in range, a face and colour that exist.
inline KilnUiTypeToken sane(const KilnUiTypeToken& in, const KilnUiTypeToken& fallback) {
    KilnUiTypeToken t = in;
    if (!std::isfinite(t.size) || t.size <= 0) t.size = fallback.size;
    t.size = std::min(t.size, 256.0f);
    if (!std::isfinite(t.tracking)) t.tracking = fallback.tracking;
    t.tracking = std::clamp(t.tracking, -0.2f, 1.0f);
    if (!std::isfinite(t.line_height) || t.line_height <= 0) t.line_height = fallback.line_height;
    t.line_height = std::clamp(t.line_height, 0.5f, 4.0f);
    if (t.face > KILN_UI_FACE_BOLD_ITALIC) t.face = fallback.face;
    if (t.color >= KILN_UI_TOKEN_COLOR_COUNT) t.color = fallback.color;
    t.uppercase = t.uppercase ? 1 : 0;
    t.reserved = 0;
    return t;
}

// The tokens `base` with an override applied (the masked entries; invalid numbers keep the base's). Reduced motion stays
// in force: an override cannot bring animation back for a player who turned it off.
inline KilnUiTokens apply(const KilnUiTokens& base, const KilnUiTokenOverride& o) {
    KilnUiTokens t = base;
    for (int i = 0; i < KILN_UI_TOKEN_COLOR_COUNT; ++i)
        if (o.color_mask & (1ull << i)) t.colors[i] = o.colors[i];
    for (int i = 0; i < kTypeCount; ++i)
        if (o.type_mask & (1u << i)) t.type[i] = sane(o.type[i], base.type[i]);
    for (int i = 0; i < KILN_UI_METRIC_COUNT; ++i)
        if ((o.metric_mask & (1u << i)) && std::isfinite(o.metrics[i]) && o.metrics[i] >= 0) t.metrics[i] = std::min(o.metrics[i], 8192.0f);
    const bool reduced = (base.flags & KILN_UI_TOKENS_REDUCED_MOTION) != 0;
    for (int i = 0; i < KILN_UI_MOTION_COUNT; ++i)
        if ((o.motion_mask & (1u << i)) && std::isfinite(o.motion[i]) && o.motion[i] >= 0 && !(reduced && reducible(i)))
            t.motion[i] = std::min(o.motion[i], 60000.0f);
    t.flags |= KILN_UI_TOKENS_OVERRIDDEN;
    return t;
}

// A type style's size in pixels: its units, times the player's text scale, times the UI scale (pixels per unit).
inline float type_pixels(const KilnUiTokens& t, uint32_t id, float units_override, float scale) {
    if (!is_ui_style(id)) return 0;
    const float units = units_override > 0 ? units_override : t.type[type_index(id)].size;
    return units * t.text_scale * scale;
}

// ---- easing: CSS cubic-bezier(x1, y1, x2, y2) at progress t (0..1), Newton then bisection on x ----
inline float bezier(const float e[4], float t) {
    if (!(t > 0)) return 0;
    if (t >= 1) return 1;
    const float x1 = std::clamp(e[0], 0.0f, 1.0f), y1 = e[1], x2 = std::clamp(e[2], 0.0f, 1.0f), y2 = e[3];
    auto coord = [](float a, float b, float s) {  // one coordinate of the curve with P0 = 0, P3 = 1
        const float u = 1 - s;
        return 3 * u * u * s * a + 3 * u * s * s * b + s * s * s;
    };
    auto slope = [](float a, float b, float s) {
        const float u = 1 - s;
        return 3 * u * u * a + 6 * u * s * (b - a) + 3 * s * s * (1 - b);
    };
    float s = t;
    for (int i = 0; i < 8; ++i) {
        const float x = coord(x1, x2, s) - t, d = slope(x1, x2, s);
        if (std::fabs(x) < 1e-5f) return coord(y1, y2, s);
        if (std::fabs(d) < 1e-6f) break;
        s = std::clamp(s - x / d, 0.0f, 1.0f);
    }
    float lo = 0, hi = 1;
    s = t;
    for (int i = 0; i < 40; ++i) {
        const float x = coord(x1, x2, s);
        if (std::fabs(x - t) < 1e-6f) break;
        (x < t ? lo : hi) = s;
        s = (lo + hi) * 0.5f;
    }
    return coord(y1, y2, s);
}

// A transition's eased progress: `elapsed_ms` into `duration_ms` (0 duration: done at once).
inline float progress(const KilnUiTokens& t, int ease, float elapsed_ms, float duration_ms) {
    if (!(duration_ms > 0)) return 1.0f;
    const int e = std::clamp(ease, 0, KILN_UI_EASINGS - 1);
    return bezier(t.easing[e], std::clamp(elapsed_ms / duration_ms, 0.0f, 1.0f));
}

// ---- the look palette (KILN_UI_ROLE_*) a token look gives look_info and Kiln.Ui's Palette ----
inline void roles(const KilnUiTokens& t, uint32_t out[16]) {
    std::memset(out, 0, 16 * sizeof(uint32_t));
    out[KILN_UI_ROLE_TEXT] = t.colors[KILN_UI_TOKEN_INK];
    out[KILN_UI_ROLE_TEXT_MUTED] = t.colors[KILN_UI_TOKEN_SUB];
    out[KILN_UI_ROLE_WINDOW_BG] = t.colors[KILN_UI_TOKEN_PANEL];
    out[KILN_UI_ROLE_PANEL_BG] = t.colors[KILN_UI_TOKEN_LIST_TOP];
    out[KILN_UI_ROLE_FRAME_BG] = t.colors[KILN_UI_TOKEN_FIELD];
    out[KILN_UI_ROLE_BORDER] = t.colors[KILN_UI_TOKEN_EDGE];
    out[KILN_UI_ROLE_ACCENT] = t.colors[KILN_UI_TOKEN_GOLD];
    out[KILN_UI_ROLE_BUTTON] = t.colors[KILN_UI_TOKEN_SELECTED];
    out[KILN_UI_ROLE_HEADER] = t.colors[KILN_UI_TOKEN_SELECTED];
    out[KILN_UI_ROLE_ATTENTION] = t.colors[KILN_UI_TOKEN_WARN];
    out[KILN_UI_ROLE_WARNING] = t.colors[KILN_UI_TOKEN_BAD];
    out[KILN_UI_ROLE_OK] = t.colors[KILN_UI_TOKEN_OK];
}

}  // namespace kui::theme
