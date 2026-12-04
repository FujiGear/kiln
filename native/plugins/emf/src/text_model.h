// SPDX-License-Identifier: MIT
// EMF API v29 item_name / game_language on Kiln, the part without the game (host tests: tests/text_test.cpp).
//
// Kiln (kiln.content's item_name / text_language, since 0.2.0-dev.32.17) gives the game's raw texts and languages; what
// EMF makes of them is EMF's policy and lives here, after EMF's own core (src/core/game_text.cpp clean_game_text,
// language_code, language_needs_extra_font; src/core/item_text.cpp ItemNames::name; MIT):
//  - clean: tags <...> removed, <u+XXXX> turned into the character, spaces trimmed, at most 255 bytes cut between
//    characters; nothing for an empty result or bytes that are not UTF-8.
//  - EMF's screens (flags 0) show the English name where they cannot draw the name's script: on Kiln they are kiln.ui's
//    overlay, which draws a Chinese, Japanese, Korean or Cyrillic script once kiln.ui reports that language's glyphs
//    ready (look_info: the game's own font of that group), and never Thai through look_info. A name without such
//    characters is drawn as it is. Without a name in the language shown, EMF's rule by language applies (Japanese,
//    Korean, Thai and the two Chinese ask for English). Cyrillic is Kiln's addition: EMF's own fonts have it, the
//    overlay's base font does not.
//  - game_language's code is EMF's ("en_us", "es_419"): Kiln's key from the game's reflection with '_' for '-'.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace kemf::text {

constexpr size_t kMaxClean = 255;  // EMF: a name fits a line

// Valid UTF-8 (no overlong forms, no surrogates, at most U+10FFFF).
inline bool valid_utf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > s.size()) return false;
        uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1Fu) : len == 3 ? (c & 0x0Fu) : (c & 0x07u);
        for (size_t k = 1; k < len; ++k) {
            const auto d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3Fu);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += len;
    }
    return true;
}

inline void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// "u+00d7" (any case, 1 to 6 hex digits) -> the code point; 0 when it is not one.
inline uint32_t code_point_tag(std::string_view tag) {
    if (tag.size() < 3 || tag.size() > 8 || (tag[0] != 'u' && tag[0] != 'U') || tag[1] != '+') return 0;
    uint32_t cp = 0;
    for (size_t i = 2; i < tag.size(); ++i) {
        const char c = tag[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return 0;
        cp = cp * 16 + static_cast<uint32_t>(v);
    }
    return cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) ? 0 : cp;
}

// The longest prefix of s of at most max bytes that ends between characters.
inline size_t utf8_fit(std::string_view s, size_t max) {
    if (s.size() <= max) return s.size();
    size_t cut = max;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return cut;
}

// The game's text made fit for a line (EMF's clean_game_text).
inline std::optional<std::string> clean(std::string_view raw) {
    if (!valid_utf8(raw)) return std::nullopt;
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size();) {
        if (raw[i] == '<') {
            const size_t end = raw.find('>', i + 1);
            if (end == std::string_view::npos) {  // an unterminated '<' is text
                out.append(raw.substr(i));
                break;
            }
            if (const uint32_t cp = code_point_tag(raw.substr(i + 1, end - i - 1))) append_utf8(out, cp);
            i = end + 1;
            continue;
        }
        out += raw[i++];
    }
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t b = 0, e = out.size();
    while (b < e && space(out[b])) ++b;
    while (e > b && space(out[e - 1])) --e;
    out = out.substr(b, e - b);
    out.resize(utf8_fit(out, kMaxClean));
    if (out.empty()) return std::nullopt;
    return out;
}

// EMF's copy out: at most size-1 bytes (whole characters) and a NUL; the whole length.
inline uint32_t copy_out(const std::string& s, char* buf, uint32_t size) {
    if (buf && size) {
        const size_t n = utf8_fit(s, size - 1);
        std::memcpy(buf, s.data(), n);
        buf[n] = 0;
    }
    return static_cast<uint32_t>(s.size());
}

// A character of a script kiln.ui's overlay draws only with a language group's font (Chinese, Japanese, Korean,
// Cyrillic) or not through look_info at all (Thai): Unicode blocks, not game values.
inline bool extra_font_code_point(uint32_t cp) {
    return (cp >= 0x0400 && cp <= 0x052F) ||   // Cyrillic and its supplement
           (cp >= 0x0E00 && cp <= 0x0E7F) ||   // Thai
           (cp >= 0x1100 && cp <= 0x11FF) ||   // Hangul Jamo
           (cp >= 0x2E80 && cp <= 0x9FFF) ||   // CJK radicals, symbols, kana, Bopomofo, Hangul compatibility, CJK ideographs
           (cp >= 0xA960 && cp <= 0xA97F) ||   // Hangul Jamo extended A
           (cp >= 0xAC00 && cp <= 0xD7FF) ||   // Hangul syllables, Jamo extended B
           (cp >= 0xF900 && cp <= 0xFAFF) ||   // CJK compatibility ideographs
           (cp >= 0xFE30 && cp <= 0xFE4F) ||   // CJK compatibility forms
           (cp >= 0xFF00 && cp <= 0xFFEF) ||   // half- and full-width forms
           cp >= 0x20000;                      // CJK extensions
}

inline bool needs_extra_font(std::string_view utf8) {
    for (size_t i = 0; i < utf8.size();) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        if (i + len > utf8.size()) break;
        uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1Fu) : len == 3 ? (c & 0x0Fu) : (c & 0x07u);
        for (size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
        if (extra_font_code_point(cp)) return true;
        i += len;
    }
    return false;
}

// EMF's languages whose scripts its screens cannot draw without an extra font, by language key ("ja-jp").
inline bool language_needs_extra_font(std::string_view key) {
    return key == "ja-jp" || key == "ko-kr" || key == "th-th" || key == "zh-cn" || key == "zh-tw";
}

// Whether EMF's screens take the English name: `shown` the name in the language shown (cleaned), `key` that language,
// `glyphs_ready` kiln.ui reports its overlay has that language's glyphs.
inline bool screen_wants_english(const std::optional<std::string>& shown, std::string_view key, bool glyphs_ready) {
    if (glyphs_ready) return false;
    if (shown) return needs_extra_font(*shown);
    return language_needs_extra_font(key);
}

// Kiln's language key ("en-us", "es-419") as EMF's code ("en_us", "es_419").
inline std::string emf_code(std::string_view key) {
    std::string s(key);
    for (char& c : s)
        if (c == '-') c = '_';
    return s;
}

}  // namespace kemf::text
