// SPDX-License-Identifier: MIT
// Host test of process_windows.h: the kiln.log line at the first wheel turn the game gets in play names the foreground
// window and the game process's other top-level windows (class and client size, never a title), so a support report
// shows whether a mod that reads the wheel with its own low-level mouse hook (Advanced Terrain Edit) can have picked a
// window other than the game's.
#include "../process_windows.h"

#include <cstdio>
#include <string>

using namespace kui::procwin;

namespace {
int g_fails = 0, g_checks = 0;
void check(bool ok, const char* what, const std::string& got) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) std::printf("  got: %s\n", got.c_str());
    ++g_checks;
    if (!ok) ++g_fails;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

Window win(const char* cls, bool shown, int w, int h, bool game = false) {
    Window x;
    x.cls = cls;
    x.shown = shown;
    x.w = w;
    x.h = h;
    x.game = game;
    return x;
}

void only_the_game() {
    const auto s = describe({win("Enshrouded", true, 2560, 1440, true)}, Foreground::Game, "");
    check(has(s, "the foreground window: the game window;") && has(s, "no other shown top-level window") &&
              !has(s, "hidden") && !has(s, "Enshrouded"),
          "only the game window: foreground is the game, no other shown window, the game's own class is not listed", s);
    check(has(s, "; the game window's client size: 2560x1440;") && !has(s, "not shown"),
          "the game window's own client size is named (a mod that picks the largest shown window compares against it)", s);
    const auto hid = describe({win("Enshrouded", false, 800, 600, true)}, Foreground::Other, "");
    check(has(hid, "; the game window's client size: 800x600 (not shown);"), "a game window that is not shown is said", hid);
}

void ate_windows_and_hidden_ones() {
    const auto s = describe({win("Enshrouded", true, 2560, 1440, true), win("AdvancedTerrainEditOverlay", true, 2560, 1440),
                             win("AdvancedTerrainEditWnd", true, 480, 720), win("IME", false, 0, 0), win("IME", false, 0, 0),
                             win("MSCTFIME UI", false, 0, 0)},
                            Foreground::Game, "");
    check(has(s, "other shown top-level windows of the game's process: AdvancedTerrainEditOverlay 2560x1440, "
                 "AdvancedTerrainEditWnd 480x720"),
          "shown windows of other modules: class and client size, in the order found", s);
    check(has(s, "; 3 hidden (IME x2, MSCTFIME UI)"), "hidden windows: counted, classes sorted, repeats counted", s);
    check(has(s, "Advanced Terrain Edit's Q + wheel"), "the line says which kind of mod it is for", s);
}

void foreground_elsewhere() {
    auto s = describe({win("Enshrouded", true, 1920, 1080, true), win("KilnProgressWindow", true, 420, 120)},
                      Foreground::Process, "KilnProgressWindow");
    check(has(s, "the foreground window: another window of the game's process (KilnProgressWindow)"),
          "the foreground is another window of the process: named by class", s);
    s = describe({win("Enshrouded", true, 1920, 1080, true)}, Foreground::Other, "");
    check(has(s, "the foreground window: a window of another program"), "the foreground is another program's window", s);
    s = describe({win("Enshrouded", true, 1920, 1080, true)}, Foreground::None, "");
    check(has(s, "the foreground window: none"), "no foreground window", s);
}

void odd_inputs() {
    const auto s = describe({win("Bad\nClass", true, 10, 10), win("", false, 0, 0)}, Foreground::Game, "");
    check(has(s, "Bad?Class 10x10") && !has(s, "\n"), "a control character in a class name keeps the line one line", s);
    check(has(s, "1 hidden ((no class name))"), "an empty class name is named as such", s);
    check(has(s, "the game window is not among the process's top-level windows"), "the game window missing from the list is said", s);
}
}  // namespace

int main() {
    only_the_game();
    ate_windows_and_hidden_ones();
    foreground_elsewhere();
    odd_inputs();
    std::printf("%d of %d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails ? 1 : 0;
}
