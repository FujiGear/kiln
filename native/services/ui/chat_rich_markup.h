// SPDX-License-Identifier: MIT
// The game's chat markup for one Kiln rich line (GitHub #44 phase 2, out/chat-design/DESIGN.md 4.1): pure and
// header-only, no game memory. chat_rich.cpp builds the vocabulary from the running build (the tag parser's own alias
// table and legacy image names, sigdb chatui/MarkupTags and chatui/MarkupImages; the styles' colours from keen::FbUiBundle
// through kiln.types) and hands it here with a decoded RichLine (chat_rich_wire.h).
//
// Rules (the line goes into the game's UI frame: a bad markup string is a crash there):
//  - Kiln escapes every text piece itself ('<' and '\' get a '\' before them, as the game's own LineEscape does);
//    server text is never passed as markup.
//  - Only tags of the build's own alias table are emitted, never nested: one tag per span, `<tag>text</tag>`.
//    `<img name>` only with a legacy image name of the build's table (DESIGN 4.1: the 22 legacy aliases).
//  - A span's colour maps to the reachable style (one that sets a colour and keeps the font size and case) of the nearest
//    hue (within kHueSpan degrees), or for a grey to the grey style of the nearest lightness (within kGreySpan); none close
//    enough (white, black, purple on today's builds): the bold variant, so it still stands out. With the game's styles
//    this is DESIGN 4.1's table: red -> warning, gold/yellow -> chatNameSelf, aqua/blue -> chatNameOther, green ->
//    upgradeHighlight, grey -> mutedItalic, white -> b. The line's own colour (the root component's) is
//    exact and set on the text object (chat.ui.linecolor), so spans in that colour get no tag when it is applied.
//  - Underline and strikethrough have no tag in the game: plain (the scrollback panel of phase 4 shows them).
//  - At most kMaxMarkupBytes; over it, or any other failure: no markup (the game's escaped plain line stays).
//
// Phase 5 (owner OK 12-02, lane chat-colors; chat_colors.h): the 10 further keen::FbUiCharacterStyles colours (redText,
// orangeText, greenText, hyperlink, the five chat message styles, secondaryText) become Style rows with `extension` set,
// added by add_extension() when Kiln's alias-miss hook resolves `<name>` to the style's identifier
// (`namedStyles/<name>/<name>`); nearest() then picks among them too (Vocabulary::extensions). An extension span closes
// with `</style>`, the parser's generic close, so it does not need the closing tag's miss hook. Player-name colours are
// chat_colors.h's own hook in the name's alias (nearest() with the extensions only while both markup hooks are in).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chat_rich_wire.h"
#include "chat_rich_keylabels.h"

namespace kui::chat_rich {

inline constexpr size_t kMaxMarkupBytes = 2048;
inline constexpr size_t kMaxTagBytes = 64;      // a tag name the builder emits
inline constexpr size_t kMaxPathBytes = 128;    // a style path read from the build's table
// How close a reachable style's colour must be: hue within kHueSpan degrees for a colour, lightness within kGreySpan
// (0..1) for a grey (chroma below kGreyChroma).
inline constexpr float kHueSpan = 35.0f;
inline constexpr float kGreySpan = 0.2f;
inline constexpr float kGreyChroma = 0.15f;

// Kiln's 16 named colours (kiln:chatlines palette indices 0-15, the &0-&f order of Text.Legacy), 0xRRGGBB.
// kiln-game-value: not a game value: Kiln's own TextColor palette (out/chat-design/WIRE-DECISIONS.md)
inline constexpr uint32_t kPalette[kPaletteSize] = {
    0x000000u, 0x0000AAu, 0x00AA00u, 0x00AAAAu, 0xAA0000u, 0xAA00AAu, 0xFFAA00u, 0xAAAAAAu,
    0x555555u, 0x5555FFu, 0x55FF55u, 0x55FFFFu, 0xFF5555u, 0xFF55FFu, 0xFFFF55u, 0xFFFFFFu,
};

// A component colour as 0xRRGGBB; false: inherit.
inline bool colour_rgb(uint32_t colour, uint32_t* rgb) {
    const uint32_t tag = colour >> kColourTagShift;
    if (tag == kColourExact) return *rgb = colour & kRgbMask, true;
    if (tag == kColourPalette && (colour & kRgbMask) < kPaletteSize) return *rgb = kPalette[colour & kRgbMask], true;
    return false;
}

struct Style {
    std::string tag;          // the alias the parser accepts
    std::string field;        // its style below keen::FbUiBundle ("namedStyles.warning")
    std::string path;         // what the alias resolves to ("namedStyles/warning/warning": the style's identifier)
    bool colour = false;      // the style sets a colour (read through kiln.types)
    uint32_t rgb = 0;
    bool bold = false;        // drawn bold
    bool sized = false;       // changes the font size (headings): never used for chat spans
    bool upper = false;       // upper-cases its text: never used
    bool extension = false;   // phase 5: reachable only through Kiln's alias-miss hook
};

struct Vocabulary {
    std::vector<Style> styles;
    std::string bold_tag, italic_tag;                          // the font variant aliases, empty when none
    std::vector<std::string> images;                           // legacy image names: what <img name> takes
    bool colours = false;     // the styles' colours were read (else: no span colours, bold for emphasis)
    bool extensions = false;  // phase 5: the alias-miss hook is in (none today)
};

inline bool tag_name_ok(std::string_view s) {
    if (s.empty() || s.size() > kMaxTagBytes) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

inline bool path_ok(std::string_view s) {
    if (s.empty() || s.size() > kMaxPathBytes || s.front() == '/' || s.back() == '/') return false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '/' && s[i - 1] == '/') return false;
        if (!(tag_name_ok(std::string_view(&c, 1)) || c == '/')) return false;
    }
    return true;
}

// One entry of the build's alias table: {name, path}. A path without '/' is a font variant ("bold", "italic", the names
// the game's table gives them); "a/b/c" is a style: its field is "a.b" (the bundle path without its last segment).
// False: the entry is not one Kiln can emit (it is then left out). `extension`: phase 5, a style reachable only through
// Kiln's alias-miss hook (add_extension).
inline bool add_tag(Vocabulary& v, std::string_view name, std::string_view path, bool extension = false) {
    if (!tag_name_ok(name) || !path_ok(path)) return false;
    const size_t last = path.rfind('/');
    if (last == std::string_view::npos) {
        if (extension) return false;
        if (path == "bold" && v.bold_tag.empty()) return v.bold_tag = std::string(name), true;
        if (path == "italic" && v.italic_tag.empty()) return v.italic_tag = std::string(name), true;
        return false;
    }
    Style s;
    s.tag = std::string(name);
    s.field = std::string(path.substr(0, last));
    for (char& c : s.field)
        if (c == '/') c = '.';
    s.path = std::string(path);
    s.extension = extension;
    v.styles.push_back(std::move(s));
    return true;
}

// Phase 5: `name` resolving to the bundle path `path` ("namedStyles/redText/redText") through Kiln's alias-miss hook
// (chat_colors.h extend(), which checks the build first); nearest() picks it only while Vocabulary::extensions is set.
inline bool add_extension(Vocabulary& v, std::string_view name, std::string_view path) { return add_tag(v, name, path, true); }

// One legacy image name of the build's table (the names <img name> takes; the table maps them to the image).
inline bool add_image(Vocabulary& v, std::string_view legacy) {
    if (!tag_name_ok(legacy)) return false;
    v.images.emplace_back(legacy);
    return true;
}

// The name to emit for an image component's text: one of the build's legacy names, else empty (the image is left out).
inline std::string_view image_name(const Vocabulary& v, std::string_view text) {
    for (const auto& legacy : v.images)
        if (text == legacy) return legacy;
    return {};
}

struct Hsl {
    float hue = 0, chroma = 0, light = 0;  // degrees, 0..1, 0..1
};
inline Hsl hsl(uint32_t rgb) {
    const float r = static_cast<float>(rgb >> 16 & 255u) / 255, g = static_cast<float>(rgb >> 8 & 255u) / 255,
                b = static_cast<float>(rgb & 255u) / 255;
    const float hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    Hsl o;
    o.chroma = hi - lo;
    o.light = (hi + lo) / 2;
    if (o.chroma <= 0) return o;
    if (hi == r) o.hue = 60 * ((g - b) / o.chroma);
    else if (hi == g) o.hue = 60 * ((b - r) / o.chroma + 2);
    else o.hue = 60 * ((r - g) / o.chroma + 4);
    if (o.hue < 0) o.hue += 360;
    return o;
}
inline float hue_gap(float a, float b) {
    const float d = a > b ? a - b : b - a;
    return d > 180 ? 360 - d : d;
}

// The reachable style for a span colour (index into v.styles), or -1: none close enough (the caller uses bold).
// `extensions`: may the extension styles be picked (nearest(v, rgb) uses v.extensions).
inline int nearest(const Vocabulary& v, uint32_t rgb, bool extensions) {
    if (!v.colours) return -1;
    const Hsl c = hsl(rgb);
    const bool grey = c.chroma < kGreyChroma;
    int best = -1;
    float best_gap = grey ? kGreySpan : kHueSpan;
    for (size_t i = 0; i < v.styles.size(); ++i) {
        const Style& s = v.styles[i];
        if (!s.colour || s.sized || s.upper || (s.extension && !extensions)) continue;
        const Hsl t = hsl(s.rgb);
        if ((t.chroma < kGreyChroma) != grey) continue;
        const float gap = grey ? (c.light > t.light ? c.light - t.light : t.light - c.light) : hue_gap(c.hue, t.hue);
        if (gap <= best_gap) best = static_cast<int>(i), best_gap = gap;
    }
    return best;
}
inline int nearest(const Vocabulary& v, uint32_t rgb) { return nearest(v, rgb, v.extensions); }

inline void escape_into(std::string& out, std::string_view text) {
    for (char c : text) {
        if (c == '<' || c == '\\') out += '\\';
        out += c;
    }
}

struct BuildOptions {
    bool line_colour = false;   // the root colour is set exactly on the text object (chat.ui.linecolor is live)
    bool images = true;         // chat.ui.images
    size_t cap = kMaxMarkupBytes;
    const KeyLabels* key_labels = nullptr;  // immutable reader-local snapshot, held for the build
    bool extensions = true;     // the extra styles' parser hooks are still live (fault -> off for this process)
};

struct Built {
    std::string markup;
    bool extensions = false;    // the markup actually uses an extension tag
    bool line_colour = false;   // the root component has a colour: rgb is the line's
    uint32_t rgb = 0;
};

// The markup for one line. False: no markup (empty text, over the cap): the caller keeps the game's line.
inline bool build(const RichLine& line, const Vocabulary& v, const BuildOptions& o, Built* out) {
    *out = Built{};
    if (line.nodes.empty()) return false;
    Built b;
    uint32_t root = 0;
    b.line_colour = colour_rgb(line.nodes[0].colour, &root);
    b.rgb = root;
    // effective colour and flags per node (pre-order: a parent comes before its children)
    struct Eff {
        bool has = false;
        uint32_t rgb = 0;
        uint8_t flags = 0;
    };
    std::vector<Eff> eff(line.nodes.size());
    struct Piece {
        std::string tag;
        std::string text;   // escaped
        bool image = false;
        bool extension = false;  // closed with </style> (the parser's generic close: no closing-tag hook needed)
    };
    std::vector<Piece> pieces;
    for (size_t i = 0; i < line.nodes.size(); ++i) {
        const Node& n = line.nodes[i];
        Eff e = i ? eff[n.parent] : Eff{};
        uint32_t rgb = 0;
        if (colour_rgb(n.colour, &rgb)) e.has = true, e.rgb = rgb;
        e.flags = static_cast<uint8_t>(e.flags | (n.flags & (kBold | kItalic)));
        eff[i] = e;
        if (n.kind == Kind::img) {
            const std::string_view name = o.images ? image_name(v, n.text) : std::string_view{};
            if (!name.empty()) pieces.push_back(Piece{std::string(name), {}, true});
            continue;
        }
        if (n.text.empty()) continue;
        std::string tag;
        bool extension = false;
        if (e.has && !(o.line_colour && b.line_colour && e.rgb == root)) {
            const int s = nearest(v, e.rgb, v.extensions && o.extensions);
            tag = s >= 0 ? v.styles[static_cast<size_t>(s)].tag : v.bold_tag;
            extension = s >= 0 && v.styles[static_cast<size_t>(s)].extension;
        } else if (e.flags & kBold) {
            tag = v.bold_tag;
        } else if (e.flags & kItalic) {
            tag = v.italic_tag;
        }
        std::string text;
        if (n.kind == Kind::key)
            escape_into(text, o.key_labels ? o.key_labels->label(n.text) : key_fallback(n.text));
        else
            escape_into(text, n.text);
        if (!pieces.empty() && !pieces.back().image && pieces.back().tag == tag) pieces.back().text += text;
        else pieces.push_back(Piece{std::move(tag), std::move(text), false, extension});
    }
    for (const Piece& p : pieces) {
        if (p.image) {
            b.markup += "<img ";
            b.markup += p.tag;
            b.markup += '>';
        } else if (p.tag.empty()) {
            b.markup += p.text;
        } else {
            b.extensions |= p.extension;
            b.markup += '<';
            b.markup += p.tag;
            b.markup += '>';
            b.markup += p.text;
            b.markup += "</";
            b.markup += p.extension ? std::string_view("style") : std::string_view(p.tag);
            b.markup += '>';
        }
        if (b.markup.size() > o.cap) return false;
    }
    if (b.markup.empty()) return false;
    *out = std::move(b);
    return true;
}

}  // namespace kui::chat_rich
