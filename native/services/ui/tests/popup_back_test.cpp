// SPDX-License-Identifier: MIT
// One press of Esc / B, one effect, when Dear ImGui closed one of its own pop-ups with it (popup_back.h, GitHub kiln#182),
// on a headless Dear ImGui context under ASan/UBSan, with the navigation flags kiln.ui sets (keyboard and gamepad) and the
// frame order build_frame keeps (popups_open, NewFrame, keep_popup_press, then the readers). Read as Kiln.Ui reads them
// (kiln.ui's key_pressed slot, with and without a claim): with nothing open Esc and B reach the readers (the Kiln menu
// closes on them); a combo's list open: ImGui closes it and the readers see no press, the next press is theirs; the same
// for B; a modal pop-up ImGui does not close: the press is the readers' (the modal's own Back answers it); the press that
// only clears the focus or leaves a child window locks nothing.
#include "../draw_slots.h"
#include "../popup_back.h"
#include <cstdio>
#include <cstring>

namespace kui {
bool drawing = false;
bool in_frame() { return drawing; }
void style_push(uint32_t) {}
void style_pop() {}
bool style_push_font(uint32_t) { return false; }
void image_draw(KilnHandle, float, float) {}
bool image_button(const char*, KilnHandle, float, float) { return false; }
}  // namespace kui

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_fail;                                                   \
        }                                                               \
    } while (0)

// What one overlay frame's readers saw after NewFrame (kiln.ui's key_pressed slot as UiDraw.KeyPressed calls it).
struct Seen {
    bool kept = false;       // keep_popup_press locked the press
    bool esc = false, b = false;
    bool esc_claim = false;  // a claimant's Escape (UiDraw.KeyPressed(Escape, claim: true), e.g. the link prompt)
    int open = 0;            // ImGui's open pop-ups after the frame
};

enum class Open { none, list, modal };

// One frame the way build_frame runs it: the Kiln menu's window with a row and a combo; `open` opens a list (a combo's) or a
// modal question this frame; `child`: the row is inside a child window (a page's scrolling region); `focus`: the keyboard
// and controller focus is asked for the row (it lands at the next frame's start).
static Seen frame(Open open = Open::none, bool child = false, bool claim = false, bool focus = false) {
    Seen s;
    ImGui::GetIO().DeltaTime = 1.0f / 60;
    const int before = kui::back::popups_open();
    ImGui::NewFrame();
    s.kept = kui::back::keep_popup_press(before);
    kui::drawing = true;
    if (claim) s.esc_claim = kui_draw::t_key_pressed(KILN_UI_KEY_ESCAPE, KILN_UI_KEYQ_CLAIM);
    s.esc = kui_draw::t_key_pressed(KILN_UI_KEY_ESCAPE, 0);
    s.b = kui_draw::t_key_pressed(KILN_UI_KEY_GAMEPAD_B, 0);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(600, 400));
    ImGui::Begin("Kiln###kiln.shell", nullptr, ImGuiWindowFlags_NoSavedSettings);
    if (child) ImGui::BeginChild("page", ImVec2(300, 200));
    if (focus) ImGui::SetKeyboardFocusHere();
    ImGui::Button("row");
    if (child) ImGui::EndChild();
    if (open == Open::list) ImGui::OpenPopup("##ComboList");
    if (open == Open::modal) ImGui::OpenPopup("Disable?");
    if (ImGui::BeginPopup("##ComboList")) {
        ImGui::Selectable("Auto");
        ImGui::Selectable("Xbox");
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Disable?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Switch it off?");
        ImGui::EndPopup();
    }
    ImGui::End();
    kui::drawing = false;
    ImGui::Render();
    s.open = kui::back::popups_open();
    return s;
}

// One press: down for a frame (what it saw), then up for a frame.
static Seen press(ImGuiKey key, Open open = Open::none, bool child = false, bool claim = false) {
    ImGui::GetIO().AddKeyEvent(key, true);
    const Seen s = frame(open, child, claim);
    ImGui::GetIO().AddKeyEvent(key, false);
    frame(Open::none, child);
    return s;
}

static void open_list() {
    frame(Open::list);
    frame();
    CHECK(kui::back::popups_open() == 1);
}

int main() {
    // outside any context: nothing open, nothing locked
    CHECK(kui::back::popups_open() == 0);
    CHECK(!kui::back::keep_popup_press(1));

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;  // as kiln.ui (ui.cpp)
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;                                         // as feed_pad (input.cpp)
    unsigned char* pixels = nullptr;
    int fw = 0, fh = 0;
    io.Fonts->AddFontDefault();
    io.Fonts->GetTexDataAsRGBA32(&pixels, &fw, &fh);
    frame();
    frame();

    // nothing open: Esc and B reach every reader (the Kiln menu closes on them)
    Seen s = press(ImGuiKey_Escape);
    CHECK(!s.kept && s.esc && !s.b);
    s = press(ImGuiKey_GamepadFaceRight);
    CHECK(!s.kept && s.b && !s.esc);

    // a combo's list open: Esc closes the list only; the readers see no press (the menu stays), then the next press is theirs
    open_list();
    s = press(ImGuiKey_Escape, Open::none, false, true);
    CHECK(s.kept);
    CHECK(s.open == 0);
    CHECK(!s.esc && !s.b);
    CHECK(!s.esc_claim);  // locked for a claimant too
    s = press(ImGuiKey_Escape);
    CHECK(!s.kept && s.esc);

    // the same with the controller's B
    open_list();
    s = press(ImGuiKey_GamepadFaceRight);
    CHECK(s.kept);
    CHECK(s.open == 0);
    CHECK(!s.b && !s.esc);
    s = press(ImGuiKey_GamepadFaceRight);
    CHECK(!s.kept && s.b);

    // the focus in a child window (a page's scrolling region): ImGui leaves the child, nothing is locked, the press is Back
    frame(Open::none, true, false, true);
    frame(Open::none, true);
    CHECK(GImGui->NavWindow && (GImGui->NavWindow->Flags & ImGuiWindowFlags_ChildWindow));
    s = press(ImGuiKey_GamepadFaceRight, Open::none, true);
    CHECK(!s.kept && s.b);
    s = press(ImGuiKey_Escape, Open::none, true);
    CHECK(!s.kept && s.esc);

    // a modal question: ImGui does not close it, so the press is the readers' (the question's own Back answers it)
    frame(Open::modal);
    frame();
    CHECK(kui::back::popups_open() == 1);
    s = press(ImGuiKey_Escape);
    CHECK(!s.kept && s.esc);
    CHECK(s.open == 1);

    ImGui::DestroyContext();
    std::printf("popup_back: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
