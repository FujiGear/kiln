// SPDX-License-Identifier: MIT
// The render harness's `components` scene (lane B1): plate 13 of the approved design ("Default components",
// kiln-ui-mock/renders/13-components.png), every control of kiln.ui.widgets in its six states (normal, hover, pressed,
// focused, disabled, error), drawn through the service table as a mod would call it. The specimen states come from
// kui::widgets_specimen (no input is faked). Included by harness.cpp inside its namespace, after its helpers (S, tokens,
// text, rect, nine); no includes of its own.
//
// The plate is 2400 x 2520 CSS pixels at one pixel per unit: compare at that size with
//   run.sh --scene components --size 2400x2520 --game-ui-scale 1.25
// (the game canvas of a 2400-wide picture at UI scale 1.25 is one pixel per unit). Other sizes draw the same sheet at their
// scale, cut at the bottom.

const KilnUiWidgetsApi* W() { return kui::widgets_table(); }
KilnStr ks(const char* s) { return KilnStr{s, s ? std::strlen(s) : 0}; }

void scene_components() {
    const float s = S(), Wd = kui::g_w;
    const KilnUiTokens t = tokens();
    const KilnUiWidgetsApi* w = W();
    // the sheet's own surfaces (components.css): the page, the header and footer rules, the matrix rows
    const uint32_t page = t.colors[KILN_UI_TOKEN_BAR], head_row = t.colors[KILN_UI_TOKEN_FIELD];
    const uint32_t even = 0x292d3dffu, odd = 0x272b39ffu, row_line = 0x525460ffu, cell_line = 0x575a663du;
    const float pad_x = 56 * s, top = 35 * s, label_w = 290 * s;
    const float x0 = pad_x, x1 = std::max(x0 + 400 * s, Wd - pad_x), col_w = (x1 - x0 - label_w) / 6;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(kui::g_w, kui::g_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("components", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(2);
    ImDrawList* d = ImGui::GetWindowDrawList();
    auto fill = [&](float a, float b, float c, float e, uint32_t rgba) {
        d->AddRectFilled(ImVec2(a, b), ImVec2(c, e), IM_COL32(rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255));
    };
    auto draw = [&](uint32_t style, float x, float y, const char* str, uint32_t flags = 0, float units = 0) {
        T()->text(style, x, y, ks(str), units, flags, KILN_UI_LAYER_WINDOW);
    };
    fill(0, 0, kui::g_w, kui::g_h, page);
    // the title: Kiln's ember mark and the caps title, the subtitle at the right, a gold-brown rule under them
    const float mark = 46 * s, head = std::max(mark, 45 * 1.1f * s), ty = top + head * 0.5f;  // the h1's line: 1.1 em
    fill(x0, ty - mark * 0.5f, x0 + mark, ty + mark * 0.5f, t.colors[KILN_UI_TOKEN_EMBER]);
    fill(x0 + mark * 0.3f, ty - mark * 0.2f, x0 + mark * 0.7f, ty + mark * 0.5f, page);
    draw(KILN_TEXT_STYLE_UI_SCREEN_TITLE, x0 + mark + 18 * s, ty, "Default components", KILN_RENDER_TEXT_CENTER_Y, 45);
    draw(KILN_TEXT_STYLE_UI_SECONDARY, x1, ty, "Enshrouded \xc2\xb7 Game look", KILN_RENDER_TEXT_RIGHT | KILN_RENDER_TEXT_CENTER_Y, 22);
    float y = std::round(top + head + 23 * s);
    fill(x0, y, x1, y + s, 0xa38c67ffu);
    y += s + 12 * s;
    // the column heads
    const char* states[] = {"Normal", "Hover", "Pressed", "Focused", "Disabled", "Error"};
    fill(x0, y, x1, y + 56 * s, head_row);
    fill(x0, y + 55 * s, x1, y + 56 * s, row_line);
    draw(KILN_TEXT_STYLE_UI_CAPTION, x0 + 22 * s, y + 28 * s, "Widget", KILN_RENDER_TEXT_CENTER_Y, 18);
    for (int c = 0; c < 6; ++c)
        draw(KILN_TEXT_STYLE_UI_CAPTION, x0 + label_w + col_w * (c + 0.5f), y + 28 * s, states[c], KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_CENTER_Y, 18);
    y += 56 * s;

    // the rows: a label and a drawing per state; each sample is centred in its cell from its size last frame
    struct Row {
        const char* name;
        const char* error;
        bool tall;
        int kind;
    };
    enum { kPrimary, kSecondary, kDestructive, kToggleOff, kToggleOn, kCheckClear, kCheckOn, kSlider, kDropClosed, kDropOpen, kField,
           kSearch, kTabs, kListRow, kCard, kTooltip, kScrollbar, kBadge, kProgress, kSlot };
    const Row rows[] = {
        {"Primary button", "Could not open", false, kPrimary},     {"Secondary button", "Unavailable", false, kSecondary},
        {"Destructive button", "Remove failed", false, kDestructive}, {"Toggle \xc2\xb7 off", "Locked by server", false, kToggleOff},
        {"Toggle \xc2\xb7 on", "Could not save", false, kToggleOn}, {"Checkbox \xc2\xb7 clear", "Required", false, kCheckClear},
        {"Checkbox \xc2\xb7 checked", "Could not save", false, kCheckOn}, {"Slider", "Out of range", false, kSlider},
        {"Dropdown \xc2\xb7 closed", "Choice unavailable", false, kDropClosed}, {"Dropdown \xc2\xb7 open", "Choice unavailable", true, kDropOpen},
        {"Text field", "Name required", false, kField},          {"Search", "Try another name", false, kSearch},
        {"Tabs", "Page unavailable", false, kTabs},              {"List row", "Missing altar", false, kListRow},
        {"Card", "World unavailable", false, kCard},             {"Tooltip", "Check the limits", false, kTooltip},
        {"Scrollbar", "List unavailable", false, kScrollbar},    {"Badge", "Load failed", false, kBadge},
        {"Progress", "Sync interrupted", false, kProgress},      {"Item slot \xc2\xb7 rare", "Item unavailable", false, kSlot},
    };
    static float sizes[20][6][2];  // each sample's width and height (with its message) last frame
    static bool toggles[20][6];
    static float slider_v = 160;
    static int32_t drop_i = 0;
    static char field_txt[6][32], search_txt[6][32];
    static bool init = false;
    if (!init) {
        init = true;
        for (int c = 0; c < 6; ++c) {
            std::snprintf(field_txt[c], sizeof field_txt[c], "%s", c == 5 ? "\xc2\xb7 \xc2\xb7 \xc2\xb7" : "Cinderwatch");
            std::snprintf(search_txt[c], sizeof search_txt[c], "%s", c == 5 ? "No matches" : "Altar");
        }
    }
    const KilnStr choices[] = {ks("Nearest altar"), ks("Highest level")};
    const KilnStr tabs[] = {ks("Mods"), ks("Keys")};
    int ri = 0;
    for (const Row& r : rows) {
        // a row is at least 106 units (the open drop-down's 172) and grows with its tallest sample (10 units of padding
        // above and below, the 1-unit rule), as the plate's grid does
        float rh = (r.tall ? 172 : 106) * s;
        for (int c = 0; c < 6; ++c) rh = std::max(rh, std::ceil(sizes[ri][c][1] + 21 * s));
        fill(x0, y, x1, y + rh, (ri % 2 == 0) ? even : odd);
        fill(x0, y + rh - s, x1, y + rh, row_line);
        draw(KILN_TEXT_STYLE_UI_BODY, x0 + 22 * s, y + rh * 0.5f, r.name, KILN_RENDER_TEXT_CENTER_Y, 25);
        for (int c = 0; c < 6; ++c) {
            const float cx0 = x0 + label_w + col_w * c;
            fill(cx0, y, cx0 + s, y + rh - s, cell_line);
            const float cw = sizes[ri][c][0], ch = sizes[ri][c][1];
            ImGui::SetCursorScreenPos(ImVec2(cx0 + (col_w - cw) * 0.5f, y + (rh - ch) * 0.5f));
            const uint32_t flags = c == 4 ? uint32_t{KILN_UI_W_DISABLED} : c == 5 ? uint32_t{KILN_UI_W_ERROR} : 0u;
            const KilnStr err = c == 5 ? ks(r.error) : KilnStr{nullptr, 0};
            const kui::Specimen sp = c == 1 ? kui::Specimen::Hover : c == 2 ? kui::Specimen::Pressed : c == 3 ? kui::Specimen::Focused
                                                                                                                : kui::Specimen::None;
            ImGui::PushID(ri * 8 + c);
            kui::widgets_specimen(sp, r.kind == kDropOpen);
            bool measured = true;
            switch (r.kind) {
                case kPrimary: w->button(ks("b"), ks("Open ledger"), KILN_UI_BUTTON_PRIMARY, 0, flags, err); break;
                case kSecondary: w->button(ks("b"), ks("Cancel"), KILN_UI_BUTTON_SECONDARY, 0, flags, err); break;
                case kDestructive: w->button(ks("b"), ks("Remove pin"), KILN_UI_BUTTON_DESTRUCTIVE, 0, flags, err); break;
                case kToggleOff:
                case kToggleOn:
                    toggles[ri][c] = r.kind == kToggleOn;
                    w->toggle(ks("t"), KilnStr{nullptr, 0}, &toggles[ri][c], flags, err);
                    break;
                case kCheckClear:
                case kCheckOn:
                    toggles[ri][c] = r.kind == kCheckOn;
                    w->check(ks("c"), ks("Show pins"), &toggles[ri][c], flags, err);
                    break;
                case kSlider: w->slider(ks("s"), KilnStr{nullptr, 0}, &slider_v, 20, 300, 10, ks("%.0f m"), flags, err); break;
                case kDropClosed:
                case kDropOpen: w->dropdown(ks("d"), KilnStr{nullptr, 0}, &drop_i, choices, 2, flags, err); break;
                case kField: w->text_field(ks("f"), KilnStr{nullptr, 0}, field_txt[c], sizeof field_txt[c], ks("Name"), flags, err); break;
                case kSearch: w->search(ks("q"), search_txt[c], sizeof search_txt[c], ks("Search"), flags | KILN_UI_W_NO_FIND_KEYS, err); break;
                case kTabs: {
                    int32_t sel = 0;
                    w->tabs(ks("tabs"), tabs, 2, &sel, flags, err);
                    break;
                }
                case kListRow: {  // lane B2's row; a row fills its width, so it gets the plate's 215 x 46 box
                    KilnUiRow row{};
                    row.size = sizeof row;
                    row.title = ks("Cinderwatch");
                    row.row_flags = KILN_UI_ROW_CHEVRON | KILN_UI_ROW_SMALL_ICON;
                    row.error = err;
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    const float rw = 215 * s, rhh = 46 * s, ry = c == 5 ? p.y : y + (rh - rhh) * 0.5f;
                    w->place(cx0 + (col_w - rw) * 0.5f, ry, cx0 + (col_w + rw) * 0.5f, ry + rhh);
                    w->list_row(ks("r"), &row, flags);
                    break;
                }
                case kCard: {
                    KilnUiCard card{};
                    card.size = sizeof card;
                    card.caption = ks("World");
                    card.title = ks("Embervale");
                    card.error = err;
                    w->card(ks("card"), &card, flags);
                    break;
                }
                case kTooltip:
                    w->info_tip(ks(c == 5 ? "Invalid radius" : "Track this offering"), flags | KILN_UI_W_INLINE, err);
                    break;
                case kScrollbar: {  // lane B2's rail and thumb; here the game's art as the plate shows it
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    const float rw = 28 * s, rhh = 73 * s;
                    const uint32_t tint = 0xffffff00u | (c == 4 ? 0x7au : 0xffu);
                    nine(KILN_UI_ART_SCROLL_TRACK, p.x, p.y, p.x + rw, p.y + rhh, tint, 0, KILN_UI_NINE_STRETCH, KILN_UI_LAYER_WINDOW);
                    nine(KILN_UI_ART_SCROLL_THUMB, p.x + s, p.y + rhh * 0.1f, p.x + rw - s, p.y + rhh * 0.54f, tint, 0, KILN_UI_NINE_STRETCH,
                         KILN_UI_LAYER_WINDOW);
                    ImGui::Dummy(ImVec2(rw, rhh));
                    if (c == 3) w->focus_ring(p.x, p.y, p.x + rw, p.y + rhh);
                    measured = false;
                    sizes[ri][c][0] = rw, sizes[ri][c][1] = rhh + (c == 5 ? (2 + 5 + 16 * 1.2f) * s : 0);
                    if (c == 5) {
                        d->AddRect(ImVec2(p.x - 2 * s, p.y - 2 * s), ImVec2(p.x + rw + 2 * s, p.y + rhh + 2 * s), IM_COL32(0xff, 0x9c, 0x99, 0xff), 0, 0, s);
                        draw(KILN_TEXT_STYLE_UI_SECONDARY, p.x + rw * 0.5f, p.y + rhh + 7 * s, "! List unavailable", KILN_RENDER_TEXT_CENTER_X, 16);
                    }
                    break;
                }
                case kBadge:
                    w->badge(ks(c == 5 ? "Failed" : "Ready"), c == 5 ? KILN_UI_TONE_BAD : KILN_UI_TONE_OK, flags);
                    break;
                case kProgress: w->meter(ks("m"), 0.5f, ks(c == 5 ? "Paused" : "3 / 6"), flags, err); break;
                case kSlot: w->item_slot(ks("slot"), 0, 0x78a1dbffu, flags, err); break;
            }
            kui::widgets_specimen(kui::Specimen::None, false);
            if (measured) {
                KilnUiWidgetState st{};
                st.size = sizeof st;
                if (w->state(&st) == KILN_OK && st.x1 > st.x0) {
                    float hgt = st.y1 - st.y0;
                    if (c == 5 && r.kind != kBadge) hgt += (2 + 5 + 16 * 1.2f) * s;
                    if (r.kind == kTooltip) hgt += 7 * s;
                    sizes[ri][c][0] = st.x1 - st.x0;
                    sizes[ri][c][1] = hgt;
                }
            }
            ImGui::PopID();
        }
        y += rh;
        ++ri;
    }
    y += 12 * s;
    fill(x0, y, x1, y + s, 0x9f8a69ffu);
    draw(KILN_TEXT_STYLE_UI_SECONDARY, x0, y + 20 * s,
         "Gold marks focus. A red edge and a message mark validation errors. Passive components inherit their owner\xe2\x80\x99s state.", 0, 20);
    ImGui::End();
}

// The `hints` scene: kiln.ui.widgets' key hints for the keyboard and the three pad families (the hint bar's pieces,
// plate 12's footer), with the game's glyphs where the game data has them (else the drawn fallback).
void scene_hints() {
    const float s = S();
    const KilnUiWidgetsApi* w = W();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(kui::g_w, kui::g_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(60 * s, 60 * s));
    ImGui::Begin("hints", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    const struct {
        uint32_t device, glyphs;
        const char* name;
    } rows[] = {{KILN_UI_DEVICE_KEYBOARD, KILN_UI_PAD_GLYPHS_XBOX, "Keyboard and mouse"},
                {KILN_UI_DEVICE_GAMEPAD, KILN_UI_PAD_GLYPHS_XBOX, "Xbox"},
                {KILN_UI_DEVICE_GAMEPAD, KILN_UI_PAD_GLYPHS_PLAYSTATION, "PlayStation"},
                {KILN_UI_DEVICE_GAMEPAD, KILN_UI_PAD_GLYPHS_SWITCH, "Switch"}};
    const KilnUiHint bar[] = {{KILN_UI_HINT_CONFIRM, 0, ks("Select"), {}}, {KILN_UI_HINT_BACK, 0, ks("Back"), {}},
                              {KILN_UI_HINT_SEARCH, 0, ks("Search"), {}},  {KILN_UI_HINT_ALT, 0, ks("Settings"), ks("S")},
                              {KILN_UI_HINT_PREV, 0, ks("Section"), {}},   {KILN_UI_HINT_SCROLL, 0, ks("Scroll"), {}}};
    for (const auto& r : rows) {
        kui::g_harness_input.device = r.device;
        kui::g_harness_input.glyphs = r.glyphs;
        w->divider(ks(r.name), KilnStr{nullptr, 0});
        w->hint_bar(bar, sizeof bar / sizeof bar[0]);
        ImGui::Dummy(ImVec2(0, 24 * s));
    }
    kui::g_harness_input = kui::wstate::snapshot(nullptr, KILN_UI_PAD_GLYPHS_AUTO);
    ImGui::End();
}
