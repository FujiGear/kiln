// SPDX-License-Identifier: MIT
// kiln.ui: the game process's top-level windows, for one kiln.log line at the first wheel turn the game gets in play
// (input.cpp, say_first_play_wheel).
//
// Why: a mod can read the wheel with a Windows low-level mouse hook (WH_MOUSE_LL) instead of the game window's messages.
// Advanced Terrain Edit 1.5.3 does (its Q + wheel): its hook takes a turn only while GetForegroundWindow() is the window
// it once picked as the game's (the largest shown top-level window of the process that is not its own, kept for as long as
// that window exists); otherwise the turn goes on to the game, whose hotbar cycles. Such a hook runs before any window or
// raw input record exists, so kiln.ui's window procedure never sees a turn the hook took (docs/re/input-ownership.md,
// "Mods that hook the mouse themselves"). The line names the foreground window, the game window's client size and every
// other top-level window of the process by class and client size (never a title), so a report shows whether such a mod
// can have picked another window.
//
// Plain logic: input.cpp gathers the windows (EnumWindows, same process), this formats them. Host test:
// tests/process_windows_test.cpp.
#pragma once
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace kui::procwin {

struct Window {
    std::string cls;      // class name, UTF-8
    bool shown = false;   // IsWindowVisible
    int32_t w = 0, h = 0; // client size
    bool game = false;    // the window kiln.ui's procedure is on
};

enum class Foreground {
    Game,     // the game window
    Process,  // another top-level window of the game's process (fg_cls names it)
    Other,    // a window of another program
    None,     // no foreground window (a desktop switch, a locked screen)
};

// Control characters in a class name become '?' (a log line stays one line).
inline std::string clean(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(c < 0x20 || c == 0x7f ? '?' : static_cast<char>(c));
    return out.empty() ? std::string("(no class name)") : out;
}

/// The line's text after "ui: ". `all` holds the process's top-level windows (the game window among them, when found).
inline std::string describe(const std::vector<Window>& all, Foreground fg, const std::string& fg_cls) {
    std::string s = "the first wheel turn in play went on to the game (no Kiln screen, panel or key binding took it); the "
                    "foreground window: ";
    switch (fg) {
        case Foreground::Game: s += "the game window"; break;
        case Foreground::Process: s += "another window of the game's process (" + clean(fg_cls) + ")"; break;
        case Foreground::Other: s += "a window of another program"; break;
        case Foreground::None: s += "none"; break;
    }
    const Window* game = nullptr;
    std::vector<const Window*> shown;
    std::map<std::string, int> hidden;  // class -> count, sorted by name
    int n_hidden = 0;
    for (const auto& w : all) {
        if (w.game) {
            game = &w;
            continue;
        }
        if (w.shown) shown.push_back(&w);
        else {
            ++hidden[clean(w.cls)];
            ++n_hidden;
        }
    }
    char size[48];
    if (!game) {
        s += "; the game window is not among the process's top-level windows";
    } else {
        // its own client size and whether it is shown: a window is picked over it only when shown and larger
        std::snprintf(size, sizeof size, " %dx%d", static_cast<int>(game->w), static_cast<int>(game->h));
        s += std::string("; the game window's client size:") + size + (game->shown ? "" : " (not shown)");
    }
    if (shown.empty()) {
        s += "; no other shown top-level window in the game's process";
    } else {
        s += "; other shown top-level windows of the game's process: ";
        for (size_t i = 0; i < shown.size(); ++i) {
            std::snprintf(size, sizeof size, " %dx%d", static_cast<int>(shown[i]->w), static_cast<int>(shown[i]->h));
            if (i) s += ", ";
            s += clean(shown[i]->cls) + size;
        }
    }
    if (n_hidden) {
        std::snprintf(size, sizeof size, "; %d hidden (", n_hidden);
        s += size;
        bool first = true;
        for (const auto& [cls, n] : hidden) {
            if (!first) s += ", ";
            first = false;
            s += cls;
            if (n > 1) {
                std::snprintf(size, sizeof size, " x%d", n);
                s += size;
            }
        }
        s += ")";
    }
    s += ". A mod that reads the wheel with its own Windows mouse hook (Advanced Terrain Edit's Q + wheel) takes it only "
         "while the window it picked is the foreground window";
    return s;
}

}  // namespace kui::procwin
