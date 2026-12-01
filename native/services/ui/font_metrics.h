// SPDX-License-Identifier: MIT
// A font's line height in ems, read from its own tables: (hhea.ascender - hhea.descender) / head.unitsPerEm. Pure: no ImGui;
// tests/theme_test.cpp checks it.
//
// Why: Dear ImGui sizes a font by its pixel HEIGHT (stb_truetype's ScaleForPixelHeight: ascender minus descender = the
// size), while the game and CSS size text by the EM. Measured on the game's own hint bar at 1920x1080: "Close" in its 24-unit
// body text is 55 px of ink, which is Harmonique Display at 24 px per em (56.6), not at 24 px of height (47.1). Harmonique's
// ascender 980, descender -220, 1000 units per em: 1.2 ems tall, so text sized the ImGui way comes out 1/1.2 = 0.83 of the
// game's. kiln.ui.theme multiplies its em sizes by this factor before handing them to ImGui, and style.cpp merges the game's
// fallback faces (Noto Serif for Cyrillic: 1.362 ems tall; CJK, Thai) at the same em as the face they extend: the game's
// glyph sets all have scale 1.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kui::fontmetrics {

inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }

// (ascender - descender) / unitsPerEm of an sfnt (TrueType or CFF OpenType; a collection's first font); 0 when the data is
// not a font, a table is missing or the values are nonsense.
inline float em_height(const uint8_t* data, size_t n) {
    if (!data || n < 12) return 0;
    size_t base = 0;
    if (std::memcmp(data, "ttcf", 4) == 0) {  // a collection: its first font
        if (n < 16) return 0;
        base = be32(data + 12);
        if (base + 12 > n) return 0;
    }
    const uint32_t tag = be32(data + base);
    if (tag != 0x00010000u && tag != 0x4f54544fu /* OTTO */ && tag != 0x74727565u /* true */) return 0;
    const uint16_t tables = be16(data + base + 4);
    int upm = 0, asc = 0, desc = 0;
    bool head = false, hhea = false;
    for (uint32_t i = 0; i < tables; ++i) {
        const size_t rec = base + 12 + size_t(i) * 16;
        if (rec + 16 > n) return 0;
        const uint32_t off = be32(data + rec + 8), len = be32(data + rec + 12);
        if (off > n || len > n - off) continue;
        if (std::memcmp(data + rec, "head", 4) == 0 && len >= 20) {
            upm = be16(data + off + 18);
            head = true;
        } else if (std::memcmp(data + rec, "hhea", 4) == 0 && len >= 8) {
            asc = static_cast<int16_t>(be16(data + off + 4));
            desc = static_cast<int16_t>(be16(data + off + 6));
            hhea = true;
        }
    }
    if (!head || !hhea || upm < 16 || upm > 16384 || asc - desc <= 0) return 0;
    const float h = static_cast<float>(asc - desc) / static_cast<float>(upm);
    return h > 0.5f && h < 4.0f ? h : 0;
}

}  // namespace kui::fontmetrics

#ifdef IMGUI_VERSION  // with Dear ImGui (include imgui.h first)
namespace kui {
// The height in ems of an ImGui font's first source, 1 when unknown. Render thread (a small cache per font data, keyed by
// its address and size: a mod's font freed and another loaded at the same address is another entry unless the sizes match).
inline float font_em(const ImFont* font) {
    if (!font || font->Sources.Size == 0 || !font->Sources[0]) return 1.0f;
    struct Seen {
        const void* data;
        int bytes;
        float em;
    };
    static thread_local Seen cache[32] = {};
    static thread_local unsigned next = 0;
    const ImFontConfig* src = font->Sources[0];
    if (!src->FontData || src->FontDataSize <= 0) return 1.0f;
    for (const Seen& s : cache)
        if (s.data == src->FontData && s.bytes == src->FontDataSize) return s.em;
    const float em = fontmetrics::em_height(static_cast<const uint8_t*>(src->FontData), static_cast<size_t>(src->FontDataSize));
    cache[next++ % 32] = {src->FontData, src->FontDataSize, em > 0 ? em : 1.0f};
    return em > 0 ? em : 1.0f;
}
}  // namespace kui
#endif
