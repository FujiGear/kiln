// SPDX-License-Identifier: MIT
// The render harness's library scenes (lane B2, kiln.ui.widgets' lists): the Mods page's library of the approved
// design's plates 01 (the top of the list), 15 (scrolled: "12–19 of 46", the gold thumb, both cut fades, Lantern Keeper
// kept selected) and 12 (the controller: a focused row's cream fill and gold outline, the pad's hint bar), drawn with
// the real widgets (list_begin / list_row / list_end, hint_bar; B1's search, drop-down and tabs) in the plates' places at
// 1920x1080 (the same canvas centred and scaled at other sizes). The shell around the list (header, section rail, detail
// pane) is a plain stand-in for lane C's pages. Included by harness.cpp inside its anonymous namespace (it uses the
// harness's helpers: S, T, tokens, text, panel, button, art_path).
//
// The scroll position of plate 15 is reached the way a player reaches it: a drag of the list's thumb (mouse events over
// a few frames), so the scene also exercises the drag and the selection-follow rule.

namespace L = kui::lists;
const KilnUiWidgetsApi* LW() { return kui::widgets_table(); }
KilnStr lks(const char* s) { return KilnStr{s, s ? std::strlen(s) : 0}; }
void set_size(int w, int h, float game_ui_scale);  // harness.cpp, after the scenes

// The tree this file is in (native/services/ui/tests/render_harness/scene_library.h): where the default emblems are.
std::string tree_root() {
    std::string f = __FILE__;
    const std::string tail = "/native/services/ui/tests/render_harness/scene_library.h";
    return f.size() > tail.size() && f.compare(f.size() - tail.size(), tail.size(), tail) == 0 ? f.substr(0, f.size() - tail.size()) : ".";
}

// ---- the Springlands fixture: 46 packages in the plates' order (the mock's ui.js and catalog.js) ----
struct FixtureMod {
    std::string name, author, engine, version, state;
};

const std::vector<FixtureMod>& springlands() {
    static const std::vector<FixtureMod> mods = [] {
        std::vector<FixtureMod> v = {
            {"Flame Altars", "Iona Vale", "Kiln", "1.4.2", "Needs restart"},
            {"Dressed to Kill", "Ash & Iron", "Kiln", "2.1.0", "On"},
            {"Hearth & Home", "Mossworks", "Kiln", "1.8.3", "On"},
            {"Cartographer\xE2\x80\x99s Journal", "Northwind", "Kiln", "1.2.0", "On"},
            {"Workshop Orders", "Rowan", "Kiln", "0.9.5", "Error"},
            {"Wayfarer\xE2\x80\x99s Satchel", "Fern & Flint", "ShroudForge", "1.0.6", "Off"},
        };
        const char* packages[][2] = {
            {"Trail Rations", "Kiln"}, {"Weather Glass", "EML"}, {"Shroud Clock", "ShroudForge"}, {"Garden Rows", "XHL"},
            {"Cinder Salvage", "Other"}, {"Dye Ledger", "Kiln"}, {"Quiet Embers", "ShroudForge"}, {"Lorekeepers", "Kiln"},
            {"Lantern Keeper", "EML"}, {"Orchard Calendar", "XHL"}, {"Craftsman Roster", "Kiln"}, {"Ridge Paths", "Other"},
            {"Wellwater", "Kiln"}, {"Ashen Routes", "EML"}, {"Talent Folio", "Kiln"}, {"Mason\xE2\x80\x99s Measure", "ShroudForge"},
            {"Canopy Trails", "XHL"}, {"Spring Almanac", "Other"}, {"Wick & Wax", "Kiln"}, {"Copper Veins", "EML"},
            {"Cloth Merchant", "ShroudForge"}, {"Root Cellar", "XHL"}, {"Shoreline Notes", "Other"},
            {"Settlers\xE2\x80\x99 Almanac", "Kiln"}, {"Fog Bell", "EML"}, {"Stonewright", "ShroudForge"},
            {"Wildflower Press", "XHL"}, {"Campfire Tales", "Other"}, {"First Flame", "Kiln"}, {"Rain Gauge", "EML"},
            {"Forge Ledger", "ShroudForge"}, {"Leaf Litter", "XHL"}, {"Waystone Index", "Other"},
            {"Scribe\xE2\x80\x99s Desk", "Kiln"}, {"Chimekeeper", "EML"}, {"Tanner\xE2\x80\x99s Rack", "ShroudForge"},
            {"Bee Garden", "XHL"}, {"North Star", "Other"}, {"Echo Stones", "Kiln"}, {"Ember Watch", "EML"},
        };
        const char* engines[] = {"Kiln", "ShroudForge", "EML", "XHL", "Other"};
        const char* makers[] = {"Alder & Ash", "Kestrel", "Greyhaven", "Linden", "Farwatch"};
        const char* versions[] = {"1.2.0", "1.1.3", "2.0.1", "1.0.4", "0.9.7"};
        int i = 0;
        for (const auto& p : packages) {
            int engine = 0;
            for (int k = 0; k < 5; ++k)
                if (std::strcmp(engines[k], p[1]) == 0) engine = k;
            const bool off = i == 6 || i == 11 || i == 20 || i == 32;
            v.push_back({p[0], makers[engine], p[1], versions[i % 5], off ? "Off" : "On"});
            ++i;
        }
        return v;
    }();
    return mods;
}

uint32_t tone_of(const std::string& state) {
    if (state == "On") return KILN_UI_TONE_OK;
    if (state == "Error") return KILN_UI_TONE_BAD;
    if (state == "Needs restart") return KILN_UI_TONE_WARN;
    return KILN_UI_TONE_NEUTRAL;
}

// The default mod emblems (Kiln's own art, the modicons lane's default-<engine>.png) when the tree or KILN_UI_ICONS has
// them; else a plain engine-tinted plaque made here, so the scene renders everywhere.
KilnHandle emblem(const std::string& engine) {
    static std::vector<std::pair<std::string, KilnHandle>> made;
    for (const auto& [name, handle] : made)
        if (name == engine) return handle;
    std::string lower = engine;
    for (char& ch : lower)
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    std::vector<std::string> dirs;
    if (const char* env = getenv("KILN_UI_ICONS")) dirs.emplace_back(env);
    dirs.emplace_back(tree_root() + "/launcher/src/assets/mod-icons");
    KilnHandle h = 0;
    for (const std::string& d : dirs) {
        std::FILE* f = std::fopen((d + "/default-" + lower + ".png").c_str(), "rb");
        if (!f) continue;
        std::vector<uint8_t> bytes;
        uint8_t buf[65536];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
        std::fclose(f);
        h = kui::image_load(kui::g_owner, bytes.data(), bytes.size());
        if (h) break;
    }
    if (!h) {  // the placeholder plaque: the engine's enamel (DESIGN.md "Mod icons") inside a pewter rim
        const uint32_t enamel = lower == "kiln" ? 0x5a352bu : lower == "shroudforge" ? 0x352e49u : lower == "eml" ? 0x244547u
                                : lower == "xhl" ? 0x38432du : 0x353e50u;
        constexpr int N = 64;
        std::vector<uint8_t> px(N * N * 4);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                uint8_t* p = &px[(y * N + x) * 4];
                const int e = std::min(std::min(x, y), std::min(N - 1 - x, N - 1 - y));
                const bool rim = e >= 4 && e < 8, inside = e >= 8;
                const float lit = 1.0f + 0.35f * (1.0f - (x + y) / float(2 * N));
                const uint32_t c = rim ? 0x9a9aa4u : enamel;
                p[0] = static_cast<uint8_t>(std::min(255.0f, ((c >> 16) & 255) * lit));
                p[1] = static_cast<uint8_t>(std::min(255.0f, ((c >> 8) & 255) * lit));
                p[2] = static_cast<uint8_t>(std::min(255.0f, (c & 255) * lit));
                p[3] = rim || inside ? 255 : 0;
            }
        h = kui::image_load_rgba(kui::g_owner, px.data(), N, N);
    }
    made.emplace_back(engine, h);
    return h;
}

// ---- the stand-in shell around the list (lane C draws the real one) ----
float g_lib_ox = 0, g_lib_oy = 0;  // the 1920x1080 canvas's origin on the picture
float LX(float u) { return g_lib_ox + u * S(); }
float LY(float u) { return g_lib_oy + u * S(); }

void win_rect(float x0, float y0, float x1, float y1, uint32_t rgba, float thick = 0) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImU32 c = IM_COL32(rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
    if (thick > 0) d->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), c, 0, 0, thick);
    else d->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), c);
}
void win_text(uint32_t style, float x, float y, const char* s, float units = 0, uint32_t flags = 0) {
    T()->text(style, x, y, lks(s), units, flags, KILN_UI_LAYER_WINDOW);
}

void shell_frame(const KilnUiTokens& t) {
    const float s = S();
    // header (foreground: nothing of the list's under it)
    rect(0, 0, kui::g_w, LY(112), t.colors[KILN_UI_TOKEN_BAR]);
    rect(0, LY(111), kui::g_w, LY(112), t.colors[KILN_UI_TOKEN_RULE]);
    text(KILN_TEXT_STYLE_UI_SCREEN_TITLE, LX(134), LY(54), "KILN", 42, KILN_RENDER_TEXT_CENTER_Y);
    rect(LX(76), LY(36), LX(112), LY(72), t.colors[KILN_UI_TOKEN_EMBER]);
    rect(LX(282), LY(55), LX(1488), LY(56), t.colors[KILN_UI_TOKEN_DIVIDER]);
    text(KILN_TEXT_STYLE_UI_CONTROL, LX(1571), LY(54), "Embervale", 24, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_CONTROL, LX(1848), LY(54), "Connected", 21, KILN_RENDER_TEXT_CENTER_Y | KILN_RENDER_TEXT_RIGHT);
    // the section rail
    rect(LX(72), LY(154), LX(326), LY(957), t.colors[KILN_UI_TOKEN_PANEL_DARK]);
    text(KILN_TEXT_STYLE_UI_CAPTION, LX(96), LY(204), "Game menu", 0, KILN_RENDER_TEXT_CENTER_Y);
    const char* rows[] = {"Mods", "Settings", "Keys", "Server", "Conflicts"};
    for (int i = 0; i < 5; ++i) {
        const float y = 234 + 66 * i;
        if (i == 0) {
            rect(LX(72), LY(y), LX(326), LY(y + 66), t.colors[KILN_UI_TOKEN_SELECTED]);
            rect(LX(72), LY(y), LX(75), LY(y + 66), t.colors[KILN_UI_TOKEN_SELECTED_BAR]);
        }
        text(KILN_TEXT_STYLE_UI_CONTROL, LX(139), LY(y + 33), rows[i], 26, KILN_RENDER_TEXT_CENTER_Y);
    }
    text(KILN_TEXT_STYLE_UI_CAPTION, LX(96), LY(627), "Developer", 0, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_CONTROL, LX(139), LY(681), "Tools", 26, KILN_RENDER_TEXT_CENTER_Y);
    (void)s;
}

// the detail pane of the selected mod (plates 01, 12, 15)
void detail_pane(const KilnUiTokens& t, const FixtureMod& m) {
    panel(LX(1176), LY(156), LX(1844), LY(955), t);
    const float s = S();
    nine(KILN_UI_ART_PANEL_PATTERN, LX(1180), LY(160), LX(1840), LY(392), t.colors[KILN_UI_TOKEN_PATTERN], 0, KILN_UI_NINE_STRETCH);
    std::string cap = m.engine + " mod";
    text(KILN_TEXT_STYLE_UI_MARK, LX(1211), LY(432), cap.c_str(), 0, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_WINDOW_TITLE, LX(1211), LY(480), m.name.c_str(), 0, KILN_RENDER_TEXT_CENTER_Y);
    const std::string by = "By " + m.author + "  \xC2\xB7  Version " + m.version;
    text(KILN_TEXT_STYLE_UI_SECONDARY, LX(1211), LY(524), by.c_str(), 20, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_CAPTION, LX(1211), LY(656), "Installation", 0, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_CONTROL, LX(1211), LY(697), "Runs on", 22, KILN_RENDER_TEXT_CENTER_Y);
    text(KILN_TEXT_STYLE_UI_CONTROL, LX(1811), LY(697), "Client", 22, KILN_RENDER_TEXT_CENTER_Y | KILN_RENDER_TEXT_RIGHT);
    button(LX(1212), LY(884), 180 * s, "View installation", 0, false, t);
    button(LX(1416), LY(884), 100 * s, "Settings", 1, false, t);
}

// ---- one library scene ----
struct LibraryScene {
    const char* id;          // the list's id (each scene keeps its own position)
    int32_t selected;        // the row selected (and, with pad, focused)
    float scroll_units;      // where the list should be (reached by dragging the thumb)
    bool pad;                // the controller: the focused row, the pad's hints
};

KilnUiListState g_lib_state[3];
int g_lib_drag_phase[3];

void scene_library_draw(int which, const LibraryScene& sc) {
    const KilnUiTokens t = tokens();
    const float s = S();
    g_lib_ox = std::round((kui::g_w - 1920 * s) * 0.5f);
    g_lib_oy = std::round((kui::g_h - 1080 * s) * 0.5f);
    // the device the hints follow (kiln.ui's input layer, lane D1, publishes this in the game)
    KilnUiWidgetsInput in{};
    in.size = sizeof in;
    in.device = sc.pad ? KILN_UI_DEVICE_GAMEPAD : KILN_UI_DEVICE_KEYBOARD;
    in.glyphs = KILN_UI_PAD_GLYPHS_XBOX;
    in.glyph_setting = KILN_UI_PAD_GLYPHS_AUTO;
    in.flags = KILN_UI_INPUT_LIVE | (sc.pad ? static_cast<uint32_t>(KILN_UI_INPUT_PAD_CONNECTED) : 0u);
    in.frame = static_cast<uint64_t>(ImGui::GetFrameCount()) + 1;
    kui::g_harness_input = in;  // the harness's input facts (harness.cpp)

    shell_frame(t);
    const std::vector<FixtureMod>& mods = springlands();
    KilnUiListState& st = g_lib_state[which];
    if (st.size == 0) {
        st.size = sizeof st;
        st.selected = sc.selected;
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(sc.id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    // the hint bar (the footer), mine
    win_rect(0, LY(996), kui::g_w, kui::g_h, t.colors[KILN_UI_TOKEN_BAR]);
    win_rect(0, LY(996), kui::g_w, LY(997), t.colors[KILN_UI_TOKEN_DIVIDER]);
    win_rect(LX(72), LY(1035), LX(78), LY(1041), t.colors[KILN_UI_TOKEN_EMBER]);
    win_text(KILN_TEXT_STYLE_UI_SECONDARY, LX(90), LY(1038), "Kiln mod framework", 0, KILN_RENDER_TEXT_CENTER_Y);
    // the shell's footers (lane C1 sends these): Sections is (Previous, "") + (Next, "Sections"), one hint
    const KilnUiHint kb[] = {
        {KILN_UI_HINT_PREV, 0, lks(""), lks("Q")}, {KILN_UI_HINT_NEXT, 0, lks("Sections"), lks("E")},
        {KILN_UI_HINT_SEARCH, 0, lks("Search"), lks("Ctrl+F")}, {KILN_UI_HINT_SCROLL, 0, lks("Scroll"), lks("")},
        {KILN_UI_HINT_ALT, 0, lks("Settings"), lks("S")}, {KILN_UI_HINT_CONFIRM, 0, lks("Choose"), lks("Enter")},
        {KILN_UI_HINT_BACK, 0, lks("Back"), lks("Esc")},
    };
    const KilnUiHint pad[] = {
        {KILN_UI_HINT_PREV, 0, lks(""), lks("")}, {KILN_UI_HINT_NEXT, 0, lks("Sections"), lks("")},
        {KILN_UI_HINT_MOVE, 0, lks("Move"), lks("")}, {KILN_UI_HINT_SCROLL, 0, lks("Scroll"), lks("")},
        {KILN_UI_HINT_SEARCH, 0, lks("Search"), lks("")}, {KILN_UI_HINT_ALT, 0, lks("Settings"), lks("")},
        {KILN_UI_HINT_CONFIRM, 0, lks("Choose"), lks("")}, {KILN_UI_HINT_BACK, 0, lks("Back"), lks("")},
    };
    LW()->place(LX(72 + 360), LY(996), LX(1848), LY(1080));  // the footer's free part: 360 units past the inset
    LW()->hint_bar(sc.pad ? pad : kb, sc.pad ? 8 : 7);
    if (sc.pad)  // the pad glyphs are asked for by the hint bar's first frame: the picture waits for them
        for (const KilnUiHint& h : pad) {
            KilnUiArt a{};
            a.size = sizeof a;
            const int32_t b = L::hint_pad_button(h.action);
            if (b >= 0 && T()->pad_glyph(L::kHintPadFamily, static_cast<uint32_t>(b), &a) == KILN_OK && a.state == KILN_UI_ART_LOADING)
                g_scene_loading = true;
        }

    // the library book: the list surface's gradient, its edge
    ImGui::SetCursorScreenPos(ImVec2(LX(356), LY(154)));
    ImGui::BeginChild("##book", ImVec2(795 * s, 803 * s), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    {
        ImDrawList* d = ImGui::GetWindowDrawList();
        const uint32_t a = t.colors[KILN_UI_TOKEN_LIST_TOP], b = t.colors[KILN_UI_TOKEN_LIST_BOTTOM];
        const ImU32 ca = IM_COL32(a >> 24, (a >> 16) & 255, (a >> 8) & 255, 255), cb = IM_COL32(b >> 24, (b >> 16) & 255, (b >> 8) & 255, 255);
        d->AddRectFilledMultiColor(ImVec2(LX(356), LY(154)), ImVec2(LX(1151), LY(957)), ca, ca, cb, cb);
        win_rect(LX(356), LY(154), LX(1151), LY(957), t.colors[KILN_UI_TOKEN_EDGE], 1);
        win_text(KILN_TEXT_STYLE_UI_SCREEN_TITLE, LX(390), LY(211), "Installed mods", 0, KILN_RENDER_TEXT_CENTER_Y);
        win_text(KILN_TEXT_STYLE_UI_CONTROL, LX(1117), LY(218), "46 mods", 0, KILN_RENDER_TEXT_CENTER_Y | KILN_RENDER_TEXT_RIGHT);
        static char term[64] = "";
        LW()->place(LX(387), LY(262), LX(956), LY(309));
        LW()->search(lks("##search"), term, sizeof term, lks("Search mods or authors"), 0, lks(""));
        static int32_t engine = 0;
        const KilnStr engines[] = {lks("All engines"), lks("Kiln"), lks("ShroudForge"), lks("EML"), lks("XHL"), lks("Other")};
        LW()->place(LX(969), LY(262), LX(1121), LY(309));
        LW()->dropdown(lks("##engine"), lks(""), &engine, engines, 6, 0, lks(""));
        static int32_t tab = 0;
        const KilnStr tabs[] = {lks("All"), lks("On"), lks("Off"), lks("Error"), lks("Needs restart")};
        LW()->place(LX(387), LY(324), LX(1121), LY(369));
        LW()->tabs(lks("##state"), tabs, 5, &tab, 0, lks(""));

        // the list: rows in the plates' place, the rail beside them
        LW()->place(LX(381), LY(381), LX(1130), LY(895));
        if (LW()->list_begin(lks(sc.id), static_cast<uint32_t>(mods.size()), 82, &st)) {
            for (int32_t i = st.first; i >= 0 && i <= st.last; ++i) {
                const FixtureMod& m = mods[static_cast<size_t>(i)];
                const std::string sub = m.author + " \xC2\xB7 " + m.engine;
                KilnUiRow r{};
                r.size = sizeof r;
                r.tone = tone_of(m.state);
                r.icon = emblem(m.engine);
                r.title = KilnStr{m.name.data(), m.name.size()};
                r.subtitle = KilnStr{sub.data(), sub.size()};
                r.trailing = KilnStr{m.version.data(), m.version.size()};
                r.badge = KilnStr{m.state.data(), m.state.size()};
                if (sc.pad && i == sc.selected) kui::widgets_specimen(kui::Specimen::Focused);
                const std::string rid = "##mod" + std::to_string(i);
                LW()->list_row(lks(rid.c_str()), &r, 0);
            }
            LW()->list_end(&st);
        }
        // the list foot: the range counter, and the scroll legend once the list is scrolled (the mock's .scrolllegend)
        win_rect(LX(387), LY(898), LX(1121), LY(899), t.colors[KILN_UI_TOKEN_RULE]);
        const L::Range rg{st.first, st.last, st.first_full, st.last_full};
        const std::string range = L::range_text(rg, st.count);
        win_text(KILN_TEXT_STYLE_UI_SECONDARY, LX(387), LY(926), range.c_str(), 0, KILN_RENDER_TEXT_CENTER_Y);
        win_text(KILN_TEXT_STYLE_UI_SECONDARY, LX(1120), LY(926), (st.flags & KILN_UI_LIST_AT_TOP) ? "Installed on this device" : "Wheel / R  Scroll list",
                 0, KILN_RENDER_TEXT_CENTER_Y | KILN_RENDER_TEXT_RIGHT);
    }
    ImGui::EndChild();
    ImGui::End();
    ImGui::PopStyleVar();
    detail_pane(t, mods[static_cast<size_t>(std::clamp<int32_t>(st.selected, 0, static_cast<int32_t>(mods.size()) - 1))]);

    // the hints' device goes back to the default after this scene (the other scenes draw the keyboard's)
    kui::g_harness_input = kui::wstate::snapshot(nullptr, KILN_UI_PAD_GLYPHS_AUTO);

    // plate 15's position, reached by dragging the thumb: press on it, move, release (one input event per frame)
    if (sc.scroll_units > 0) {
        // the rail's geometry from what the list reports (its scroll range), the drag relative to where the thumb is
        ImGuiIO& io = ImGui::GetIO();
        const float pad = std::round(2 * s), content = st.count * st.row_height + 2 * pad, max = st.scroll_max * s;
        const L::Geometry g{st.count, st.row_height, content - max, pad};
        const float rail_top = LY(381) + std::round(3 * s), track = (LY(895) - std::round(3 * s)) - rail_top, cx = LX(1117.5f);
        const L::Thumb now = L::thumb(g, st.scroll * s, track, 36 * s);
        static float press_y = 0;
        int& phase = g_lib_drag_phase[which];
        // ImGui keeps the pointer on whole pixels: a drag lands within one thumb pixel of the wanted position
        const float per_pixel = max > 0 ? max / std::max(1.0f, track - now.h) / s : 0;
        if (phase == 0 && std::fabs(st.scroll - sc.scroll_units) > per_pixel * 0.5f + 0.25f && now.shown && max > 0) {
            press_y = rail_top + now.y + now.h * 0.5f;
            io.AddMousePosEvent(cx, press_y);
            phase = 1;
        } else if (phase == 1) {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            phase = 2;
        } else if (phase == 2) {
            io.AddMousePosEvent(cx, press_y + (sc.scroll_units - st.scroll) * s / max * (track - now.h));
            phase = 3;
        } else if (phase == 3) {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            phase = 4;
        } else if (phase == 4) {
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            phase = 0;
        }
    }
}

const LibraryScene kLibrary01{"##kiln.library.01", 0, 0, false};
const LibraryScene kLibrary15{"##kiln.library.15", 14, 979, false};
const LibraryScene kLibrary12{"##kiln.library.12", 2, 0, true};
void scene_library() { scene_library_draw(0, kLibrary01); }
void scene_library_scrolled() { scene_library_draw(1, kLibrary15); }
void scene_library_pad() { scene_library_draw(2, kLibrary12); }

// ---- the lists' and hints' edges (--check): what a page or a mod can get wrong, and input between two lists ----
template <class F>
void edge_window(F body) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(1920, 1080));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##kiln.edges", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    body();
    ImGui::End();
    ImGui::PopStyleVar();
}
// a list of 40 rows of 40 units in (x0, 100) - (x1, 500), its rows as list_row draws them
void edge_list(const char* id, KilnUiListState& st, float x0, float x1) {
    LW()->place(x0, 100, x1, 500);
    if (!LW()->list_begin(lks(id), 40, 40, &st)) return;
    for (int32_t i = st.first; i >= 0 && i <= st.last; ++i) {
        char title[32], rid[32];
        std::snprintf(title, sizeof title, "Row %d", static_cast<int>(i));
        std::snprintf(rid, sizeof rid, "##r%d", static_cast<int>(i));
        KilnUiRow r{};
        r.size = sizeof r;
        r.title = lks(title);
        LW()->list_row(lks(rid), &r, 0);
    }
    LW()->list_end(&st);
}
uint32_t last_widget_id() {
    KilnUiWidgetState w{};
    w.size = sizeof w;
    return LW()->state(&w) == KILN_OK ? w.id : 0;
}

int check_list_edges() {
    int fail = 0;
    auto req = [&](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        fail += ok ? 0 : 1;
    };
    ImGuiIO& io = ImGui::GetIO();
    set_size(1920, 1080, 1);
    // an empty id is one id whatever bytes its pointer points at: nothing is read past the KilnStr's length
    {
        KilnUiListState s{};
        s.size = sizeof s;
        static char ab[] = "AB", cd[] = "CD";
        char* raw = static_cast<char*>(std::malloc(1));  // not NUL-terminated (ASan: a read past it is an error)
        raw[0] = 'x';
        uint32_t ids[3] = {};
        char* ptrs[3] = {ab, cd, raw};
        for (int k = 0; k < 3; ++k)
            frame([&] {
                edge_window([&] {
                    LW()->place(100, 600, 600, 900);
                    if (LW()->list_begin(KilnStr{ptrs[k], 0}, 10, 40, &s)) LW()->list_end(&s);
                    ids[k] = last_widget_id();
                });
            });
        std::free(raw);
        req(ids[0] && ids[0] == ids[1] && ids[1] == ids[2], "an empty list id: one id, not the bytes after the pointer");
    }
    // two lists: a row clicked in B gives B the keyboard / pad focus; the right stick then scrolls B only, not A under
    // the resting pointer; a press on B's rail scrolls B and leaves the focus in B (the arrows still step its rows)
    {
        KilnUiListState a{}, b{};
        a.size = b.size = sizeof a;
        a.selected = b.selected = -1;
        auto both = [&] {
            edge_window([&] {
                edge_list("##A", a, 100, 600);
                edge_list("##B", b, 700, 1200);
            });
        };
        for (int i = 0; i < 3; ++i) frame(both);
        io.AddMousePosEvent(900, 100 + 2 + 40 + 20);  // B's row 1
        frame(both);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame(both);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame(both);
        frame(both);
        req(b.selected == 1 && (b.flags & KILN_UI_LIST_FOCUSED) && !(a.flags & KILN_UI_LIST_FOCUSED), "a click on B's row 1 selects it and focuses B");
        io.AddMousePosEvent(300, 300);  // the pointer rests over A
        frame(both);
        KilnUiWidgetsInput in = kui::wstate::snapshot(nullptr, KILN_UI_PAD_GLYPHS_AUTO);
        in.device = KILN_UI_DEVICE_GAMEPAD;
        in.flags = KILN_UI_INPUT_LIVE | KILN_UI_INPUT_PAD_CONNECTED;
        in.right_stick_y = -1;  // down
        in.frame = 1;
        kui::g_harness_input = in;
        for (int i = 0; i < 10; ++i) frame(both);
        kui::g_harness_input = kui::wstate::snapshot(nullptr, KILN_UI_PAD_GLYPHS_AUTO);
        frame(both);
        char what[200];
        std::snprintf(what, sizeof what, "the right stick scrolls the focused list B (%.1f), not A under the pointer (%.1f)", b.scroll, a.scroll);
        req(b.scroll > 20 && a.scroll == 0, what);
        const float rail_w = std::round(tokens().metrics[KILN_UI_METRIC_SCROLLBAR_WIDTH] * S());
        io.AddMousePosEvent(1200 - rail_w * 0.5f, 480);  // B's rail near its bottom: the thumb jumps there
        frame(both);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame(both);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame(both);
        frame(both);
        std::snprintf(what, sizeof what, "a press on B's rail scrolls B (%.1f) and leaves the focus in B (flags %u, selected %d)", b.scroll,
                      b.flags, static_cast<int>(b.selected));
        req(b.scroll > 600 && (b.flags & KILN_UI_LIST_FOCUSED) && b.selected >= b.first_full && b.selected <= b.last_full, what);
        // a press on the thumb that moves nothing (the selection stays in view): the focus stays on B's row too
        const L::Thumb th = L::thumb(L::Geometry{40, 40, 400, 2}, b.scroll * S(), 400 - 2 * std::round(3 * S()), 36 * S());
        io.AddMousePosEvent(1200 - rail_w * 0.5f, 100 + std::round(3 * S()) + th.y + th.h * 0.5f);
        frame(both);
        const int32_t before = b.selected;
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame(both);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame(both);
        frame(both);
        std::snprintf(what, sizeof what, "a press on B's thumb keeps the focus on B's row (flags %u, selected %d, was %d)", b.flags,
                      static_cast<int>(b.selected), static_cast<int>(before));
        req((b.flags & KILN_UI_LIST_FOCUSED) && b.selected == before, what);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        frame(both);
    }
    // a placed hint bar narrower than its hints: whole hints drop from the start, nothing is drawn outside the rectangle,
    // and a click answers the hint's own index
    {
        const KilnUiHint hints[] = {
            {KILN_UI_HINT_SEARCH, 0, lks("Search"), lks("Ctrl+F")}, {KILN_UI_HINT_ALT, 0, lks("Settings"), lks("S")},
            {KILN_UI_HINT_CONFIRM, 0, lks("Choose"), lks("Enter")}, {KILN_UI_HINT_BACK, 0, lks("Back"), lks("Esc")},
        };
        float lo = FLT_MAX, hi = -FLT_MAX;
        int32_t clicked = -1;
        auto bar = [&] {
            edge_window([&] {
                ImDrawList* d = ImGui::GetWindowDrawList();
                const int v0 = d->VtxBuffer.Size;
                LW()->place(500, 600, 700, 640);
                const int32_t c = LW()->hint_bar(hints, 4);
                if (c >= 0) clicked = c;
                lo = FLT_MAX, hi = -FLT_MAX;
                for (int i = v0; i < d->VtxBuffer.Size; ++i) lo = std::min(lo, d->VtxBuffer[i].pos.x), hi = std::max(hi, d->VtxBuffer[i].pos.x);
            });
        };
        frame(bar);
        char what[160];
        std::snprintf(what, sizeof what, "a hint bar too wide for its rectangle stays in it (drawn %.1f-%.1f in 500-700)", lo, hi);
        req(lo >= 499.5f && hi <= 703 && lo < hi, what);
        io.AddMousePosEvent(690, 620);  // over Back, at the rectangle's right end
        frame(bar);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame(bar);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame(bar);
        req(clicked == 3, "a click on the kept last hint answers its own index (3)");
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        frame(bar);
    }
    // hint(): two hints of one action in a window are two widgets (their own hover and press); any action value is safe
    {
        uint32_t buy = 0, sell = 0, odd = 1;
        frame([&] {
            edge_window([&] {
                LW()->hint(KILN_UI_HINT_CONFIRM, lks("Buy"));
                buy = last_widget_id();
                LW()->hint(KILN_UI_HINT_CONFIRM, lks("Sell"));
                sell = last_widget_id();
                odd = LW()->hint(0x7fffffffu, lks("Odd"));
            });
        });
        req(buy && sell && buy != sell, "hint(): Confirm \"Buy\" and Confirm \"Sell\" in one window have their own ids");
        req((odd & KILN_UI_W_CLICKED) == 0, "hint(): an action past the last one draws its words only");
    }
    // meter: a width that is not a number (set_next_item_width(inf / NaN)) gives a finite meter
    {
        KilnUiWidgetState w[2] = {};
        frame([&] {
            edge_window([&] {
                const float bad[2] = {INFINITY, NAN};
                for (int k = 0; k < 2; ++k) {
                    ImGui::SetNextItemWidth(bad[k]);
                    LW()->meter(lks(k ? "##m2" : "##m1"), 0.5f, lks("3 / 6"), 0, lks(""));
                    w[k].size = sizeof w[k];
                    LW()->state(&w[k]);
                }
            });
        });
        bool ok = true;
        for (const KilnUiWidgetState& s : w) ok = ok && std::isfinite(s.x0) && std::isfinite(s.x1) && s.x1 > s.x0 && s.x1 - s.x0 < 1920;
        req(ok, "meter: set_next_item_width(inf) and (NaN) give a finite meter");
    }
    // kiln.ui's window end (ui.cpp t_window_end: widgets_window_ending, then ImGui::End) after a callback that returned
    // with lists open: a list alone, a list in a panel in a list, a panel in a list in a panel. The lists end as list_end
    // ends them, innermost first with the panels, without touching the callback's list states (freed here before the end:
    // ASan reports a write); ImGui's window stack is as before and the next window draws its own list in itself
    {
        struct Shape {
            const char* name;
            const char* order;  // l: a list, p: a panel, outermost first
        };
        const Shape shapes[] = {{"a list", "l"}, {"a list in a panel in a list", "lpl"}, {"a panel in a list in a panel", "plp"}};
        for (const Shape& sh : shapes) {
            int stack_before = -1, stack_after = -2, open_after = -1, opened = 0;
            bool ended_in_window = false, next_ok = false, next_frame_ok = true;
            for (int f = 0; f < 2; ++f)
                frame([&] {
                    ImGuiContext& g = *GImGui;
                    stack_before = g.CurrentWindowStack.Size;
                    ImGui::SetNextWindowPos(ImVec2(0, 0));
                    ImGui::SetNextWindowSize(ImVec2(900, 900));
                    ImGui::Begin("##kiln.unwind.mod", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                    kui::widgets_window_begun();
                    ImGuiWindow* home = ImGui::GetCurrentWindow();
                    std::vector<KilnUiListState*> states;
                    opened = 0;
                    for (const char* k = sh.order; *k; ++k) {
                        char id[24];
                        std::snprintf(id, sizeof id, "##u%d", static_cast<int>(k - sh.order));
                        if (*k == 'p') {
                            if (!LW()->panel_begin(lks(id), KILN_UI_PANEL_PLAIN, 0, 0)) break;
                        } else {
                            auto* s = static_cast<KilnUiListState*>(std::calloc(1, sizeof(KilnUiListState)));
                            s->size = sizeof *s;
                            s->selected = -1;
                            states.push_back(s);
                            if (!LW()->list_begin(lks(id), 30, 40, s)) break;
                        }
                        ++opened;
                    }
                    for (KilnUiListState* s : states) std::free(s);  // the callback's states are gone with it
                    kui::widgets_window_ending();
                    ended_in_window = ImGui::GetCurrentWindow() == home;
                    ImGui::End();
                    stack_after = g.CurrentWindowStack.Size;
                    open_after = kui::lists_open();
                    // the next window: its own list, in itself
                    ImGui::SetNextWindowPos(ImVec2(950, 0));
                    ImGui::SetNextWindowSize(ImVec2(500, 500));
                    ImGui::Begin("##kiln.unwind.next", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                    kui::widgets_window_begun();
                    ImGuiWindow* next = ImGui::GetCurrentWindow();
                    KilnUiListState ns{};
                    ns.size = sizeof ns;
                    ns.selected = -1;
                    bool ok = LW()->list_begin(lks("##next"), 30, 40, &ns);
                    if (ok) {
                        ok = ImGui::GetCurrentWindow()->ParentWindow == next && ns.first == 0;
                        LW()->list_end(&ns);
                        ok = ok && ImGui::GetCurrentWindow() == next && kui::lists_open() == 0;
                    }
                    kui::widgets_window_ending();
                    ImGui::End();
                    if (f == 0) next_ok = ok;
                    else next_frame_ok = ok;
                });
            char what[200];
            std::snprintf(what, sizeof what, "window end after %s left open (%d of %zu opened): ended in the window, stack %d -> %d, %d lists open",
                          sh.name, opened, std::strlen(sh.order), stack_before, stack_after, open_after);
            req(opened == static_cast<int>(std::strlen(sh.order)) && ended_in_window && stack_after == stack_before && open_after == 0, what);
            std::snprintf(what, sizeof what, "after %s: the next window draws its own list in itself, this frame and the next", sh.name);
            req(next_ok && next_frame_ok, what);
        }
    }
    // lists begun and never ended (a mod's callback threw between list_begin and list_end; ImGui's error recovery ends the
    // child window) must not use up the stack of lists in progress: every later list would stop drawing (last: it would
    // stop the lists of the checks above too)
    {
        KilnUiListState s{};
        s.size = sizeof s;
        s.selected = -1;
        bool drawn = false;
        for (int f = 0; f < 3; ++f)
            frame([&] {
                edge_window([&] {
                    for (int k = 0; k < 5; ++k) {
                        char id[24];
                        std::snprintf(id, sizeof id, "##thrown%d", k);
                        LW()->place(100, 600, 600, 900);
                        if (LW()->list_begin(lks(id), 10, 40, &s)) ImGui::EndChild();  // no list_end: recovery ends the child
                    }
                    LW()->place(700, 600, 1200, 900);
                    drawn = LW()->list_begin(lks("##after"), 10, 40, &s);
                    if (drawn) LW()->list_end(&s);
                });
            });
        req(drawn, "lists begun and never ended (a callback threw) do not stop the lists after them");
    }
    return fail;
}

// --check: what plates 01, 12 and 15 rely on: the range counter, the thumb drag landing where it should, the selection kept
// fully visible, the fades' and rail's flags, the hint bar answering a click.
int check_library() {
    int fail = 0;
    auto req = [&](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        fail += ok ? 0 : 1;
    };
    set_size(1920, 1080, 1);
    for (int i = 0; i < 24; ++i) frame(&scene_library);
    const KilnUiListState& a = g_lib_state[0];
    req(a.first == 0 && a.last == 6 && a.count == 46, "plate 01: rows 1-7 of 46 in view");
    req(L::range_text({a.first, a.last, a.first_full, a.last_full}, a.count) == "1\xE2\x80\x93" "7 of 46", "plate 01: \"1-7 of 46\"");
    req((a.flags & KILN_UI_LIST_AT_TOP) && !(a.flags & KILN_UI_LIST_AT_BOTTOM) && !(a.flags & KILN_UI_LIST_FITS),
        "plate 01: at the top, cut at the bottom, the rail shown");
    req(a.selected == 0 && std::fabs(a.row_height - 82) < 0.01f, "plate 01: Flame Altars selected, 82-unit rows");
    for (int i = 0; i < 30; ++i) frame(&scene_library_scrolled);
    const KilnUiListState& b = g_lib_state[1];
    req(std::fabs(b.scroll - 979) < 8, "plate 15: the thumb dragged to the plate's position (within a thumb pixel)");
    req(b.first == 11 && b.last == 18, "plate 15: \"12-19 of 46\"");
    req(b.selected == 14 && b.first_full <= 14 && b.last_full >= 14, "plate 15: Lantern Keeper still selected, fully visible");
    req(!(b.flags & KILN_UI_LIST_AT_TOP) && !(b.flags & KILN_UI_LIST_AT_BOTTOM), "plate 15: both edges cut (both fades)");
    // free scrolling past the selection: the thumb dragged to the end selects the nearest fully visible row
    LibraryScene end = kLibrary15;
    end.scroll_units = 46 * 82 + 4 - 514;
    for (int i = 0; i < 30; ++i) frame([&] { scene_library_draw(1, end); });
    req(g_lib_state[1].selected == g_lib_state[1].first_full && g_lib_state[1].last == 45,
        "a drag to the end moves the selection to the first fully visible row");
    for (int i = 0; i < 6; ++i) frame(&scene_library_pad);
    req(g_lib_state[2].selected == 2, "plate 12: Hearth & Home selected under the pad's focus");
    fail += check_list_edges();
    return fail;
}
