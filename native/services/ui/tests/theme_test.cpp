// SPDX-License-Identifier: MIT
// kiln.ui.theme's pure rules, no ImGui and no game: the design tokens (defaults, the player's text scale and reduced
// motion, a mod's override and its refusals), the easing curve, the one UI scale (the game's canvas, the display rule,
// staleness, implausible reads), the nine-slice maths (corners, stretching, the one-texel centre, shrinking edges, flips,
// source rectangles), the art and sound tables, and the sounds' cooldowns.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include <fstream>
#include <vector>

#include "../font_metrics.h"
#include "../game_art.h"
#include "../nine_slice.h"
#include "../theme_tokens.h"
#include "../ui_scale.h"

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_fail;                                                   \
        }                                                               \
    } while (0)

static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

namespace theme = kui::theme;
namespace nine = kui::nine;
namespace uiscale = kui::uiscale;
namespace art = kui::art;

static void tokens() {
    const KilnUiTokens t = theme::defaults();
    CHECK(t.size == sizeof(KilnUiTokens));
    // the design's anchors (DESIGN.md "Tokens", style.css :root)
    CHECK(t.colors[KILN_UI_TOKEN_INK] == 0xfffbecffu);
    CHECK(t.colors[KILN_UI_TOKEN_SUB] == 0xc0cdd5ffu);
    CHECK(t.colors[KILN_UI_TOKEN_PANEL] == 0x313146ffu);
    CHECK(t.colors[KILN_UI_TOKEN_GOLD] == 0xf5c558ffu);
    CHECK(t.colors[KILN_UI_TOKEN_EMBER] == 0xed854affu);
    CHECK(t.colors[KILN_UI_TOKEN_FOCUS_FILL] == 0xd6d5c6ffu && t.colors[KILN_UI_TOKEN_FOCUS_INK] == 0x222635ffu);
    // reading surfaces are opaque (the owner: "solid panels")
    for (int c : {KILN_UI_TOKEN_PANEL, KILN_UI_TOKEN_LIST_TOP, KILN_UI_TOKEN_LIST_BOTTOM, KILN_UI_TOKEN_FIELD, KILN_UI_TOKEN_BAR,
                  KILN_UI_TOKEN_TOOLTIP, KILN_UI_TOKEN_TOAST})
        CHECK((t.colors[c] & 0xff) == 0xff);
    // every colour has a name, distinct
    std::set<std::string> names;
    for (int i = 0; i < KILN_UI_TOKEN_COLOR_COUNT; ++i) names.insert(theme::kColorNames[i]);
    CHECK(static_cast<int>(names.size()) == KILN_UI_TOKEN_COLOR_COUNT);
    // the type scale: 46 bold caps tracked 0.035, body 24 regular, captions 16 bold caps 0.095, the placeholder italic
    const KilnUiTypeToken& title = t.type[theme::type_index(KILN_TEXT_STYLE_UI_SCREEN_TITLE)];
    CHECK(title.size == 46 && title.face == KILN_UI_FACE_BOLD && title.uppercase && near(title.tracking, 0.035f));
    const KilnUiTypeToken& body = t.type[theme::type_index(KILN_TEXT_STYLE_UI_BODY)];
    CHECK(body.size == 24 && body.face == KILN_UI_FACE_REGULAR && !body.uppercase && body.color == KILN_UI_TOKEN_INK);
    const KilnUiTypeToken& cap = t.type[theme::type_index(KILN_TEXT_STYLE_UI_CAPTION)];
    CHECK(cap.size == 16 && cap.uppercase && near(cap.tracking, 0.095f));
    CHECK(t.type[theme::type_index(KILN_TEXT_STYLE_UI_PLACEHOLDER)].face == KILN_UI_FACE_ITALIC);
    for (int i = 0; i < theme::kTypeCount; ++i) {
        CHECK(t.type[i].size >= 13 && t.type[i].size <= 46);  // the design's range: 13 to 46 units
        CHECK(t.type[i].color < KILN_UI_TOKEN_COLOR_COUNT && t.type[i].face <= KILN_UI_FACE_BOLD_ITALIC);
    }
    CHECK(theme::is_ui_style(KILN_TEXT_STYLE_UI_FIRST) && theme::is_ui_style(KILN_TEXT_STYLE_UI_LAST));
    CHECK(!theme::is_ui_style(KILN_TEXT_STYLE_HINT) && !theme::is_ui_style(KILN_TEXT_STYLE_UI_LAST + 1));
    // metrics and motion
    CHECK(t.metrics[KILN_UI_METRIC_SPACE_1] == 4 && t.metrics[KILN_UI_METRIC_SPACE_6] == 32);
    CHECK(t.metrics[KILN_UI_METRIC_SIDEBAR_WIDTH] == 254 && t.metrics[KILN_UI_METRIC_LIBRARY_ROW] == 82);
    CHECK(t.metrics[KILN_UI_METRIC_SCROLL_MIN_THUMB] == 36 && t.metrics[KILN_UI_METRIC_CORNER_RADIUS] == 0);
    CHECK(t.motion[KILN_UI_MOTION_OPEN_MS] == 220 && t.motion[KILN_UI_MOTION_CLOSE_MS] == 150);
    CHECK(t.motion[KILN_UI_MOTION_SECTION_MS] == 140 && t.motion[KILN_UI_MOTION_HOVER_SOUND_MS] == 1000);
    CHECK(t.text_scale == 1.0f && t.flags == 0);

    // the player's text scale snaps to the steps; reduced motion zeroes animation but keeps the hover sound's cooldown
    CHECK(theme::snap_text_scale(1.13f) == 1.2f && theme::snap_text_scale(0.1f) == 0.8f && theme::snap_text_scale(9) == 1.4f);
    CHECK(theme::snap_text_scale(NAN) == 1.0f);
    theme::Player p;
    p.text_scale = 1.4f;
    p.reduced_motion = true;
    p.sounds = false;
    const KilnUiTokens r = theme::defaults(p, 7);
    CHECK(r.revision == 7 && r.text_scale == 1.4f);
    CHECK((r.flags & KILN_UI_TOKENS_REDUCED_MOTION) && (r.flags & KILN_UI_TOKENS_SOUNDS_OFF));
    CHECK(r.motion[KILN_UI_MOTION_OPEN_MS] == 0 && r.motion[KILN_UI_MOTION_OPEN_TRAVEL] == 0);
    CHECK(r.motion[KILN_UI_MOTION_HOVER_SOUND_MS] == 1000);
    CHECK(near(theme::type_pixels(r, KILN_TEXT_STYLE_UI_BODY, 0, 2.0f), 24 * 1.4f * 2));
    CHECK(theme::type_pixels(r, KILN_TEXT_STYLE_HINT, 0, 2.0f) == 0);

    // a mod's override: only the masked entries, the rest stays; bad numbers keep the base's
    KilnUiTokenOverride o{};
    o.size = sizeof o;
    o.color_mask = (1ull << KILN_UI_TOKEN_PANEL) | (1ull << KILN_UI_TOKEN_GOLD);
    o.colors[KILN_UI_TOKEN_PANEL] = 0x102030ffu;
    o.colors[KILN_UI_TOKEN_GOLD] = 0x00ff00ffu;
    o.colors[KILN_UI_TOKEN_INK] = 0x000000ffu;  // not in the mask: ignored
    o.type_mask = 1u << theme::type_index(KILN_TEXT_STYLE_UI_BODY);
    o.type[theme::type_index(KILN_TEXT_STYLE_UI_BODY)] = {NAN, 5.0f, -1.0f, 9, 3, 200, 7};
    o.metric_mask = (1u << KILN_UI_METRIC_PANEL_PADDING) | (1u << KILN_UI_METRIC_GUTTER);
    o.metrics[KILN_UI_METRIC_PANEL_PADDING] = 12;
    o.metrics[KILN_UI_METRIC_GUTTER] = -5;  // refused
    o.motion_mask = 1u << KILN_UI_MOTION_OPEN_MS;
    o.motion[KILN_UI_MOTION_OPEN_MS] = 500;
    const KilnUiTokens m = theme::apply(t, o);
    CHECK(m.colors[KILN_UI_TOKEN_PANEL] == 0x102030ffu && m.colors[KILN_UI_TOKEN_GOLD] == 0x00ff00ffu);
    CHECK(m.colors[KILN_UI_TOKEN_INK] == t.colors[KILN_UI_TOKEN_INK]);
    const KilnUiTypeToken& mb = m.type[theme::type_index(KILN_TEXT_STYLE_UI_BODY)];
    CHECK(mb.size == 24 && near(mb.tracking, 1.0f) && near(mb.line_height, body.line_height));
    CHECK(mb.face == body.face && mb.uppercase == 1 && mb.color == body.color && mb.reserved == 0);
    CHECK(m.metrics[KILN_UI_METRIC_PANEL_PADDING] == 12 && m.metrics[KILN_UI_METRIC_GUTTER] == 22);
    CHECK(m.motion[KILN_UI_MOTION_OPEN_MS] == 500 && (m.flags & KILN_UI_TOKENS_OVERRIDDEN));
    // an override cannot bring animation back for a player who turned it off
    const KilnUiTokens mr = theme::apply(r, o);
    CHECK(mr.motion[KILN_UI_MOTION_OPEN_MS] == 0 && (mr.flags & KILN_UI_TOKENS_REDUCED_MOTION));
    // overrides stack
    KilnUiTokenOverride o2{};
    o2.size = sizeof o2;
    o2.color_mask = 1ull << KILN_UI_TOKEN_INK;
    o2.colors[KILN_UI_TOKEN_INK] = 0x123456ffu;
    const KilnUiTokens m2 = theme::apply(m, o2);
    CHECK(m2.colors[KILN_UI_TOKEN_INK] == 0x123456ffu && m2.colors[KILN_UI_TOKEN_PANEL] == 0x102030ffu);

    // the look palette a token look gives look_info
    uint32_t roles[16];
    theme::roles(t, roles);
    CHECK(roles[KILN_UI_ROLE_TEXT] == t.colors[KILN_UI_TOKEN_INK] && roles[KILN_UI_ROLE_ACCENT] == t.colors[KILN_UI_TOKEN_GOLD]);
    CHECK(roles[KILN_UI_ROLE_WINDOW_BG] == t.colors[KILN_UI_TOKEN_PANEL] && roles[KILN_UI_ROLE_OK] == t.colors[KILN_UI_TOKEN_OK]);
}

static void easing() {
    const KilnUiTokens t = theme::defaults();
    const float* std_e = t.easing[KILN_UI_EASE_STANDARD];
    CHECK(theme::bezier(std_e, 0) == 0 && theme::bezier(std_e, 1) == 1);
    CHECK(theme::bezier(std_e, -1) == 0 && theme::bezier(std_e, 2) == 1);
    // monotonic, and the standard curve front-loaded (fast out: past 85 % at half time)
    float prev = 0;
    bool mono = true;
    for (int i = 1; i <= 100; ++i) {
        const float v = theme::bezier(std_e, i / 100.0f);
        mono = mono && v >= prev - 1e-5f;
        prev = v;
    }
    CHECK(mono);
    CHECK(theme::bezier(std_e, 0.5f) > 0.85f);
    // linear is the identity; ease-in starts slow
    for (float x : {0.1f, 0.33f, 0.5f, 0.9f}) CHECK(near(theme::bezier(t.easing[KILN_UI_EASE_LINEAR], x), x, 1e-3f));
    CHECK(theme::bezier(t.easing[KILN_UI_EASE_CLOSE], 0.3f) < 0.15f);
    // CSS's ease at 0.5 is about 0.8024
    CHECK(near(theme::bezier(t.easing[KILN_UI_EASE_PRESS], 0.5f), 0.8024f, 2e-3f));
    // progress: done at once without a duration (reduced motion)
    CHECK(theme::progress(t, KILN_UI_EASE_STANDARD, 50, 0) == 1);
    CHECK(theme::progress(t, KILN_UI_EASE_LINEAR, 110, 220) == 0.5f || near(theme::progress(t, KILN_UI_EASE_LINEAR, 110, 220), 0.5f));
    CHECK(theme::progress(t, KILN_UI_EASE_STANDARD, 400, 220) == 1);
}

static void scale() {
    // the design's plates: 1 at 1080p, 4/3 at 3440x1440, 2 at 4K (pixels per unit at default player scale)
    CHECK(near(uiscale::display_ppu(1920, 1080), 1));
    CHECK(near(uiscale::display_ppu(3440, 1440), 1440.0f / 1080.0f));
    CHECK(near(uiscale::display_ppu(3840, 2160), 2));
    const uiscale::Metrics uw = uiscale::display_metrics(3440, 1440);
    CHECK(near(uw.canvas_w, 2580) && near(uw.canvas_h, 1080));  // "visible canvas 2580 x 1080"
    const uiscale::Metrics tall = uiscale::display_metrics(1920, 1200);
    CHECK(near(tall.canvas_w, 1920) && near(tall.canvas_h, 1200));
    CHECK(uiscale::plausible(uw) && uiscale::plausible(uiscale::display_metrics(3840, 2160)));
    // the game's UI-scale setting: a canvas 1.25 times larger, units smaller
    const uiscale::Metrics s125 = uiscale::display_metrics(2560, 1440, 1.25f);
    CHECK(uiscale::plausible(s125) && near(s125.ppu, (1440.0f / 1080.0f) / 1.25f));

    // from the game: used while fresh and plausible; times the player's size; the text step travels with it
    KilnUiScale s = uiscale::compute(true, s125, 10, 77, 2560, 1440, 1.5f, 1.2f);
    CHECK(s.size == sizeof s && s.source == KILN_UI_SCALE_GAME && s.ui_frame == 77);
    CHECK(near(s.pixels_per_unit, s125.ppu) && near(s.scale, s125.ppu * 1.5f) && near(s.game_scale, 1 / 1.25f));
    CHECK(s.player_scale == 1.5f && s.text_scale == 1.2f && near(s.canvas_width, 1920 * 1.25f));
    // stale (no UI frame for over a second: a loading screen): the display rule
    s = uiscale::compute(true, s125, uiscale::kFreshMs + 1, 77, 2560, 1440, 1, 1);
    CHECK(s.source == KILN_UI_SCALE_DISPLAY && near(s.scale, 1440.0f / 1080.0f) && s.ui_frame == 0 && near(s.game_scale, 1));
    // an implausible read (canvas x ppu is not the viewport): the display rule
    uiscale::Metrics bad = s125;
    bad.ppu *= 3;
    CHECK(!uiscale::plausible(bad));
    s = uiscale::compute(true, bad, 0, 5, 1920, 1080, 1, 1);
    CHECK(s.source == KILN_UI_SCALE_DISPLAY && near(s.scale, 1));
    uiscale::Metrics nan = s125;
    nan.ppu = NAN;
    CHECK(!uiscale::plausible(nan));
    // nothing known at all (no overlay size yet): the design's own canvas, never 0
    s = uiscale::compute(false, {}, 0, 0, 0, 0, 1, 1);
    CHECK(near(s.scale, 1) && near(s.canvas_width, 1920));
    // the player's size is clamped like kiln.json ui.scale (0.5..2); a bad text step is 1
    s = uiscale::compute(false, {}, 0, 0, 3840, 2160, 9, NAN);
    CHECK(near(s.scale, 4) && s.player_scale == 2 && s.text_scale == 1);
}

static bool quad_eq(const nine::Quad& q, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1) {
    return near(q.x0, x0) && near(q.y0, y0) && near(q.x1, x1) && near(q.y1, y1) && near(q.u0, u0, 1e-5f) && near(q.v0, v0, 1e-5f) &&
           near(q.u1, u1, 1e-5f) && near(q.v1, v1, 1e-5f);
}

static void nine_slice() {
    // a 512x512 frame with 25 % borders drawn 35 pixels thick over 400x300 (the detail frame)
    nine::Input in;
    in.x0 = 100, in.y0 = 50, in.x1 = 500, in.y1 = 350;
    in.tw = 512, in.th = 512;
    for (float& b : in.border) b = 0.25f;
    for (float& e : in.edge) e = 35;
    nine::Result r = nine::slice(in);
    CHECK(r.count == 9);
    CHECK(quad_eq(r.quads[0], 100, 50, 135, 85, 0, 0, 0.25f, 0.25f));        // top left corner: shape kept
    CHECK(quad_eq(r.quads[1], 135, 50, 465, 85, 0.25f, 0, 0.75f, 0.25f));    // top edge stretches along
    CHECK(quad_eq(r.quads[4], 135, 85, 465, 315, 0.25f, 0.25f, 0.75f, 0.75f));  // centre both ways
    CHECK(quad_eq(r.quads[8], 465, 315, 500, 350, 0.75f, 0.75f, 1, 1));      // bottom right
    // the pieces tile the rectangle exactly
    float area = 0;
    for (size_t i = 0; i < r.count; ++i) area += (r.quads[i].x1 - r.quads[i].x0) * (r.quads[i].y1 - r.quads[i].y0);
    CHECK(near(area, 400 * 300, 0.5f));
    // a frame over something else: no centre
    in.center = false;
    r = nine::slice(in);
    CHECK(r.count == 8);
    in.center = true;

    // edges from the source's pixels times scale (no edge given): 128 px corners at scale 0.25 = 32 px
    nine::Input s = in;
    for (float& e : s.edge) e = 0;
    s.scale = 0.25f;
    r = nine::slice(s);
    CHECK(r.count == 9 && near(r.quads[0].x1 - r.quads[0].x0, 32) && near(r.quads[0].y1 - r.quads[0].y0, 32));

    // the game's button: 25 % caps, 50 % top and bottom (no source centre): the middle row samples one texel row at the
    // cut, inset half a texel each way, and the drawn rectangle is covered without gaps
    nine::Input b;
    b.x0 = 0, b.y0 = 0, b.x1 = 200, b.y1 = 49;
    b.tw = 272, b.th = 96;
    b.border[0] = 0.25f, b.border[1] = 0.5f, b.border[2] = 0.25f, b.border[3] = 0.5f;
    b.edge[0] = 25, b.edge[1] = 20, b.edge[2] = 25, b.edge[3] = 20;
    r = nine::slice(b);
    CHECK(r.count == 9);
    const nine::Quad& mid = r.quads[4];
    CHECK(near(mid.v1 - mid.v0, 1.0f / 96, 1e-5f) && near((mid.v0 + mid.v1) * 0.5f, 0.5f, 1e-5f));
    CHECK(near(mid.y0, 20) && near(mid.y1, 29));
    CHECK(near(r.quads[0].v1, mid.v0, 1e-5f) && near(r.quads[6].v0, mid.v1, 1e-5f));  // the caps end where the strip starts
    // a rectangle smaller than the edges: they shrink together, proportions kept, nothing negative
    b.x1 = 30;
    b.y1 = 20;
    r = nine::slice(b);
    bool ok = r.count > 0;
    for (size_t i = 0; i < r.count; ++i) ok = ok && r.quads[i].x1 > r.quads[i].x0 && r.quads[i].y1 > r.quads[i].y0;
    CHECK(ok && near(r.quads[0].x1 - r.quads[0].x0, 15) && near(r.quads[0].y1 - r.quads[0].y0, 10));
    // borders over 100 % together are scaled to fit
    nine::Input over = in;
    over.border[0] = 0.8f, over.border[2] = 0.8f;
    r = nine::slice(over);
    CHECK(r.count >= 6 && r.quads[0].u1 <= 0.5f + 1e-3f);

    // no border: one stretched piece (a tinted mask, a gradient), flips swap the coordinates
    nine::Input one;
    one.x0 = 10, one.y0 = 10, one.x1 = 74, one.y1 = 26;
    one.tw = 256, one.th = 16;
    one.flip_x = true;
    r = nine::slice(one);
    CHECK(r.count == 1 && quad_eq(r.quads[0], 10, 10, 74, 26, 1, 0, 0, 1));
    // a source rectangle (one cell of a sheet)
    one.flip_x = false;
    one.su0 = 0.5f, one.su1 = 0.75f;
    r = nine::slice(one);
    CHECK(r.count == 1 && near(r.quads[0].u0, 0.5f) && near(r.quads[0].u1, 0.75f));
    // a flipped nine-slice samples each piece mirrored: the left piece shows the right border's art
    nine::Input f = in;
    f.border[0] = 0.1f, f.border[2] = 0.3f;
    f.edge[0] = 10, f.edge[2] = 30;
    f.flip_x = true;
    r = nine::slice(f);
    CHECK(r.count == 9 && near(r.quads[0].x1 - r.quads[0].x0, 30) && near(r.quads[0].u0, 1) && near(r.quads[0].u1, 0.7f));
    CHECK(near(r.quads[2].x1 - r.quads[2].x0, 10) && near(r.quads[2].u0, 0.1f) && near(r.quads[2].u1, 0));
    // refusals: empty or inverted rectangles, no texture, NaN
    nine::Input z = in;
    z.x1 = z.x0;
    CHECK(nine::slice(z).count == 0);
    z = in;
    z.tw = 0;
    CHECK(nine::slice(z).count == 0);
    z = in;
    z.y0 = NAN;
    CHECK(nine::slice(z).count == 0);
    z = in;
    z.su0 = 0.6f, z.su1 = 0.4f;
    CHECK(nine::slice(z).count == 0);
}

static void tables() {
    std::set<std::string> paths;
    for (const char* p : art::kArtPaths) {
        CHECK(p && art::valid_path(p));
        paths.insert(p);
    }
    CHECK(static_cast<int>(paths.size()) == KILN_UI_ART_COUNT);
    std::set<std::string> sounds;
    for (const char* p : art::kSoundPaths) {
        CHECK(p && art::valid_path(p) && std::strncmp(p, "sounds.", 7) == 0);
        sounds.insert(p);
    }
    CHECK(static_cast<int>(sounds.size()) == KILN_UI_SOUND_COUNT);
    CHECK(std::string(art::kArtPaths[KILN_UI_ART_FRAME_FULL]) == "menu.fancyBox.frameFull");
    CHECK(std::string(art::kSoundPaths[KILN_UI_SOUND_HOVER]) == "sounds.menu.mouseHover");
    // the pad glyphs: every button of every family is a path, distinct per family and button
    std::set<std::string> pads;
    for (uint32_t f = KILN_UI_PAD_XBOX; f <= KILN_UI_PAD_FAMILY_COUNT; ++f)
        for (uint32_t b = 0; b < KILN_UI_PAD_BUTTON_COUNT; ++b) {
            const std::string p(art::pad_path(f, b));
            CHECK(art::valid_path(p));
            pads.insert(p);
        }
    CHECK(pads.size() == size_t(KILN_UI_PAD_FAMILY_COUNT) * size_t(KILN_UI_PAD_BUTTON_COUNT));
    CHECK(art::pad_path(KILN_UI_PAD_PLAYSTATION, KILN_UI_PAD_SHOULDER_LEFT) == "inputAssets.gamepadButtons.playstation.shoulderLeftUpper");
    CHECK(art::pad_path(KILN_UI_PAD_SWITCH, KILN_UI_PAD_TRIGGER_RIGHT) == "inputAssets.gamepadButtons.nintendoSwitch.shoulderRightLower");
    CHECK(art::pad_path(KILN_UI_PAD_XBOX, KILN_UI_PAD_RIGHT_STICK_VERTICAL) == "inputAssets.gamepadButtons.xbox.rightStickDirectionalVertical");
    CHECK(art::pad_path(KILN_UI_PAD_FAMILY_COUNT + 1, 0).empty() && art::pad_path(KILN_UI_PAD_XBOX, KILN_UI_PAD_BUTTON_COUNT).empty());
    CHECK(art::pad_path(KILN_UI_PAD_CURRENT, 0).empty());  // CURRENT is resolved by pad_glyph, not a path
    // the same family numbers as kiln.ui.widgets' glyph setting (KILN_UI_PAD_GLYPHS_XBOX 1, PLAYSTATION 2, SWITCH 3)
    CHECK(KILN_UI_PAD_XBOX == 1 && KILN_UI_PAD_PLAYSTATION == 2 && KILN_UI_PAD_SWITCH == 3 && KILN_UI_PAD_CURRENT == 0);
    // the same string each time: the paths are made once
    CHECK(art::pad_path(KILN_UI_PAD_XBOX, 0).data() == art::pad_path(KILN_UI_PAD_XBOX, 0).data());
    // paths a caller may give
    CHECK(art::valid_path("inputAssets.gamepadButtons.xbox.faceBottom"));
    CHECK(!art::valid_path("") && !art::valid_path(".menu") && !art::valid_path("menu.") && !art::valid_path("menu..x"));
    CHECK(!art::valid_path("menu/x") && !art::valid_path("menu x") && !art::valid_path(std::string(256, 'a')));
    // variants: "#grey" desaturates a copy (the secondary stone); an unknown variant is refused
    std::string_view field;
    CHECK(art::valid_path("menu.button.standaloneSmall.background#grey") && !art::valid_path("menu.button#sepia"));
    CHECK(art::variant_of("menu.button.x#grey", &field) == art::Variant::grey && field == "menu.button.x");
    CHECK(art::variant_of("menu.button.x", &field) == art::Variant::none && field == "menu.button.x");
    uint8_t px[8] = {200, 100, 50, 255, 10, 10, 10, 128};
    art::apply_variant(art::Variant::grey, px, 2);
    const float y = 0.2126f * 200 + 0.7152f * 100 + 0.0722f * 50;
    CHECK(std::abs(px[0] - (y + 0.12f * (200 - y))) <= 1 && std::abs(px[2] - (y + 0.12f * (50 - y))) <= 1 && px[3] == 255);
    CHECK(px[4] == 10 && px[5] == 10 && px[7] == 128);  // grey stays grey, alpha untouched
    // what a field holds
    uint8_t g[16] = {};
    CHECK(art::empty_guid(g));
    // GUID text in .NET's byte order: 1c8fd71b-6265-45cc-974e-1eb823b71b52 (menu.fancyBox.frameFull's, for logs)
    const uint8_t frame[16] = {0x1b, 0xd7, 0x8f, 0x1c, 0x65, 0x62, 0xcc, 0x45, 0x97, 0x4e, 0x1e, 0xb8, 0x23, 0xb7, 0x1b, 0x52};
    CHECK(!art::empty_guid(frame) && art::guid_text(frame) == "1c8fd71b-6265-45cc-974e-1eb823b71b52");
    const float good[4] = {0.25f, 0.5f, 0.25f, 0.5f}, wide[4] = {0.6f, 0, 0.6f, 0}, neg[4] = {-0.1f, 0, 0, 0};
    const float nanb[4] = {NAN, 0, 0, 0};
    CHECK(art::sane_border(good) && !art::sane_border(wide) && !art::sane_border(neg) && !art::sane_border(nanb));
}

static void sounds() {
    art::Limiter l;
    // hover: the game's 1 s cooldown
    CHECK(l.play(KILN_UI_SOUND_HOVER, 1000, 1000));
    CHECK(!l.play(KILN_UI_SOUND_HOVER, 1500, 1000));
    CHECK(l.play(KILN_UI_SOUND_HOVER, 2000, 1000));
    // focus moves with a held stick or d-pad and slider steps of a drag: one per 100 ms (ImGui repeats a held key 20 times
    // a second and a drag changes the value every frame; their clips are 0.43 to 0.55 s long, so 16 a second stacked
    // seven deep)
    CHECK(l.play(KILN_UI_SOUND_FOCUS, 0, 1000));
    CHECK(!l.play(KILN_UI_SOUND_FOCUS, 30, 1000));
    CHECK(!l.play(KILN_UI_SOUND_FOCUS, 60, 1000));
    CHECK(l.play(KILN_UI_SOUND_FOCUS, 100, 1000));
    CHECK(l.play(KILN_UI_SOUND_SLIDER, 0, 1000) && !l.play(KILN_UI_SOUND_SLIDER, 16, 1000) && !l.play(KILN_UI_SOUND_SLIDER, 83, 1000));
    CHECK(l.play(KILN_UI_SOUND_SLIDER, 100, 1000));
    {  // a slider dragged for one second at 60 frames a second, its value changing every frame: ten steps heard
        art::Limiter d;
        int heard = 0;
        for (uint64_t f = 0; f < 60; ++f) heard += d.play(KILN_UI_SOUND_SLIDER, 5000 + f * 1000 / 60, 1000) ? 1 : 0;
        CHECK(heard == 10);
    }
    // typing with the pad letter board: one per 60 ms
    CHECK(l.play(KILN_UI_SOUND_TEXT_ENTER, 0, 1000) && !l.play(KILN_UI_SOUND_TEXT_ENTER, 30, 1000));
    CHECK(l.play(KILN_UI_SOUND_TEXT_ENTER, 60, 1000));
    // a confirmation or a tab change is never held back; each sound has its own clock
    CHECK(l.play(KILN_UI_SOUND_CONFIRM, 60, 1000) && l.play(KILN_UI_SOUND_CONFIRM, 61, 1000));
    CHECK(l.play(KILN_UI_SOUND_TAB, 61, 1000) && l.play(KILN_UI_SOUND_TAB, 62, 1000));
    CHECK(!l.play(KILN_UI_SOUND_COUNT, 0, 1000));
    // a hover cooldown of 0 (a mod's token) lets every hover through
    art::Limiter z;
    CHECK(z.play(KILN_UI_SOUND_HOVER, 5, 0) && z.play(KILN_UI_SOUND_HOVER, 6, 0));
}

// A minimal sfnt: a table directory with head (unitsPerEm) and hhea (ascender, descender).
static std::vector<uint8_t> sfnt(uint32_t tag, int upm, int asc, int desc) {
    std::vector<uint8_t> b(12 + 2 * 16 + 54 + 36, 0);
    auto be32 = [&](size_t at, uint32_t v) { b[at] = v >> 24, b[at + 1] = v >> 16, b[at + 2] = v >> 8, b[at + 3] = v; };
    auto be16 = [&](size_t at, int v) { b[at] = static_cast<uint8_t>(v >> 8), b[at + 1] = static_cast<uint8_t>(v); };
    be32(0, tag);
    be16(4, 2);
    std::memcpy(&b[12], "head", 4), be32(12 + 8, 44), be32(12 + 12, 54);
    std::memcpy(&b[28], "hhea", 4), be32(28 + 8, 98), be32(28 + 12, 36);
    be16(44 + 18, upm);
    be16(98 + 4, asc), be16(98 + 6, desc);
    return b;
}

static void font_metrics() {
    namespace fm = kui::fontmetrics;
    // Harmonique Display's own numbers (docs/re/game-ui.md): 1000 units per em, ascender 980, descender -220 -> 1.2 ems
    auto h = sfnt(0x4f54544fu, 1000, 980, -220);
    CHECK(near(fm::em_height(h.data(), h.size()), 1.2f));
    // Noto Serif: 1000, 1069, -293 -> 1.362; a TrueType tag; a collection's first font
    auto n = sfnt(0x00010000u, 1000, 1069, -293);
    CHECK(near(fm::em_height(n.data(), n.size()), 1.362f));
    std::vector<uint8_t> ttc(16, 0);
    std::memcpy(ttc.data(), "ttcf", 4);
    ttc[15] = 16;  // the first font at 16
    ttc.insert(ttc.end(), n.begin(), n.end());
    // the table offsets are from the file's start: shift them by 16
    for (int i = 0; i < 2; ++i) {
        uint8_t* o = &ttc[16 + 12 + i * 16 + 8];
        const uint32_t v = fm::be32(o) + 16;
        o[0] = v >> 24, o[1] = v >> 16, o[2] = v >> 8, o[3] = v;
    }
    CHECK(near(fm::em_height(ttc.data(), ttc.size()), 1.362f));
    // nonsense: not a font, a missing table, upm 0, cut short
    CHECK(fm::em_height(nullptr, 0) == 0);
    auto bad = sfnt(0x12345678u, 1000, 980, -220);
    CHECK(fm::em_height(bad.data(), bad.size()) == 0);
    auto zero = sfnt(0x00010000u, 0, 980, -220);
    CHECK(fm::em_height(zero.data(), zero.size()) == 0);
    CHECK(fm::em_height(h.data(), 40) == 0);
    // a damaged or hostile file never reads past its end (ASan): every cut, a table count of 65535, tables pointing past
    // the end or wrapping around, and every byte of the directory and tables flipped
    for (size_t n = 0; n < h.size(); ++n) {
        std::vector<uint8_t> cut(h.begin(), h.begin() + static_cast<long>(n));  // its own allocation: ASan sees its end
        CHECK(fm::em_height(cut.data(), cut.size()) == 0);  // hhea, the last table, is never whole
    }
    {
        auto many = h;
        many[4] = 0xff, many[5] = 0xff;
        CHECK(fm::em_height(many.data(), many.size()) == 0);
        auto past = h;
        past[12 + 8] = 0xff, past[12 + 9] = 0xff, past[12 + 10] = 0xff, past[12 + 11] = 0xf0;  // head's offset near 4 GiB
        CHECK(fm::em_height(past.data(), past.size()) == 0);
        auto wrap = h;
        wrap[28 + 12] = 0xff, wrap[28 + 13] = 0xff, wrap[28 + 14] = 0xff, wrap[28 + 15] = 0xff;  // hhea's length 4 GiB
        CHECK(fm::em_height(wrap.data(), wrap.size()) == 0);
        auto far = ttc;
        far[12] = 0xff, far[13] = 0xff, far[14] = 0xff, far[15] = 0xf0;  // the collection's first font past the end
        CHECK(fm::em_height(far.data(), far.size()) == 0);
        for (size_t i = 0; i < h.size(); ++i)
            for (uint8_t x : {uint8_t(0x01), uint8_t(0x80), uint8_t(0xff)}) {
                std::vector<uint8_t> m(h);
                m[i] ^= x;
                const float e = fm::em_height(m.data(), m.size());
                CHECK(e == 0 || (e > 0.5f && e < 4.0f));
            }
    }
    // a real font on this machine, when there is one (Noto Serif's tables say 1.362)
    std::ifstream f("/usr/share/fonts/noto/NotoSerif-Regular.ttf", std::ios::binary);
    if (f) {
        std::vector<uint8_t> real((std::istreambuf_iterator<char>(f)), {});
        const float em = fm::em_height(real.data(), real.size());
        CHECK(em > 1.2f && em < 1.5f);
    }
    // the design's sizes are ems: 24 units of body text is an ImGui size of 28.8 with Harmonique
    CHECK(near(24 * fm::em_height(h.data(), h.size()), 28.8f));
}

int main() {
    font_metrics();
    tokens();
    easing();
    scale();
    nine_slice();
    tables();
    sounds();
    std::printf("theme_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
