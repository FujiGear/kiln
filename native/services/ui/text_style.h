// SPDX-License-Identifier: MIT
// Game character styles and the pure kiln.render text pass builder (no ImGui or game memory).
// style.cpp supplies reflected offsets and publishes decoded records; render.cpp only measures glyph advances and
// executes these passes. Outlines approximate the game's shader with eight copies one pixel away, ignoring outlineSize.
#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "look_palette.h"
#include "services/kiln_render.h"

namespace kui::textstyle {

inline constexpr size_t kStyleCount = 9;
inline constexpr const char* kStylePaths[kStyleCount] = {
    "", "hud.playerName", "map.playerName", "map.markerLabel", "map.locationName", "hud.bossName",
    "menu.header1", "hud.celebrationMain", "menu.buttonHint"
};
struct Style {
    bool available = false;
    float size_units = 0, spacing = 0;
    bool bold = false, uppercase = false, outline = false, shadow = false;
    bool italic = false;  // Kiln's type styles only (KILN_TEXT_STYLE_UI_*): the game's italic faces
    uint32_t fill = 0xffffffffu, outline_color = 0, shadow_color = 0;
    float shadow_x = 0, shadow_y = 0;
};
using Cache = std::array<Style, kStyleCount>;

// Offsets supplied by field_offset, including the active flags' exact reflected names. No layout guesses at runtime.
enum Field : size_t {
    kSize, kSpacing, kBold, kUppercase, kColor, kOutline, kOutlineColor, kOutlineSize, kShadow, kShadowColor, kShadowOffset,
    kActiveSize, kActiveTracking, kActiveVariant, kActiveUppercase, kActiveColor, kActiveOutline, kActiveShadow, kFieldCount
};
struct FieldSpec { const char* path; size_t bytes; };
inline constexpr FieldSpec kFields[kFieldCount] = {
    {"fontSize", 4}, {"spacing", 4}, {"bold", 1}, {"uppercase", 1}, {"color.value", 4}, {"outline", 1},
    {"outlineColor.value", 4}, {"outlineSize", 4}, {"dropShadow", 1}, {"dropShadowColor.value", 4}, {"dropShadowOffset", 8},
    {"activeProperties.size", 1}, {"activeProperties.tracking", 1}, {"activeProperties.variant", 1},
    {"activeProperties.uppercase", 1}, {"activeProperties.color", 1}, {"activeProperties.outline", 1},
    {"activeProperties.dropShadow", 1}
};
struct Layout {
    std::array<size_t, kFieldCount> offset;
    Layout() { offset.fill(SIZE_MAX); }
};
inline bool fits(size_t at, size_t bytes, size_t len) { return at <= len && bytes <= len - at; }
inline Style decode(const uint8_t* data, size_t len, const Layout& l) {
    Style s;
    if (!data) return s;
    for (size_t i = 0; i < kFieldCount; ++i)
        if (!fits(l.offset[i], kFields[i].bytes, len)) return s;
    auto bit = [&](Field f) { return data[l.offset[f]] != 0; };
    auto number = [&](Field f) { float v; std::memcpy(&v, data + l.offset[f], 4); return v; };
    auto color = [&](Field f) { uint32_t v; std::memcpy(&v, data + l.offset[f], 4); return look::from_keen(v); };
    if (bit(kActiveSize)) s.size_units = number(kSize);
    if (bit(kActiveTracking)) s.spacing = number(kSpacing);
    s.bold = bit(kActiveVariant) && bit(kBold); // the game's italic variant is not read (Kiln's UI_* styles have italic)
    s.uppercase = bit(kActiveUppercase) && bit(kUppercase);
    if (bit(kActiveColor)) s.fill = color(kColor);
    s.outline = bit(kActiveOutline) && bit(kOutline);
    if (s.outline) s.outline_color = color(kOutlineColor);
    s.shadow = bit(kActiveShadow) && bit(kShadow);
    if (s.shadow) {
        s.shadow_color = color(kShadowColor);
        std::memcpy(&s.shadow_x, data + l.offset[kShadowOffset], 4);
        std::memcpy(&s.shadow_y, data + l.offset[kShadowOffset] + 4, 4);
    }
    if (!std::isfinite(s.size_units) || s.size_units < 0 || !std::isfinite(s.spacing) ||
        !std::isfinite(s.shadow_x) || !std::isfinite(s.shadow_y)) return {};
    s.available = true;
    return s;
}
inline void context_size(Style& s, uint32_t id, float small, float caps_xlarge) {
    if (id == KILN_TEXT_STYLE_PLAYER_NAME || id == KILN_TEXT_STYLE_HINT) s.size_units = small;
    else if (id == KILN_TEXT_STYLE_TITLE) s.size_units = caps_xlarge;
    if (!std::isfinite(s.size_units) || s.size_units < 0) s = {};
}

// Valid UTF-8 scalars only; malformed bytes are returned one at a time, unchanged by uppercase().
inline size_t rune(std::string_view text, size_t at, uint32_t& cp) {
    const auto c = static_cast<uint8_t>(text[at]);
    cp = c;
    if (c < 0x80) return 1;
    const size_t n = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 1;
    if (n == 1 || n > text.size() - at) return 1;
    uint32_t value = c & ((1u << (7 - n)) - 1);
    for (size_t i = 1; i < n; ++i) {
        const auto b = static_cast<uint8_t>(text[at + i]);
        if ((b & 0xc0) != 0x80) return 1;
        value = (value << 6) | (b & 0x3f);
    }
    if ((n == 2 && value < 0x80) || (n == 3 && value < 0x800) || (n == 4 && value < 0x10000) ||
        value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return 1;
    cp = value;
    return n;
}
// A letter's simple capital in the scripts of Kiln's languages and the game's (Latin-1, Latin Extended-A: Polish, Czech,
// Turkish, Hungarian...; Greek; Cyrillic), else the code point itself. Dotless i is I; dotted i stays I's pair (Turkish
// İ needs the language, which a style does not know).
inline uint32_t capital(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if (cp < 0x80) return cp;
    if ((cp >= 0xe0 && cp <= 0xf6) || (cp >= 0xf8 && cp <= 0xfe)) return cp - 32;
    if (cp == 0xff) return 0x178;  // y-diaeresis
    if (cp == 0xb5) return 0x39c;  // micro sign -> capital Mu
    if (cp >= 0x100 && cp <= 0x17f) {
        if (cp == 0x131) return 'I';
        if (cp == 0x17f) return 'S';                         // long s
        if (cp == 0x138 || cp == 0x149 || cp == 0x178) return cp;  // kra, n preceded by apostrophe: none; Y-diaeresis
        if (cp <= 0x137 || (cp >= 0x14a && cp <= 0x177)) return (cp & 1) ? cp - 1 : cp;  // capital even, small odd
        return (cp & 1) ? cp : cp - 1;                       // 0x139..0x148, 0x179..0x17e: capital odd, small even
    }
    if (cp >= 0x3b1 && cp <= 0x3cb) return cp == 0x3c2 ? 0x3a3 : cp - 32;  // Greek; final sigma
    if (cp == 0x3ac) return 0x386;
    if (cp >= 0x3ad && cp <= 0x3af) return cp - 37;
    if (cp == 0x3cc) return 0x38c;
    if (cp == 0x3cd || cp == 0x3ce) return cp - 63;
    if (cp >= 0x430 && cp <= 0x44f) return cp - 32;  // Cyrillic
    if (cp >= 0x450 && cp <= 0x45f) return cp - 80;
    if ((cp >= 0x460 && cp <= 0x481) || (cp >= 0x48a && cp <= 0x4bf) || (cp >= 0x4d0 && cp <= 0x52f)) return (cp & 1) ? cp - 1 : cp;
    if (cp >= 0x4c1 && cp <= 0x4ce) return (cp & 1) ? cp : cp - 1;
    if (cp == 0x4cf) return 0x4c0;
    return cp;
}
inline void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {  // capital() answers nothing above the BMP
        out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}
inline std::string uppercase(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size();) {
        uint32_t cp;
        const size_t n = rune(text, at, cp);
        const bool malformed = n == 1 && cp >= 0x80;
        const uint32_t up = malformed ? cp : capital(cp);
        if (n == 2 && cp == 0xdf) out += "SS";
        else if (up != cp) append_utf8(out, up);
        else out.append(text.substr(at, n));  // unchanged (malformed bytes too)
        at += n;
    }
    return out;
}

struct Input {
    float x, y, size_units, width, height, default_pixels;
    uint32_t flags;
    float unit_pixels = 0;  // pixels per UI unit (Kiln's type styles: kiln.ui.theme's UI scale); 0: min(width / 1920, height / 1080)
};

// Kiln's game-look type scale (KILN_TEXT_STYLE_UI_FIRST..LAST, kiln.ui.theme): resolved by theme.cpp from the design
// tokens in effect (a mod's push_tokens included) into a style and the UI scale. Unset (a host test, an older theme):
// those ids draw plain.
inline constexpr bool is_ui_style(uint32_t id) { return id >= KILN_TEXT_STYLE_UI_FIRST && id <= KILN_TEXT_STYLE_UI_LAST; }
struct UiResolved {
    Style style;
    float unit_pixels = 0;
};
using UiResolver = bool (*)(uint32_t id, UiResolved* out);
inline UiResolver& ui_resolver() {
    static UiResolver r = nullptr;
    return r;
}
// The game face a style draws with: KILN_UI_FONT_GAME, _BOLD, _ITALIC or _BOLD_ITALIC.
inline uint32_t face_of(const Style& s) {
    return s.italic ? (s.bold ? KILN_UI_FONT_GAME_BOLD_ITALIC : KILN_UI_FONT_GAME_ITALIC) : (s.bold ? KILN_UI_FONT_GAME_BOLD : KILN_UI_FONT_GAME);
}
enum class PassKind { shadow, outline, fill };
struct Pass { PassKind kind; float x, y; uint32_t color; };
struct Glyph { size_t at, bytes; float x, y; };
struct Plan {
    bool plain = false;
    uint32_t face = KILN_UI_FONT_DEFAULT;
    float pixels = 0, tracking = 0, width = 0, height = 0;
    std::string text;
    std::vector<Glyph> glyphs;
    std::array<Pass, 10> passes{};
    size_t count = 0;
};

// measure(face, pixels, glyph UTF-8, byte count) returns that glyph's advance. These exact advances plus tracking
// determine both the measured bounding box and every glyph's draw position, including after uppercase expansion.
template<class Measure>
Plan build(uint32_t id, const Style& style, const Input& in, std::string_view text, Measure measure) {
    Plan p;
    p.plain = id == KILN_TEXT_STYLE_NONE || (id >= kStyleCount && !is_ui_style(id)) || !style.available;
    p.text = !p.plain && style.uppercase ? uppercase(text) : std::string(text);
    if (p.text.empty()) return p;
    if (p.plain) {
        p.pixels = in.size_units > 0 ? std::min(in.size_units, 512.0f) : in.default_pixels;
        p.passes[p.count++] = {PassKind::fill, std::floor(in.x), std::floor(in.y), 0xffffffffu};
        return p; // render.cpp delegates this case to the existing text call with no flags
    }
    const float scale = in.unit_pixels > 0 ? in.unit_pixels : std::min(in.width / 1920.0f, in.height / 1080.0f);
    const float units = in.size_units > 0 ? in.size_units : style.size_units;
    p.pixels = units > 0 ? units * scale : in.default_pixels;
    p.face = face_of(style);
    p.tracking = style.spacing * p.pixels;
    if (!std::isfinite(p.pixels) || p.pixels <= 0 || !std::isfinite(p.tracking) || scale <= 0) return p;
    float x = 0, y = 0;
    bool have_glyph = false;
    for (size_t at = 0; at < p.text.size();) {
        uint32_t cp;
        const size_t bytes = rune(p.text, at, cp);
        if (cp == '\n') {
            p.width = std::max(p.width, x);
            x = 0; y += p.pixels; have_glyph = false;
        } else if (cp != '\r') {
            if (have_glyph) x += p.tracking;
            p.glyphs.push_back({at, bytes, x, y});
            x += measure(p.face, p.pixels, p.text.data() + at, bytes);
            have_glyph = true;
        }
        at += bytes;
    }
    p.width = std::max(p.width, x);
    p.height = y + p.pixels;
    float left = in.x, top = in.y;
    if (in.flags & KILN_RENDER_TEXT_RIGHT) left -= p.width;
    else if (in.flags & KILN_RENDER_TEXT_CENTER_X) left -= p.width * 0.5f;
    if (in.flags & KILN_RENDER_TEXT_CENTER_Y) top -= p.height * 0.5f;
    if (style.shadow) p.passes[p.count++] = {PassKind::shadow, left + style.shadow_x * scale, top + style.shadow_y * scale, style.shadow_color};
    if (style.outline) {
        constexpr int offsets[8][2] = {{-1,0}, {1,0}, {0,-1}, {0,1}, {-1,-1}, {1,-1}, {-1,1}, {1,1}};
        for (const auto& o : offsets) p.passes[p.count++] = {PassKind::outline, left + o[0], top + o[1], style.outline_color};
    }
    p.passes[p.count++] = {PassKind::fill, left, top, style.fill};
    return p;
}

} // namespace kui::textstyle
