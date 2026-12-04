// SPDX-License-Identifier: MIT
// kiln.ui's Dear ImGui errors (0.2.0-dev.32.17, lane imgui-assert; docs/kiln/ui.md "Dear ImGui errors"). A mistake in a
// mod's drawing (a SetCursorPos with no item after it, a Begin with no End, an End too many) or a broken rule inside ImGui
// never shows a box over the game and never stops it:
//  - Reported: kiln_imconfig.h sends every failed IM_ASSERT here (hook_assert) and ImGui's recoverable errors come through
//    the error callback configure() gives ImGui (on_error, with the site kiln_imconfig.h noted). Each is one kiln.log
//    warning the first time for its site (file and line) and owner, naming the owner whose drawing was going on (the
//    innermost draw scope's: a mod's id, a native plugin's, or Kiln) and the ImGui window; the same site and owner again is
//    counted, not logged (a frame's mistake repeats every frame). Never a box: ImGui's own error tooltip ("MESSAGE FROM
//    DEAR IMGUI") shows only in Mode::Show and Mode::Break, the mod authors' setting (kiln.json "ui": {"imguiErrors"},
//    imgui_errors_setting.h); Mode::Break also breaks into an attached debugger at each newly logged one
//    (Sinks::debug_break; never without one).
//  - Recovered: a draw scope (scope_begin / scope_end: kiln.ui around each frame callback with its subscriber's owner,
//    Kiln.Ui around each mod callback through kiln_ui.h draw_scope_begin / draw_scope_end) ends what its drawing left
//    open, innermost first: what ImGui's error recovery ends, limited to what began inside the scope
//    (recover(): windows, child windows, tables, tab bars, multi-selects, a menu bar, trees, groups, IDs, disabled blocks,
//    colours, item flags, spacings, focus scopes; fonts are left to Kiln's looks; a table, tab bar or menu bar Kiln began
//    around the drawing stays open, which ImGui's own ErrorRecoveryTryToRecoverState would end), and checks a SetCursorPos
//    left with no item after it while that drawing's owner is still the one to name. ScopeHooks::unwind then reconciles
//    the slots' push counters and kiln.ui.widgets' panel/list records with the recovered stacks.
//  - Refused: end_allowed() refuses an End or EndChild that would end a window begun outside the innermost scope (Kiln's
//    own window around a mod's drawing), and an EndChild with no child window open (ImGui would end the window instead).
// ImGui's own recovery at each End and at the frame's end stays on (io.ConfigErrorRecovery). Nothing here limits what a
// mod draws: no count, depth or time limit; each scope, error and recovery is handled however many there are.
// Header only, no windows.h: ui.cpp, draw_slots.h (the slots' End guard) and the host test (tests/imgui_errors_test.sh)
// share it. Scopes are per thread (the render thread's frame).
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <source_location>
#include <utility>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "kiln_imgui_hooks.h"

namespace kui::imerr {

// What a failed check does besides the log line (kiln.json "ui": {"imguiErrors": "log" | "show" | "break"}).
enum class Mode : uint8_t {
    Log = 0,    // the default: logged once, nothing on the screen
    Show = 1,   // also ImGui's own error tooltip over the game, as up to 0.2.0-dev.32.16 (mod authors)
    Break = 2,  // Show, and a breakpoint at each newly logged one while a debugger is attached (mod authors)
};
inline const char* mode_name(Mode m) { return m == Mode::Show ? "show" : m == Mode::Break ? "break" : "log"; }

// Where it goes: kiln.ui's (ui.cpp) or a test's. Set by install(), before ImGui runs.
struct Sinks {
    void (*log)(const char* line) = nullptr;                           // one kiln.log warning
    bool (*name_of)(uint64_t owner, char* buf, size_t cap) = nullptr;  // an owner's id ("mod:<id>", a plugin's); false: unknown
    void (*debug_break)() = nullptr;                                   // a breakpoint, only with a debugger attached
};

// kiln.ui's own part of a draw scope (ui.cpp): `save` fills `extra` at the begin, `unwind` reconciles it after ImGui's
// recovery; `at_begin` is ImGui's stack sizes at the begin (nothing below them is popped). Up to sizeof(Extra) bytes.
using Extra = uint64_t[8];
struct ScopeHooks {
    void (*save)(uint64_t* extra) = nullptr;
    void (*unwind)(const uint64_t* extra, const ImGuiErrorRecoveryState& at_begin) = nullptr;
};

enum class Kind : uint8_t { Error, Check, Refused, Break };

namespace detail {

struct Seen {
    const char* file;
    int line;
    uint64_t owner;
};
struct State {
    std::mutex mu;
    std::atomic<Mode> mode{Mode::Log};
    Sinks sinks{};             // under mu
    ScopeHooks scope_hooks{};  // set by install, before any scope
    std::vector<Seen> seen;    // under mu: the sites and owners logged (sites are ImGui's and Kiln's code lines: few)
    uint64_t hits = 0;         // under mu: every report, logged or not
    uint64_t logged = 0;       // under mu: lines written
};
inline State& state() {
    static State s;
    return s;
}

struct Scope {
    uint64_t token;
    uint64_t owner;
    ImGuiWindow* window;                  // the current window at the begin
    ImGuiErrorRecoveryState imgui;        // ImGui's stack sizes at the begin
    int tables, tab_bars, multi_selects;  // tables, tab bars and multi-selects open at the begin (any window)
    bool menu_bar;                        // the window's menu bar open at the begin
    bool set_pos;                         // a SetCursorPos with no item after it yet at the begin (the caller's), and
    ImVec2 cursor;                        // where it left the cursor
    float alpha, disabled_alpha;          // disabled recovery also restores the caller's appearance
    Extra extra;
};
struct Scopes {
    std::vector<Scope> at;  // innermost last
    int frame = -1;         // ImGui's FrameCount of the scopes on the stack
    uint64_t serial = 0;
};
inline Scopes& scopes() {
    thread_local Scopes s;
    return s;
}

struct Site {
    const char* file = nullptr;
    int line = 0;
};
inline Site& site() {
    thread_local Site s;
    return s;
}

inline const char* base_name(const char* file) {
    if (!file) return "?";
    const char* b = file;
    for (const char* p = file; *p; ++p)
        if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

// `in` as one line of at most cap - 1 bytes: control characters (ImGui's messages hold "\n") become spaces
inline void one_line(char* out, size_t cap, const char* in) {
    size_t n = 0;
    for (const char* p = in ? in : ""; *p && n + 1 < cap; ++p) out[n++] = static_cast<unsigned char>(*p) < 0x20 ? ' ' : *p;
    out[n] = 0;
}

}  // namespace detail

// The owner whose drawing goes on now on this thread (the innermost draw scope's); 0: Kiln's own, or no scope.
inline uint64_t current_owner() {
    const auto& ss = detail::scopes();
    const ImGuiContext* g = GImGui;
    if (ss.at.empty() || !g || ss.frame != g->FrameCount) return 0;
    return ss.at.back().owner;
}

// One report: logged the first time for its site and owner (true), counted always. Any thread.
inline bool report(Kind kind, const char* file, int line, const char* text) {
    auto& st = detail::state();
    const uint64_t owner = current_owner();
    Sinks sinks;
    {
        std::lock_guard lk(st.mu);
        ++st.hits;
        sinks = st.sinks;
        for (const auto& s : st.seen)
            if (s.line == line && s.owner == owner && (s.file == file || (s.file && file && std::strcmp(s.file, file) == 0)))
                return false;
        st.seen.push_back({file, line, owner});
        ++st.logged;
    }
    if (!sinks.log) return true;
    char who[192];
    if (owner == 0) std::snprintf(who, sizeof who, "Kiln");
    else if (!sinks.name_of || !sinks.name_of(owner, who, sizeof who) || !who[0])
        std::snprintf(who, sizeof who, "owner %llu", static_cast<unsigned long long>(owner));
    char window[128] = "";
    if (const ImGuiContext* g = GImGui; g && g->CurrentWindow && g->CurrentWindow->Name)
        detail::one_line(window, sizeof window, g->CurrentWindow->Name);
    char what[640];
    detail::one_line(what, sizeof what, text);
    const Mode mode = st.mode.load(std::memory_order_relaxed);
    const char* after = mode == Mode::Log ? "logged once; kiln.json \"ui\": {\"imguiErrors\": \"show\"} shows these in the game"
                        : mode == Mode::Show ? "logged once and shown in the game (kiln.json ui.imguiErrors \"show\")"
                                             : "logged once; a debugger attached breaks here (kiln.json ui.imguiErrors \"break\")";
    char l[2048];
    const char* where = detail::base_name(file);
    switch (kind) {
        case Kind::Error:
            std::snprintf(l, sizeof l, "ui: Dear ImGui error in %s's drawing (window \"%s\"): %s [%s:%d]. Kiln ended what it left "
                          "open and goes on; %s", who, window, what, where, line, after);
            break;
        case Kind::Check:
            std::snprintf(l, sizeof l, "ui: a Dear ImGui check failed in %s's drawing (window \"%s\"): IM_ASSERT(%s) [%s:%d]. "
                          "Kiln goes on; %s", who, window, what, where, line, after);
            break;
        case Kind::Refused:
            std::snprintf(l, sizeof l, "ui: %s's drawing (window \"%s\"): %s [%s:%d]; %s", who, window, what, where, line, after);
            break;
        case Kind::Break:
            std::snprintf(l, sizeof l, "ui: Dear ImGui's debug break in %s's drawing (window \"%s\") [%s:%d]: a breakpoint only "
                          "with a debugger attached", who, window, where, line);
            break;
    }
    sinks.log(l);
    if (mode == Mode::Break && kind != Kind::Break && sinks.debug_break) sinks.debug_break();
    return true;
}

namespace detail {
inline void hook_assert(const char* expr, const char* file, int line) { report(Kind::Check, file, line, expr); }
inline void hook_site(const char* file, int line) { site() = Site{file, line}; }
inline void hook_break(const char* file, int line) {
    report(Kind::Break, file, line, nullptr);
    Sinks sinks;
    {
        std::lock_guard lk(state().mu);
        sinks = state().sinks;
    }
    if (sinks.debug_break) sinks.debug_break();  // the request itself: only with a debugger attached
}
// ImGui's error callback (ImGuiContext::ErrorCallback): every recoverable error ImGui::ErrorLog reports.
inline void on_error(ImGuiContext*, void*, const char* msg) {
    const Site s = std::exchange(site(), Site{});
    if (s.file) report(Kind::Error, s.file, s.line, msg);
    else report(Kind::Error, msg, 0, msg);  // no site noted: the message (a literal) is the site
}
}  // namespace detail

// Kiln's hooks from now on (kiln_imgui_hooks.h), with `mode`, `sinks` and kiln.ui's part of the scopes; what was logged
// before is forgotten. Before the first ImGui call (kiln.ui: imgui_create); a test may call it again.
inline void install(Mode mode, const Sinks& sinks, const ScopeHooks& hooks = {}) {
    auto& st = detail::state();
    {
        std::lock_guard lk(st.mu);
        st.sinks = sinks;
        st.scope_hooks = hooks;
        st.seen.clear();
        st.hits = st.logged = 0;
    }
    st.mode.store(mode, std::memory_order_relaxed);
    static const kiln_imgui::Hooks kHooks{&detail::hook_assert, &detail::hook_site, &detail::hook_break};
    kiln_imgui::set_hooks(&kHooks);
}

inline Mode mode() { return detail::state().mode.load(std::memory_order_relaxed); }

// Reports so far (logged or not) and lines logged (tests, kiln.ui's status).
inline uint64_t hits() {
    std::lock_guard lk(detail::state().mu);
    return detail::state().hits;
}
inline uint64_t logged() {
    std::lock_guard lk(detail::state().mu);
    return detail::state().logged;
}

// A new ImGui context's error handling (after CreateContext): ImGui's recovery on, its asserts after a recoverable error
// off (each is logged instead), its debug log off (it keeps every line in memory for good and prints it to stdout), its
// tooltip only in Mode::Show and Mode::Break, the errors to on_error.
inline void configure(ImGuiContext& g) {
    const Mode m = mode();
    ImGuiIO& io = g.IO;
    io.ConfigErrorRecovery = true;
    io.ConfigErrorRecoveryEnableAssert = false;
    io.ConfigErrorRecoveryEnableDebugLog = false;
    io.ConfigErrorRecoveryEnableTooltip = m != Mode::Log;
    g.ErrorCallback = &detail::on_error;
    g.ErrorCallbackUserData = nullptr;
}

// ---- draw scopes (render thread, inside an ImGui frame) ----

// The drawing that follows is `owner`'s (0: Kiln's) until scope_end(the token). 0: no ImGui frame on this thread
// (scope_end(0) does nothing).
inline uint64_t scope_begin(uint64_t owner) {
    ImGuiContext* g = GImGui;
    if (!g || !g->WithinFrameScope || !g->CurrentWindow) return 0;
    auto& ss = detail::scopes();
    if (ss.frame != g->FrameCount) {  // another frame's scopes (one that never ended): gone
        ss.at.clear();
        ss.frame = g->FrameCount;
    }
    detail::Scope s{};
    s.token = ++ss.serial;
    s.owner = owner;
    s.window = g->CurrentWindow;
    ImGui::ErrorRecoveryStoreState(&s.imgui);
    s.tables = g->TablesTempDataStacked;
    s.tab_bars = g->CurrentTabBarStack.Size;
    s.multi_selects = g->MultiSelectTempDataStacked;
    s.menu_bar = s.window->DC.MenuBarAppending;
    s.set_pos = s.window->DC.IsSetPos;
    s.cursor = s.window->DC.CursorPos;
    s.alpha = g->Style.Alpha;
    s.disabled_alpha = g->DisabledAlphaBackup;
    if (const auto save = detail::state().scope_hooks.save) save(s.extra);
    ss.at.push_back(s);
    return s.token;
}

namespace detail {
// One of ImGui's recoverable errors, found by Kiln (recover): ImGui::ErrorLog with its site, as kiln_imconfig.h's
// IM_ASSERT_USER_ERROR does (the log line, and ImGui's tooltip in Mode::Show and Mode::Break).
inline void missing(int line, const char* msg) {
    site() = Site{__FILE__, line};
    (void)ImGui::ErrorLog(msg);
}
// While count() > floor: reports `msg` and calls end(). Stops when a call did not lower count() (an end ImGui refused):
// it would never get lower.
template <class Count, class End>
inline void end_while(int floor, Count count, int line, const char* msg, End end) {
    for (int c = count(); c > floor;) {
        missing(line, msg);
        end();
        const int now = count();
        if (now >= c) break;
        c = now;
    }
}

// What ImGui's ErrorRecoveryTryToRecoverState would end, limited to what began after `s` (its windows, and in its window
// its tables, tab bars, multi-selects and menu bar; ImGui's own ends those of the current window whoever began them) and
// without fonts (Kiln's looks pop their own: Kiln.Ui's RestoreLooks, the frame's end).
inline void recover(const Scope& s) {
    ImGuiContext& g = *GImGui;
    const ImGuiErrorRecoveryState& at = s.imgui;
    const bool restore_disabled = g.DisabledStackSize > at.SizeOfDisabledStack;
    // A clear Disabled item flag is also a normal BeginDisabled(false), not evidence of ImGui's internal tooltip
    // override. Only window Begin/End owns that override. End user blocks before End() invokes ImGui's recovery,
    // leaving the automatic override (if any) for End() itself.
    const auto disabled_to = [&](int floor) {
        end_while(floor, [&] { return g.DisabledStackSize; }, __LINE__, "Missing EndDisabled()", [] { ImGui::EndDisabled(); });
    };
    for (int c = g.CurrentWindowStack.Size; c > at.SizeOfWindowStack;) {
        const int tables = g.TablesTempDataStacked;
        ImGuiWindow* w = g.CurrentWindow;
        const auto& ws = g.CurrentWindowStack.back();
        const int override = ws.DisabledOverrideReenable && w->RootWindow == w ? 1 : 0;
        disabled_to(std::max<int>(at.SizeOfDisabledStack, ws.StackSizesInBegin.SizeOfDisabledStack + override));
        if (w->Flags & ImGuiWindowFlags_ChildWindow) {
            if (g.CurrentTable != nullptr && g.CurrentTable->InnerWindow == w) {
                missing(__LINE__, "Missing EndTable()");
                ImGui::EndTable();
            } else {
                missing(__LINE__, "Missing EndChild()");
                ImGui::EndChild();
            }
        } else {
            missing(__LINE__, "Missing End()");
            ImGui::End();
        }
        // A non-scrolling table inside a child uses that child's window: EndTable lowers only table depth.
        // It is progress too; keep going until the mod's child/outer table ends, without touching the caller's table.
        if (g.CurrentWindowStack.Size >= c && g.TablesTempDataStacked >= tables) break;
        c = g.CurrentWindowStack.Size;
    }
    // fewer windows than at the begin (the guard refuses an End too many; a fault, a slot it does not guard): nothing to
    // compare with
    if (g.CurrentWindowStack.Size != at.SizeOfWindowStack || g.CurrentWindow != s.window) return;
    ImGuiWindow* w = s.window;
    end_while(s.tables, [&] { return g.CurrentTable != nullptr && g.CurrentTable->InnerWindow == w ? g.TablesTempDataStacked : 0; },
              __LINE__, "Missing EndTable()", [] { ImGui::EndTable(); });
    end_while(s.tab_bars, [&] { return g.CurrentTabBar != nullptr && g.CurrentTabBar->Window == w ? g.CurrentTabBarStack.Size : 0; },
              __LINE__, "Missing EndTabBar()", [] { ImGui::EndTabBar(); });
    end_while(s.multi_selects,
              [&] {
                  const ImGuiMultiSelectTempData* m = g.CurrentMultiSelect;
                  return m != nullptr && m->Storage != nullptr && m->Storage->Window == w ? g.MultiSelectTempDataStacked : 0;
              },
              __LINE__, "Missing EndMultiSelect()", [] { ImGui::EndMultiSelect(); });
    if (!s.menu_bar && w->DC.MenuBarAppending) {
        missing(__LINE__, "Missing EndMenuBar()");
        ImGui::EndMenuBar();
    }
    end_while(at.SizeOfTreeStack, [&] { return w->DC.TreeDepth; }, __LINE__, "Missing TreePop()", [] { ImGui::TreePop(); });
    end_while(at.SizeOfGroupStack, [&] { return g.GroupStack.Size; }, __LINE__, "Missing EndGroup()", [] { ImGui::EndGroup(); });
    end_while(at.SizeOfIDStack, [&] { return w->IDStack.Size; }, __LINE__, "Missing PopID()", [] { ImGui::PopID(); });
    disabled_to(at.SizeOfDisabledStack);
    end_while(at.SizeOfColorStack, [&] { return g.ColorStack.Size; }, __LINE__, "Missing PopStyleColor()", [] { ImGui::PopStyleColor(); });
    end_while(at.SizeOfItemFlagsStack, [&] { return g.ItemFlagsStack.Size; }, __LINE__, "Missing PopItemFlag()", [] { ImGui::PopItemFlag(); });
    end_while(at.SizeOfStyleVarStack, [&] { return g.StyleVarStack.Size; }, __LINE__, "Missing PopStyleVar()", [] { ImGui::PopStyleVar(); });
    end_while(at.SizeOfFocusScopeStack, [&] { return g.FocusScopeStack.Size; }, __LINE__, "Missing PopFocusScope()",
              [] { ImGui::PopFocusScope(); });
    if (restore_disabled) {
        // PushItemFlag and BeginDisabled share ItemFlagsStack. A leaked flag above a disabled block can hide the
        // transition that EndDisabled normally uses to restore alpha. Restore it after both stacks and style vars.
        g.Style.Alpha = s.alpha;
        g.DisabledAlphaBackup = s.disabled_alpha;
    }
    // a SetCursorPos the drawing left with no item after it: ImGui finds it at the window's End, which is Kiln's call (or
    // after the next drawing); checked here so the error names this drawing's owner, and found once. One the caller made
    // before the scope, untouched inside it, is the caller's: left to ImGui.
    const bool moved = w->DC.CursorPos.x != s.cursor.x || w->DC.CursorPos.y != s.cursor.y;
    if (w->DC.IsSetPos && (!s.set_pos || moved)) ImGui::ErrorCheckUsingSetCursorPosToExtendParentBoundaries();
}

// Ends the innermost scope while its owner is still current. ImGui first: the service's widget unwinder may end a
// child window, which is unsafe while that child's tables or disabled blocks are still open. The service then drops
// stale widget records and reconciles push counters with the stacks ImGui already recovered.
inline void end_innermost() {
    auto& ss = scopes();
    const Scope s = ss.at.back();
    ImGuiContext* g = GImGui;
    if (g && g->WithinFrameScope && g->CurrentWindow) {
        recover(s);
        if (const auto unwind = state().scope_hooks.unwind) unwind(s.extra, s.imgui);
    }
    ss.at.pop_back();
}
}  // namespace detail

// Ends scope `token` and the scopes inside it that are still on (innermost first), each with what its drawing left open.
// A token of another frame, of an ended scope or 0: nothing.
inline void scope_end(uint64_t token) {
    if (!token) return;
    auto& ss = detail::scopes();
    const ImGuiContext* g = GImGui;
    if (!g || ss.frame != g->FrameCount) return;
    size_t i = ss.at.size();
    while (i > 0 && ss.at[i - 1].token != token) --i;
    if (i == 0) return;
    while (ss.at.size() >= i) detail::end_innermost();
}

// Drops scope `token` and those inside it without ending anything (kiln.ui, after a fault inside scope_end).
inline void scope_drop(uint64_t token) {
    auto& ss = detail::scopes();
    for (size_t i = ss.at.size(); i > 0; --i)
        if (ss.at[i - 1].token == token) {
            ss.at.resize(i - 1);
            return;
        }
}

// No scope on this thread (kiln.ui at the end of each frame; tests).
inline void scopes_clear() { detail::scopes().at.clear(); }
inline size_t scope_depth() { return detail::scopes().at.size(); }

// The slots' End and EndChild guard (draw_slots.h, ui.cpp t_window_end): false, reported once, for an EndChild with no child
// window open and for an End or EndChild that would end a window begun outside the innermost scope.
inline bool end_allowed(bool child, std::source_location at = std::source_location::current()) {
    const ImGuiContext* g = GImGui;
    if (!g || !g->CurrentWindow) return true;  // ImGui's own checks
    const char* why = nullptr;
    if (child && !(g->CurrentWindow->Flags & ImGuiWindowFlags_ChildWindow)) {
        why = "EndChild() with no BeginChild() open: refused (Dear ImGui would end the window instead)";
    } else {
        const auto& ss = detail::scopes();
        if (!ss.at.empty() && ss.frame == g->FrameCount && g->CurrentWindowStack.Size <= ss.at.back().imgui.SizeOfWindowStack)
            why = child ? "EndChild() with no BeginChild() of its own in this drawing: refused"
                        : "End() with no Begin() of its own in this drawing: refused (it would end a window Kiln or another mod began)";
    }
    if (!why) return true;
    report(Kind::Refused, at.file_name(), static_cast<int>(at.line()), why);
    return false;
}

// Tests: nothing logged, no scope (the mode, sinks and hooks stay).
inline void reset_for_tests() {
    auto& st = detail::state();
    {
        std::lock_guard lk(st.mu);
        st.seen.clear();
        st.hits = st.logged = 0;
    }
    detail::scopes().at.clear();
    detail::scopes().frame = -1;
    detail::site() = detail::Site{};
}

}  // namespace kui::imerr
