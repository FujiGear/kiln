// SPDX-License-Identifier: MIT
// Pure styled-text decode and pass construction: synthetic 88-byte UiCharacterStyle, no game or ImGui.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "../text_style.h"

namespace ts = kui::textstyle;
static int checks = 0, failed = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++failed; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }

// Reflected client 26430625 offsets. ActivePropertyFlags is +8, with size/tracking/variant at +1/+2/+3,
// uppercase/color/outline/dropShadow at +4/+5/+6/+7. The production loader resolves all paths, not these constants.
static ts::Layout layout() {
    ts::Layout l;
    const size_t offsets[] = {0x20, 0x24, 0x28, 0x2a, 0x2c, 0x34, 0x38, 0x40, 0x44, 0x48, 0x50,
                              9, 10, 11, 12, 13, 14, 15};
    static_assert(std::size(offsets) == ts::kFieldCount);
    std::copy(std::begin(offsets), std::end(offsets), l.offset.begin());
    return l;
}
template<class T> static void put(uint8_t* bytes, size_t at, T v) { std::memcpy(bytes + at, &v, sizeof v); }
static ts::Style fixture() {
    uint8_t bytes[88]{};
    std::memset(bytes + 8, 1, 8);
    put(bytes, 0x20, 24.0f); put(bytes, 0x24, 0.1f);
    bytes[0x28] = 1; bytes[0x29] = 1; bytes[0x2a] = 1; // italic deliberately has no effect
    put(bytes, 0x2c, 0xa9463236u); // ABGR -> 363246a9
    bytes[0x34] = 1; put(bytes, 0x38, 0x80402010u); put(bytes, 0x40, 12.0f);
    bytes[0x44] = 1; put(bytes, 0x48, 0x60302010u);
    put(bytes, 0x50, 2.0f); put(bytes, 0x54, -3.0f);
    ts::Style s = ts::decode(bytes, sizeof bytes, layout());
    CHECK(s.available && near(s.size_units, 24) && near(s.spacing, 0.1f));
    CHECK(s.bold && s.uppercase && s.outline && s.shadow);
    CHECK(s.fill == 0x363246a9u && s.outline_color == 0x10204080u && s.shadow_color == 0x10203060u);
    CHECK(near(s.shadow_x, 2) && near(s.shadow_y, -3));
    bytes[13] = 0; // inactive colour must not become the stored dark tint
    auto inactive = ts::decode(bytes, sizeof bytes, layout());
    CHECK(inactive.available && inactive.fill == 0xffffffffu);
    std::memset(bytes + 8, 0, 8);
    inactive = ts::decode(bytes, sizeof bytes, layout());
    CHECK(inactive.available && inactive.fill == 0xffffffffu && !inactive.outline && !inactive.shadow);
    CHECK(!inactive.bold && !inactive.uppercase && inactive.spacing == 0 && inactive.size_units == 0);
    CHECK(!ts::decode(bytes, 87, layout()).available);
    CHECK(!ts::decode(nullptr, sizeof bytes, layout()).available);
    auto bad = layout(); bad.offset[ts::kColor] = SIZE_MAX;
    CHECK(!ts::decode(bytes, sizeof bytes, bad).available);
    std::memset(bytes + 8, 1, 8);
    put(bytes, 0x20, std::numeric_limits<float>::quiet_NaN());
    CHECK(!ts::decode(bytes, sizeof bytes, layout()).available);
    return s;
}

// A deterministic font: each UTF-8 glyph has half an em advance; no dependence on the host's fonts.
static float measure(uint32_t, float pixels, const char*, size_t) { return pixels * 0.5f; }
static ts::Input input() { return {100, 200, 0, 1920, 1080, 17, KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_CENTER_Y}; }

int main() {
    const ts::Style s = fixture();
    CHECK(KILN_TEXT_STYLE_NONE == 0 && KILN_TEXT_STYLE_PLAYER_NAME == 1 && KILN_TEXT_STYLE_HINT == 8);
    const char* paths[] = {"hud.playerName", "map.playerName", "map.markerLabel", "map.locationName", "hud.bossName",
                           "menu.header1", "hud.celebrationMain", "menu.buttonHint"};
    for (uint32_t id = 1; id <= 8; ++id) {
        CHECK(std::strcmp(ts::kStylePaths[id], paths[id - 1]) == 0);
        auto style = s;
        ts::context_size(style, id, 18, 46);
        const float expected = id == 1 || id == 8 ? 18 : id == 6 ? 46 : 24;
        CHECK(near(style.size_units, expected));
        auto in = input();
        const auto p = ts::build(id, style, in, "aé中", measure);
        CHECK(!p.plain && p.text == "AÉ中" && p.face == KILN_UI_FONT_GAME_BOLD);
        CHECK(near(p.pixels, expected) && near(p.tracking, expected * 0.1f));
        CHECK(p.glyphs.size() == 3 && near(p.width, expected * 1.7f) && near(p.height, expected));
        CHECK(near(p.glyphs[1].x, expected * 0.6f) && near(p.glyphs[2].x, expected * 1.2f));
        CHECK(p.count == 10 && p.passes[0].kind == ts::PassKind::shadow && p.passes[9].kind == ts::PassKind::fill);
        const float x = in.x - p.width * 0.5f, y = in.y - p.height * 0.5f;
        CHECK(near(p.passes[9].x, x) && near(p.passes[9].y, y) && p.passes[9].color == s.fill);
        CHECK(near(p.passes[0].x, x + 2) && near(p.passes[0].y, y - 3) && p.passes[0].color == s.shadow_color);
        const int offsets[8][2] = {{-1,0}, {1,0}, {0,-1}, {0,1}, {-1,-1}, {1,-1}, {-1,1}, {1,1}};
        for (size_t i = 0; i < 8; ++i) {
            CHECK(p.passes[i + 1].kind == ts::PassKind::outline && p.passes[i + 1].color == s.outline_color);
            CHECK(near(p.passes[i + 1].x, x + offsets[i][0]) && near(p.passes[i + 1].y, y + offsets[i][1]));
        }
        in.width = 2560; in.height = 1440;
        in.flags |= KILN_RENDER_TEXT_SHADOW | KILN_RENDER_TEXT_OUTLINE;
        const auto large = ts::build(id, style, in, "aé中", measure);
        CHECK(near(large.pixels, expected * 4 / 3) && near(large.width, p.width * 4 / 3));
        CHECK(near(large.passes[0].x - large.passes[9].x, 2.0f * 4 / 3));
        CHECK(near(large.passes[0].y - large.passes[9].y, -4));
        CHECK(near(large.passes[1].x - large.passes[9].x, -1)); // outline stays one pixel at every resolution
        in.size_units = 30; in.width = 3440; in.height = 1080; in.flags = KILN_RENDER_TEXT_RIGHT | KILN_RENDER_TEXT_CENTER_X;
        const auto right = ts::build(id, style, in, "ab", measure);
        CHECK(near(right.pixels, 30) && near(right.width, 33)); // min scale, caller override, one inter-glyph gap
        CHECK(near(right.passes[9].x, 67) && near(right.passes[9].y, 200)); // RIGHT wins
    }
    CHECK(ts::uppercase("az àéñöøþÿß µ ×÷ Āλ中😀") == "AZ ÀÉÑÖØÞŸSS Μ ×÷ ĀΛ中😀");
    // the scripts of Kiln's languages and mods' captions in capitals (kiln.ui.chrome's title rows and toast kinds): Polish,
    // Czech and Turkish letters, Cyrillic, Greek (final sigma, accents); dotless i to I (the dotted capital needs the
    // language); a byte count that changes stays whole characters
    CHECK(ts::uppercase("Błąd Ostrzeżenie łódź ść") == "BŁĄD OSTRZEŻENIE ŁÓDŹ ŚĆ");
    CHECK(ts::uppercase("čřžš ůě ňť ğış ő ű") == "ČŘŽŠ ŮĚ ŇŤ ĞIŞ Ő Ű");
    CHECK(ts::uppercase("Ошибка Предупреждение ёжик їґ") == "ОШИБКА ПРЕДУПРЕЖДЕНИЕ ЁЖИК ЇҐ");
    CHECK(ts::uppercase("ελληνικός άέήίόύώ ϊϋ") == "ΕΛΛΗΝΙΚΌΣ ΆΈΉΊΌΎΏ ΪΫ");
    CHECK(ts::uppercase("ſ ĸ ŉ") == "S ĸ ŉ");  // no single capital: kept
    CHECK(ts::uppercase("ÀĀАΑ") == "ÀĀАΑ");      // capitals stay
    const std::string invalid("\xc3\x61\xff", 3);
    CHECK(ts::uppercase(invalid) == std::string("\xc3\x41\xff", 3));
    auto in = input();
    auto style = s; style.bold = false; style.uppercase = false; style.outline = false; style.shadow = false;
    auto p = ts::build(1, style, in, "ab", measure);
    CHECK(p.count == 1 && p.face == KILN_UI_FONT_GAME && p.text == "ab");
    in.flags |= KILN_RENDER_TEXT_SHADOW | KILN_RENDER_TEXT_OUTLINE;
    CHECK(ts::build(1, style, in, "ab", measure).count == 1); // flags cannot enable decorations
    in.size_units = -1;
    p = ts::build(1, style, in, "a\nbc", measure);
    CHECK(near(p.pixels, 24) && near(p.width, 26.4f) && near(p.height, 48));
    CHECK(p.glyphs.size() == 3 && near(p.glyphs[1].x, 0) && near(p.glyphs[1].y, 24));
    style.spacing = -0.1f;
    CHECK(near(ts::build(1, style, in, "ab", measure).width, 21.6f));
    CHECK(ts::build(1, style, in, "", measure).count == 0);
    style.shadow = true; p = ts::build(1, style, in, "a", measure);
    CHECK(p.count == 2 && p.passes[0].kind == ts::PassKind::shadow);
    style.shadow = false; style.outline = true; p = ts::build(1, style, in, "a", measure);
    CHECK(p.count == 9 && p.passes[0].kind == ts::PassKind::outline);
    for (uint32_t id : {0u, 9u, UINT32_MAX}) {
        in.size_units = 20; in.width = 2560; in.height = 1440;
        p = ts::build(id, s, in, "aé", measure);
        CHECK(p.plain && p.count == 1 && p.text == "aé" && near(p.pixels, 20));
        CHECK(near(p.passes[0].x, 100) && near(p.passes[0].y, 200) && p.passes[0].color == 0xffffffffu);
    }
    p = ts::build(1, ts::Style{}, input(), "aé", measure);
    CHECK(p.plain && p.text == "aé" && near(p.pixels, 17)); // unreadable bundle -> existing plain text, no alignment
    // The public tail is additive and guarded by size; all shipped offsets stay in place.
    CHECK(KILN_RENDER_VERSION >= 4 && offsetof(KilnRenderApi, outline_status) == 144);
    CHECK(offsetof(KilnRenderApi, text_styled) == 152 && sizeof(KilnRenderApi) >= 160);
    std::printf("text_style: %d passed, %d failed\n", checks - failed, failed);
    return failed ? 1 : 0;
}
