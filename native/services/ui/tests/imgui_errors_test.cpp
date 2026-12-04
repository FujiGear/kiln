// SPDX-License-Identifier: MIT
// Dear ImGui errors in kiln.ui (0.2.0-dev.32.17, imgui_errors.h, kiln_imconfig.h) on a headless Dear ImGui context built
// with Kiln's configuration (IMGUI_USER_CONFIG="kiln_imconfig.h"), under ASan/UBSan; no game, GPU or Wine.
//  - The owner's Shaper case: a mod's SetCursorPos with no item after it, inside a window Kiln began: no box (no error
//    tooltip), one kiln.log line naming the mod and the window, the frame goes on; the next frames' same mistake adds no
//    line.
//  - A mod's Begin with no End, and its colour / spacing pushes (slots and raw), group, ID and tree left open: each logged
//    once and named, ended at the end of its draw scope (Kiln's window is the current one again, the slots' counters
//    match ImGui's stacks), and ImGui's stacks are balanced at the next frame.
//  - An End or EndChild too many: refused (Kiln's window is not ended), logged once.
//  - Kiln's own table and tab bar around a mod's drawing stay open (ImGui's ErrorRecoveryTryToRecoverState would end them).
//  - A hard IM_ASSERT (a broken rule inside ImGui): logged with its expression, no abort; IM_DEBUG_BREAK: the break hook,
//    no SIGTRAP.
//  - The mod authors' setting: "show" shows ImGui's tooltip, "break" calls the break hook once per new error; kiln.json
//    and KILN_IMGUI_ERRORS parsing (imgui_errors_setting.h).
//  - Nested scopes (a native subscriber around a mod), unknown owners, tokens of an ended scope or another frame.
// Built with -DIMERR_BASE (imgui_errors_test.sh's control): the same mistake with ImGui's defaults and NDEBUG, the
// configuration of 0.2.0-dev.32.16, must show the box, so this test can see one.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifndef IMERR_BASE
#include "../draw_slots.h"
#include "../imgui_errors_setting.h"

namespace kui {
bool drawing = false;
bool in_frame() { return drawing; }
void style_push(uint32_t) {}
void style_pop() {}
bool style_push_font(uint32_t) { return false; }
void image_draw(KilnHandle, float, float) {}
bool image_button(const char*, KilnHandle, float, float) { return false; }
}  // namespace kui
namespace imerr = kui::imerr;
#else
#include "imgui.h"
#include "imgui_internal.h"
#endif

[[maybe_unused]] static int g_fail = 0, g_checks = 0;  // the control (IMERR_BASE) counts nothing
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_fail;                                                   \
        }                                                               \
    } while (0)

static void setup() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720);
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
}

// The error tooltip ("MESSAGE FROM DEAR IMGUI", the box players saw) drawn in the frame that just ended.
static bool box_shown() {
    ImGuiWindow* w = ImGui::FindWindowByName("##Tooltip_Error");
    return w && (w->Active || w->WasActive) && w->LastFrameActive == ImGui::GetFrameCount();
}

#ifdef IMERR_BASE
// ---- the control: ImGui's defaults, NDEBUG (assert compiled out), as kiln.ui was up to 0.2.0-dev.32.16 ----
int main() {
    setup();
    ImGui::GetIO().DeltaTime = 1.0f / 60;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowSize(ImVec2(300, 200));
    ImGui::Begin("Kiln window");
    ImGui::TextUnformatted("a mod's line");
    ImGui::SetCursorPos(ImVec2(10, 500));  // the Shaper's mistake: no item after it
    ImGui::End();
    ImGui::Render();
    const bool box = box_shown();
    std::printf("control (0.2.0-dev.32.16's configuration): the error box %s\n", box ? "shows" : "does not show");
    ImGui::DestroyContext();
    return box ? 0 : 1;  // 0: the box shows, as players saw it
}
#else

// ---- Kiln's configuration ----
static std::vector<std::string> g_lines;
static int g_breaks = 0;
static void sink_log(const char* line) {
    g_lines.emplace_back(line);
    std::printf("  log: %s\n", line);
}
static bool sink_name(uint64_t owner, char* buf, size_t cap) {
    const char* name = owner == 7 ? "mod:test" : owner == 8 ? "mod:other" : owner == 3 ? "kiln-host" : nullptr;
    if (!name) return false;
    std::snprintf(buf, cap, "%s", name);
    return true;
}
static void sink_break() { ++g_breaks; }
// ui.cpp's scope hooks without kiln.ui.widgets (widgets_core.cpp is not in this test): the slots' pushes
static void hook_save(uint64_t* extra) {
    const kui_draw::PushDepths d = kui_draw::push_depths();
    std::memcpy(extra, static_cast<const void*>(&d), sizeof d);
}
static void hook_unwind(const uint64_t* extra, const ImGuiErrorRecoveryState& at) {
    kui_draw::PushDepths d;
    std::memcpy(static_cast<void*>(&d), extra, sizeof d);
    kui_draw::unwind_pushes_to(d, &at);
}

static void install(imerr::Mode mode) {
    imerr::install(mode, imerr::Sinks{&sink_log, &sink_name, &sink_break}, imerr::ScopeHooks{&hook_save, &hook_unwind});
    imerr::configure(*ImGui::GetCurrentContext());
    imerr::reset_for_tests();
    g_lines.clear();
    g_breaks = 0;
}

static KilnStr S(const char* s) { return KilnStr{s, std::strlen(s)}; }
static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static int lines_with(const char* part) {
    int n = 0;
    for (const auto& l : g_lines) n += has(l, part) ? 1 : 0;
    return n;
}

struct Stacks {
    int windows, colors, vars, groups, ids, fonts;
};
static Stacks stacks() {
    const ImGuiContext& g = *GImGui;
    return {g.CurrentWindowStack.Size, g.ColorStack.Size, g.StyleVarStack.Size, g.GroupStack.Size,
            g.CurrentWindow ? g.CurrentWindow->IDStack.Size : -1, g.FontStack.Size};
}
static bool same(const Stacks& a, const Stacks& b) {
    return a.windows == b.windows && a.colors == b.colors && a.vars == b.vars && a.groups == b.groups && a.ids == b.ids &&
           a.fonts == b.fonts;
}

static void begin_frame() {
    ImGui::GetIO().DeltaTime = 1.0f / 60;
    ImGui::NewFrame();
    kui::drawing = true;
}
// ui.cpp's frame end: the slots' leftovers, the scopes, then ImGui's own end
static void end_frame() {
    kui_draw::v3_frame_end();
    imerr::scopes_clear();
    kui::drawing = false;
    ImGui::Render();
}
// Kiln's window around a mod's drawing (Kiln.Ui's DrawWindow: window_begin, the mod's callback in its scope, window_end)
static void kiln_window(uint64_t owner, void (*draw)(), const char* title = "Kiln window") {
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowSize(ImVec2(300, 200));
    kui_draw::t_begin(S(title), nullptr, 0);
    const uint64_t scope = imerr::scope_begin(owner);
    draw();
    imerr::scope_end(scope);
    kui_draw::t_end();
}

static void test_set_cursor_pos() {
    std::printf("SetCursorPos with no item after it (the Shaper's play test)\n");
    install(imerr::Mode::Log);
    for (int frame = 0; frame < 3; ++frame) {
        begin_frame();
        const Stacks before = stacks();
        kiln_window(7, [] {
            kui_draw::t_text(S("a mod's line"));
            kui_draw::t_set_cursor_pos(10, 500);
        });
        CHECK(same(stacks(), before));
        end_frame();
        CHECK(!box_shown());
        CHECK(ImGui::GetDrawData() && ImGui::GetDrawData()->Valid);  // the frame went on
    }
    CHECK(g_lines.size() == 1);
    if (!g_lines.empty()) {
        const std::string& l = g_lines[0];
        CHECK(has(l, "mod:test"));
        CHECK(has(l, "window \"Kiln window\""));
        CHECK(has(l, "SetCursorPos"));
        CHECK(has(l, "[imgui.cpp:"));
        CHECK(has(l, "imguiErrors"));
    }
    CHECK(imerr::hits() == 3);  // every frame's mistake counted, one line
}

static void test_callers_set_cursor_pos() {
    std::printf("the caller's SetCursorPos before a mod's callback that draws nothing stays the caller's\n");
    install(imerr::Mode::Log);
    begin_frame();
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowSize(ImVec2(300, 200));
    kui_draw::t_begin(S("Kiln window"), nullptr, 0);
    kui_draw::t_text(S("Kiln's line"));
    kui_draw::t_set_cursor_pos(10, 500);  // Kiln's own
    const uint64_t scope = imerr::scope_begin(8);  // a mod's callback that only answers (a HUD line's text, a tint)
    imerr::scope_end(scope);
    CHECK(GImGui->CurrentWindow->DC.IsSetPos);  // still the caller's to follow with an item
    kui_draw::t_text(S("Kiln's next line"));
    kui_draw::t_end();
    end_frame();
    CHECK(lines_with("mod:other") == 0);
    CHECK(g_lines.empty());
}

static void test_unbalanced() {
    std::printf("a mod's Begin with no End, pushes, group, ID and tree left open\n");
    install(imerr::Mode::Log);
    for (int frame = 0; frame < 2; ++frame) {
        begin_frame();
        const Stacks before = stacks();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(300, 200));
        kui_draw::t_begin(S("Kiln window"), nullptr, 0);
        ImGuiWindow* kiln = ImGui::GetCurrentWindow();
        const Stacks inside = stacks();
        const kui_draw::PushDepths depths = kui_draw::push_depths();
        const uint64_t scope = imerr::scope_begin(7);
        // the mod's drawing
        kui_draw::t_push_color(KILN_UI_COLOR_TEXT, 0xFF0000FF);
        kui_draw::t_push_var(KILN_UI_VAR_ITEM_SPACING, 2, 2);
        kui_draw::t_begin(S("Mod window"), nullptr, 0);
        kui_draw::t_text(S("in the mod's window"));
        kui_draw::t_push_color(KILN_UI_COLOR_BUTTON, 0x00FF00FF);
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(1, 2, 3, 255));  // raw, not a slot: ImGui's recovery
        ImGui::BeginGroup();
        kui_draw::t_push_id(S("row"));
        kui_draw::t_tree_node(S("node"));
        imerr::scope_end(scope);
        CHECK(ImGui::GetCurrentWindow() == kiln);  // Kiln's window is the current one again
        CHECK(same(stacks(), inside));
        const kui_draw::PushDepths after = kui_draw::push_depths();
        CHECK(after.color == depths.color && after.var == depths.var);
        kui_draw::t_end();
        CHECK(same(stacks(), before));
        end_frame();
        CHECK(!box_shown());
    }
    begin_frame();
    const ImGuiContext& g = *GImGui;
    CHECK(g.CurrentWindowStack.Size == 1);  // balanced at the next frame
    CHECK(g.ColorStack.Size == 0 && g.StyleVarStack.Size == 0 && g.GroupStack.Size == 0);
    end_frame();
    CHECK(lines_with("Missing End()") == 1);
    CHECK(lines_with("window \"Mod window\"") >= 1);
    for (const auto& l : g_lines) CHECK(has(l, "mod:test"));
    CHECK(lines_with("Missing PopStyleColor()") == 0 || lines_with("Missing PopStyleColor()") == 1);
    CHECK(lines_with("too many") == 0);  // no pop past what the mod pushed
}

static void test_end_too_many() {
    std::printf("an End and an EndChild too many\n");
    install(imerr::Mode::Log);
    for (int frame = 0; frame < 2; ++frame) {
        begin_frame();
        kiln_window(7, [] {
            kui_draw::t_text(S("a line"));
            kui_draw::t_end();
            kui_draw::t_end_child();
            kui_draw::t_text(S("still in Kiln's window"));
        });
        CHECK(GImGui->CurrentWindowStack.Size == 1);
        end_frame();
        CHECK(!box_shown());
    }
    CHECK(g_lines.size() == 2);
    CHECK(lines_with("End() with no Begin() of its own") == 1);
    CHECK(lines_with("EndChild() with no BeginChild() open") == 1);
    // the mod's own child window ends with its EndChild
    begin_frame();
    kiln_window(7, [] {
        kui_draw::t_begin_child(S("c"), 100, 50, 0);
        kui_draw::t_end_child();
    });
    end_frame();
    CHECK(g_lines.size() == 2);
}

static void test_kiln_table_and_tab_bar_stay() {
    std::printf("Kiln's table and tab bar around a mod's drawing stay open\n");
    install(imerr::Mode::Log);
    int tables = 0, bars = 0;
    for (int frame = 0; frame < 3; ++frame) {
        begin_frame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(300, 200));
        kui_draw::t_begin(S("Kiln window"), nullptr, 0);
        if (ImGui::BeginTabBar("kiln tabs")) {
            ImGuiTabBar* bar = GImGui->CurrentTabBar;
            const uint64_t scope = imerr::scope_begin(7);
            kui_draw::t_text(S("the mod's line"));
            imerr::scope_end(scope);
            CHECK(GImGui->CurrentTabBar == bar);
            ImGui::EndTabBar();
            ++bars;
        }
        if (ImGui::BeginTable("kiln table", 2)) {
            ImGui::TableNextColumn();
            ImGuiTable* table = GImGui->CurrentTable;
            const uint64_t scope = imerr::scope_begin(7);
            kui_draw::t_text(S("the mod's cell"));
            imerr::scope_end(scope);
            CHECK(GImGui->CurrentTable == table);
            ImGui::TableNextColumn();
            ImGui::EndTable();
            ++tables;
        }
        kui_draw::t_end();
        end_frame();
    }
    CHECK(bars > 0 && tables > 0);
    CHECK(g_lines.empty());
    // a table the mod began and left open is ended (and named)
    static int mod_tables = 0;
    for (int frame = 0; frame < 3; ++frame) {
        begin_frame();
        kiln_window(7, [] {
            if (ImGui::BeginTable("mod table", 2)) {
                ++mod_tables;
                ImGui::TableNextColumn();
                kui_draw::t_text(S("x"));
            }
        });
        end_frame();
        CHECK(!box_shown());
    }
    CHECK(mod_tables > 0);
    CHECK(lines_with("Missing EndTable()") == 1);
}

static void test_disabled_recovery() {
    std::printf("disabled recovery preserves the caller's alpha, item flags and tooltip override\n");
    // Both values of BeginDisabled, nested disabled blocks, and an item flag above the block. Repeat inside an owned
    // window too: End() runs ImGui's own recovery, so the block must be repaired before handing that window to End().
    for (bool nested_window : {false, true}) for (bool disabled : {false, true}) for (bool flag : {false, true}) {
        install(imerr::Mode::Log);
        begin_frame();
        ImGui::Begin("Kiln disabled host");
        const float alpha = ImGui::GetStyle().Alpha;
        const int items = GImGui->ItemFlagsStack.Size;
        const int depth = GImGui->DisabledStackSize;
        const uint64_t scope = imerr::scope_begin(7);
        if (nested_window) ImGui::Begin("Mod disabled window");
        ImGui::BeginDisabled(disabled);
        ImGui::BeginDisabled(false);
        if (flag) ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        imerr::scope_end(scope);
        CHECK(GImGui->CurrentWindow->Name && std::strcmp(GImGui->CurrentWindow->Name, "Kiln disabled host") == 0);
        CHECK(ImGui::GetStyle().Alpha == alpha);
        CHECK(GImGui->ItemFlagsStack.Size == items);
        CHECK(GImGui->DisabledStackSize == depth);
        CHECK(GImGui->CurrentItemFlags == GImGui->ItemFlagsStack.back());
        ImGui::End();
        end_frame();
        // Isolate cases on the red run: the old recovery incorrectly leaves alpha at zero / the disabled value.
        ImGui::GetStyle().Alpha = alpha;
    }
    install(imerr::Mode::Log);
    begin_frame();
    ImGui::Begin("Kiln disabled host");
    ImGui::BeginDisabled(true);
    ImGui::BeginTooltip();  // ImGui internally re-enables tooltips inside disabled blocks
    CHECK(GImGui->CurrentWindowStack.back().DisabledOverrideReenable);
    const float alpha = ImGui::GetStyle().Alpha;
    const uint64_t scope = imerr::scope_begin(7);
    ImGui::BeginDisabled(false);
    imerr::scope_end(scope);
    CHECK(GImGui->CurrentWindowStack.back().DisabledOverrideReenable);
    CHECK(ImGui::GetStyle().Alpha == alpha);
    ImGui::EndTooltip();
    CHECK((GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0);
    ImGui::EndDisabled();
    CHECK(GImGui->DisabledStackSize == 0);
    CHECK(ImGui::GetStyle().Alpha == alpha);
    ImGui::End();
    end_frame();
}

static void test_hard_assert_and_break() {
    std::printf("a hard IM_ASSERT and IM_DEBUG_BREAK\n");
    install(imerr::Mode::Log);
    begin_frame();
    kiln_window(8, [] {
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always | ImGuiCond_Once);  // IM_ASSERT: one condition only
        kui_draw::t_begin(S("Mod window"), nullptr, 0);
        kui_draw::t_end();
    });
    GImGui->DebugBreakInWindow = ImHashStr("Breaky");
    ImGui::Begin("Breaky");
    ImGui::End();
    GImGui->DebugBreakInWindow = 0;
    end_frame();
    CHECK(lines_with("IM_ASSERT(cond == 0 || ImIsPowerOfTwo(cond))") >= 1);  // SetNextWindowPos, then Begin's SetWindowPos
    CHECK(lines_with("mod:other") == lines_with("IM_ASSERT(cond == 0 || ImIsPowerOfTwo(cond))"));
    CHECK(lines_with("debug break") == 1);
    CHECK(g_breaks == 1);  // IM_DEBUG_BREAK's request reached the hook (a breakpoint only with a debugger), no SIGTRAP
}

static void test_show_and_break_modes() {
    std::printf("the mod authors' setting: show, break\n");
    install(imerr::Mode::Show);
    begin_frame();
    kiln_window(7, [] { kui_draw::t_set_cursor_pos(10, 500); });
    end_frame();
    CHECK(box_shown());
    CHECK(g_lines.size() == 1 && has(g_lines[0], "shown in the game"));
    CHECK(g_breaks == 0);

    install(imerr::Mode::Break);
    for (int frame = 0; frame < 2; ++frame) {
        begin_frame();
        kiln_window(7, [] { kui_draw::t_set_cursor_pos(10, 500); });
        kiln_window(8, [] { kui_draw::t_set_cursor_pos(10, 500); }, "Other window");
        end_frame();
        CHECK(box_shown());
    }
    CHECK(g_lines.size() == 2);
    CHECK(g_breaks == 2);  // once per newly logged error (two owners), not every frame
    install(imerr::Mode::Log);
    begin_frame();
    end_frame();
}

static void test_scopes() {
    std::printf("nested scopes, owners, tokens\n");
    install(imerr::Mode::Log);
    begin_frame();
    CHECK(imerr::current_owner() == 0);
    const uint64_t host = imerr::scope_begin(3);  // a native subscriber
    const uint64_t mod = imerr::scope_begin(7);   // a mod inside it
    CHECK(host && mod && host != mod);
    CHECK(imerr::current_owner() == 7);
    imerr::scope_end(mod);
    CHECK(imerr::current_owner() == 3);
    imerr::scope_end(mod);  // ended already: nothing
    CHECK(imerr::scope_depth() == 1);
    const uint64_t inner = imerr::scope_begin(99);  // no name for it
    ImGui::Begin("Host window");
    imerr::scope_end(host);  // ends the inner one too, innermost first
    CHECK(imerr::scope_depth() == 0);
    CHECK(lines_with("owner 99") == 1);
    CHECK(GImGui->CurrentWindowStack.Size == 1);
    imerr::scope_end(inner);  // ended with the host's: nothing
    imerr::scope_end(0);
    const uint64_t left = imerr::scope_begin(7);  // never ended: dropped at the frame's end
    CHECK(left != 0);
    end_frame();
    CHECK(imerr::scope_depth() == 0);
    begin_frame();
    imerr::scope_end(left);  // another frame's token: nothing
    CHECK(imerr::scope_depth() == 0);
    end_frame();
    // outside a frame: no scope
    CHECK(imerr::scope_begin(7) == 0);
    // deep nesting has no limit
    begin_frame();
    std::vector<uint64_t> tokens;
    for (int i = 0; i < 200; ++i) tokens.push_back(imerr::scope_begin(7));
    for (const uint64_t t : tokens) CHECK(t != 0);
    CHECK(imerr::scope_depth() == 200);
    imerr::scope_end(tokens.front());
    CHECK(imerr::scope_depth() == 0);
    end_frame();
}

static void test_setting() {
    std::printf("kiln.json \"ui\": {\"imguiErrors\"} and KILN_IMGUI_ERRORS\n");
    using M = imerr::Mode;
    CHECK(kui::imgui_errors_setting("") == M::Log);
    CHECK(kui::imgui_errors_setting("not json") == M::Log);
    CHECK(kui::imgui_errors_setting(R"({"ui": {}})") == M::Log);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "show"}})") == M::Show);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "break"}})") == M::Break);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "log"}})") == M::Log);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "Show"}})") == M::Log);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": true}})") == M::Log);
    CHECK(kui::imgui_errors_setting("// a comment\n{\"ui\": {\"imguiErrors\": \"show\"}}") == M::Show);
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "show"}})", "log") == M::Log);    // the variable wins
    CHECK(kui::imgui_errors_setting(R"({"ui": {"imguiErrors": "show"}})", "nope") == M::Show);  // unless not a value
    CHECK(kui::imgui_errors_setting("", "break") == M::Break);
}

int main() {
    setup();
    test_set_cursor_pos();
    test_callers_set_cursor_pos();
    test_unbalanced();
    test_end_too_many();
    test_kiln_table_and_tab_bar_stay();
    test_disabled_recovery();
    test_hard_assert_and_break();
    test_show_and_break_modes();
    test_scopes();
    test_setting();
    ImGui::DestroyContext();
    std::printf("imgui_errors: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
#endif
