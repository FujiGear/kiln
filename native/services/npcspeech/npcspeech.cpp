// SPDX-License-Identifier: MIT
// gate: binder creatureState (say: Kiln's lines in the game's speech bubble; the ABI has no owner, so its calls are not counted per mod)
// kiln.npcspeech: Kiln's lines in the game's own speech bubble over a friendly NPC. Contract:
// native/core/abi/services/kiln_npcspeech.h; evidence: docs/re/npc-speech.md; usage: docs/kiln/services/npc-speech.md.
//
// The bubble is client data from end to end: the HUD's NPC layer calls the per-NPC bubble function (NpcBubble) for each
// nearby NPC with its dialogue record (the NPC's NpcDialog lines sorted into lists), which picks a line and calls the
// bubble widget (BubbleDraw) with the line's loca tag and a show flag. Kiln changes what that one call draws, for NPCs
// the host gave an override or a Say:
//   - NpcBubble's detour notes the NPC (thread-local, the game's UI thread) and mutes the voice-overs of the record's
//     greeting lists while an override or Say is on (puts them back after);
//   - BubbleDraw's detour, inside a noted NPC's call only, swaps the tag, hides the bubble (Suppress) or shows it (Say).
// Kiln's texts are loca tags that kiln.content's loca hooks answer (kc_nc_set_texts). Nothing here runs a managed callback.
//
// Since 0.2.0-dev.32 the dialogue menu too (docs/re/npc-speech.md section 6): DialogUpdate's detour lets the game update
// the window, then puts a farewell of Kiln's in its speech box after a close request, and after an open request shows
// the menu's own line of Kiln's (or a host's reply) with the game's SetLine and keeps the menu from going straight to
// crafting. BuildTopics' detour adds Kiln's topics after the game's own (through the list's own grow callback), and
// SayLine's notes a pick of one. The dialogue's NPC is the UI's play.target (ui/UiApp -> ui.data -> state ->
// state.play -> play.target, as kiln.ui reads it).
//
// Since 0.2.0-dev.32.3 (Living Legends #49) a topic that closes the talk (a quest dialogue option's or a talk page's
// "close": end action PlayOutro in its line entry) ends it at the pick, the way the player's own leave does: the window's
// draw (DialogWindow), called by the HUD's NPC layer, runs a topic's click inside it; SayLine's detour notes a PlayOutro
// pick, and DialogWindow's detour answers 0 for that draw, so the NPC layer runs the game's own leave (the farewell event
// to the server, the normal screen, the UI sound). The reply SayLine put in the speech box goes to the NPC's speech bubble
// for a few seconds instead. The game itself reads the end action only when the player dismisses the box, as a UI state
// request (the one its ending uses); Kiln clears the window's copy at the close, so a Kiln close never makes it. Both hooks
// go in on kiln.ui's post-frame UI tick on every Kiln client of the measured build where they resolve (feature
// npcspeech.close); else close stays the game's (the talk stays open) and the row says why.
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "kiln_api.h"
#include "kiln_hook.hpp"
#include "services/kiln_caps.h"
#include "services/kiln_npcspeech.h"
#include "services/kiln_ui.h"
#include "npcspeech_core.h"

namespace {

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;

void logf(int level, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= static_cast<int>(sizeof buf)) n = sizeof buf - 1;
    std::string line = "npcspeech: ";
    line.append(buf, static_cast<size_t>(n));
    g_api->log(g_owner, level, KilnStr{line.data(), line.size()});
}
#define NS_I(...) logf(KILN_LOG_INFO, __VA_ARGS__)
#define NS_W(...) logf(KILN_LOG_WARN, __VA_ARGS__)

KilnStr S(const char* s) { return KilnStr{s, std::strlen(s)}; }

// ------------------------------------------------------------------------------------------------ resolution ----
uintptr_t g_bubble_at = 0, g_draw_at = 0;
npcspeech::Layout g_lay;      // the record's lists (voice) and the two structs (bubble)
bool g_bubble_ok = false;     // npcspeech.bubble: both hooks and their layout
bool g_voice_ok = false;      // npcspeech.voice: the record's lists
using SetTextsFn = void (*)(uint32_t, const char*, size_t);
// kiln.content's text setter; found once, never reset (any thread reads it)
std::atomic<SetTextsFn> g_set_texts{nullptr};

bool constant(const char* name, int64_t* out) { return g_api->constant(S(name), out) == KILN_OK; }

void resolve() {
    g_bubble_ok = g_api->feature(S("npcspeech.bubble")) && g_api->symbol(S("npcspeech/NpcBubble"), &g_bubble_at) == KILN_OK &&
                  g_bubble_at && g_api->symbol(S("npcspeech/BubbleDraw"), &g_draw_at) == KILN_OK && g_draw_at;
    int64_t v = 0;
    if (g_bubble_ok) {
        g_bubble_ok = constant("npcspeech/entry.record", &v) && (g_lay.entry_record = v, true) && constant("npcspeech/bubble.text", &v) &&
                      (g_lay.bubble_text = v, true) && constant("npcspeech/bubble.show", &v) && (g_lay.bubble_show = v, true) &&
                      constant("npcspeech/bubble.reset", &v) && (g_lay.bubble_reset = v, true);
    }
    g_voice_ok = g_bubble_ok && g_api->feature(S("npcspeech.voice")) && constant("npcspeech/rec.prio_list", &v) && (g_lay.prio_list = v, true) &&
                 constant("npcspeech/rec.prio_count", &v) && (g_lay.prio_count = v, true) && constant("npcspeech/rec.plain_list", &v) &&
                 (g_lay.plain_list = v, true) && constant("npcspeech/rec.plain_count", &v) && (g_lay.plain_count = v, true) &&
                 constant("npcspeech/rec.entry_size", &v) && (g_lay.entry_size = v, true) && constant("npcspeech/rec.entry_vo", &v) &&
                 (g_lay.entry_vo = v, true) && constant("npcspeech/rec.vo_slots", &v) && (g_lay.vo_slots = v, true) &&
                 constant("npcspeech/rec.entry_line", &v) && (g_lay.entry_line = v, true) && g_lay.voice_sane();
    if (!g_voice_ok) g_lay.entry_size = 0;  // the core never touches a record without the whole layout
}

// True when kiln.content's loca hooks answer Kiln's tags; looks again while not (kiln.content may load after this service).
bool texts_here() {
    if (g_set_texts.load(std::memory_order_acquire)) return true;
    if (!g_api->feature(S("content.loca"))) return false;
    if (HMODULE m = GetModuleHandleW(L"kiln-content.dll"))
        if (auto f = reinterpret_cast<SetTextsFn>(GetProcAddress(m, "kc_nc_set_texts"))) g_set_texts.store(f, std::memory_order_release);
    return g_set_texts.load(std::memory_order_acquire) != nullptr;
}

// ------------------------------------------------------------------------------------------------ hooks ----------
npcspeech::Core g_core;
kiln::RawHook g_h_bubble, g_h_draw;
std::mutex g_install_mu;
std::atomic<bool> g_installed{false}, g_install_failed{false};

// The NPC whose bubble call runs on this thread (the game's UI thread); 0 outside one.
thread_local KilnEntity t_npc = 0;

// Reads/writes game memory under SEH: a record the game freed or rebuilt between frames must not take the game down.
// No C++ objects with destructors in here (MSVC's __try).
bool seh_voice(npcspeech::Core* core, KilnEntity npc, uint8_t* record) {
    __try {
        core->voice(npc, record, g_lay);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using BubbleFn = void (*)(void*, void*, void*, void*);
using DrawFn = void (*)(void*);
std::atomic<uint32_t> g_voice_faults{0};

void hk_bubble(void* entry, void* layer, void* slots, void* pos) {
    if (!entry || !g_core.active()) return g_h_bubble.original<BubbleFn>()(entry, layer, slots, pos);
    const KilnEntity npc = *static_cast<const uint32_t*>(entry);
    if (g_voice_ok && g_voice_faults.load(std::memory_order_relaxed) < 8) {
        auto* record = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(entry) + g_lay.entry_record);
        if (record && !seh_voice(&g_core, npc, record) && g_voice_faults.fetch_add(1) == 7)
            NS_W("the dialogue record faulted 8 times: voice-overs are left to the game for this session");
    }
    const KilnEntity outer = t_npc;
    t_npc = npc;
    g_h_bubble.original<BubbleFn>()(entry, layer, slots, pos);
    t_npc = outer;
}

void hk_draw(void* params) {
    if (params && t_npc) g_core.draw(t_npc, static_cast<uint8_t*>(params), g_lay, GetTickCount64());
    g_h_draw.original<DrawFn>()(params);
}

bool install() {
    if (g_installed.load()) return true;
    if (g_install_failed.load() || !g_bubble_ok) return false;
    std::lock_guard lock(g_install_mu);
    if (g_installed.load()) return true;
    if (!g_h_draw.install(g_api, g_owner, g_draw_at, reinterpret_cast<void*>(&hk_draw), "npcspeech/BubbleDraw") ||
        !g_h_bubble.install(g_api, g_owner, g_bubble_at, reinterpret_cast<void*>(&hk_bubble), "npcspeech/NpcBubble")) {
        NS_W("the bubble hooks could not go in (%s %s): Kiln's NPC speech is off for this session", g_h_draw.error() ? g_h_draw.error() : "",
             g_h_bubble.error() ? g_h_bubble.error() : "");
        g_h_draw.revoke();
        g_h_bubble.revoke();
        g_install_failed.store(true);
        return false;
    }
    g_installed.store(true);
    NS_I("bubble hooks in (NpcBubble 0x%llx, BubbleDraw 0x%llx); voice-overs %s", static_cast<unsigned long long>(g_bubble_at),
         static_cast<unsigned long long>(g_draw_at), g_voice_ok ? "muted while Kiln speaks" : "left to the game (layout not resolved)");
    return true;
}

// ------------------------------------------------------------------------------------------------ dialogue menu --
// The dialogue window's parts (farewell, the menu's line, topics): docs/re/npc-speech.md section 6.
struct UiChain {
    uintptr_t ui_app = 0;  // ui/UiApp: the global holding the UI frame context
    int64_t ui_data = 0, state_play = 0, play_target = 0;
};
UiChain g_ui;
uintptr_t g_update_at = 0, g_set_line_at = 0;
npcspeech::DialogLayout g_dlay;
bool g_farewell_ok = false;  // npcspeech.farewell
bool g_menu_ok = false;      // npcspeech.menu_line: SetLine too
bool g_topics_ok = false;    // npcspeech.topics: BuildTopics, SayLine and the list's layout
uintptr_t g_build_at = 0, g_say_at = 0;
int64_t g_win_topics = 0, g_win_topics_count = 0;
npcspeech::TopicLayout g_tlay;
kiln::RawHook g_h_build, g_h_say;
std::atomic<bool> g_topics_installed{false}, g_topics_failed{false};
std::atomic<uint32_t> g_topic_faults{0};
kiln::RawHook g_h_update;
std::atomic<bool> g_dialog_installed{false}, g_dialog_failed{false};
std::atomic<uint32_t> g_dialog_faults{0};

void resolve_dialog() {
    int64_t v = 0;
    const bool chain = g_api->symbol(S("ui/UiApp"), &g_ui.ui_app) == KILN_OK && g_ui.ui_app && constant("ui/ui.data", &v) &&
                       (g_ui.ui_data = v, true) && constant("ui/state.play", &v) && (g_ui.state_play = v, true) &&
                       constant("ui/play.target", &v) && (g_ui.play_target = v, true);
    const bool update = chain && g_api->symbol(S("npcdialog/DialogUpdate"), &g_update_at) == KILN_OK && g_update_at &&
                        constant("npcdialog/win.line", &v) && (g_dlay.line = v, true) && constant("npcdialog/win.close", &v) &&
                        (g_dlay.close = v, true) && constant("npcdialog/win.open", &v) && (g_dlay.open = v, true) &&
                        constant("npcdialog/win.direct", &v) && (g_dlay.direct = v, true) && g_dlay.sane();
    g_farewell_ok = update && g_api->feature(S("npcspeech.farewell"));
    g_menu_ok = update && g_api->feature(S("npcspeech.menu_line")) && g_api->symbol(S("npcdialog/SetLine"), &g_set_line_at) == KILN_OK &&
                g_set_line_at;
    g_topics_ok = chain && g_api->feature(S("npcspeech.topics")) && g_api->symbol(S("npcdialog/BuildTopics"), &g_build_at) == KILN_OK &&
                  g_build_at && g_api->symbol(S("npcdialog/SayLine"), &g_say_at) == KILN_OK && g_say_at &&
                  constant("npcdialog/win.topics", &v) && (g_win_topics = v, true) && constant("npcdialog/list.count", &v) &&
                  (g_tlay.count = v, true) && constant("npcdialog/list.cap", &v) && (g_tlay.cap = v, true) &&
                  constant("npcdialog/list.grow", &v) && (g_tlay.grow = v, true) && constant("npcdialog/topic.stride", &v) &&
                  (g_tlay.stride = v, true) && constant("npcdialog/topic.entry", &v) && (g_tlay.entry = v, true) &&
                  constant("npcdialog/topic.ptr", &v) && (g_tlay.ptr = v, true) && constant("npcdialog/entry.line", &v) &&
                  (g_tlay.line = v, true) && constant("npcdialog/entry.label", &v) && (g_tlay.label = v, true) &&
                  constant("npcdialog/entry.texts", &v) && (g_tlay.texts = v, true) && constant("npcdialog/entry.texts_n", &v) &&
                  (g_tlay.texts_n = v, true) && constant("npcdialog/entry.vo_n", &v) && (g_tlay.vo_n = v, true) &&
                  constant("npcdialog/entry.hint", &v) && (g_tlay.hint = v, true) && constant("npcdialog/entry.end_action", &v) &&
                  (g_tlay.end = v, true) && constant("npcdialog/win.topics_count", &v) && (g_win_topics_count = v, true);
    if (g_topics_ok && !npcspeech::topics_place_ok(g_win_topics, g_win_topics_count, g_tlay)) {
        g_topics_ok = false;
        NS_W("npcspeech.topics: the topic list's captures disagree (win.topics 0x%llx + list.count 0x%llx, win.topics_count 0x%llx) "
             "or its layout is not sane: talk pages stay the game's",
             static_cast<unsigned long long>(g_win_topics), static_cast<unsigned long long>(g_tlay.count),
             static_cast<unsigned long long>(g_win_topics_count));
    } else if (!g_topics_ok) {
        NS_W("npcspeech.topics did not resolve: talk pages stay the game's");
    }
    if (!g_farewell_ok) NS_W("npcspeech.farewell did not resolve: farewells stay the game's");
    if (!g_menu_ok) NS_W("npcspeech.menu_line did not resolve: the dialogue menu's own line stays the game's");
}

// The dialogue's NPC (play.target) while a UI frame runs; 0 when none. No C++ objects in here (__try).
uint32_t dialog_npc() {
    __try {
        const uintptr_t ctx = *reinterpret_cast<const uintptr_t*>(g_ui.ui_app);
        if (ctx < 0x10000) return 0;
        const uintptr_t data = *reinterpret_cast<const uintptr_t*>(ctx + g_ui.ui_data);
        if (data < 0x10000) return 0;
        const uintptr_t state = *reinterpret_cast<const uintptr_t*>(data);
        if (state < 0x10000) return 0;
        const uintptr_t play = *reinterpret_cast<const uintptr_t*>(state + g_ui.state_play);
        if (play < 0x10000) return 0;
        return *reinterpret_cast<const uint32_t*>(play + g_ui.play_target);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool seh_flags(const uint8_t* w, bool* open, bool* close) {
    __try {
        *open = w[g_dlay.open] != 0;
        *close = w[g_dlay.close] != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_dialog(npcspeech::Core* core, uint32_t npc, uint8_t* w, bool open, bool close, bool kept, npcspeech::DialogStep* out) {
    __try {
        *out = core->dialog(npc, w, g_dlay, open, close, kept, GetTickCount64());
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using UpdateFn = uint8_t (*)(void*);
using SetLineFn = void (*)(void*, uint32_t);

// The game's own SetLine (the box's text, its reveal and sound) and no straight-to-crafting, under SEH.
bool seh_show(uint8_t* w, const npcspeech::DialogStep& step) {
    __try {
        if (step.set_line && g_menu_ok) reinterpret_cast<SetLineFn>(g_set_line_at)(w, step.set_line);
        if (step.clear_direct && g_menu_ok) w[g_dlay.direct] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint8_t hk_update(void* window) {
    auto* w = static_cast<uint8_t*>(window);
    bool open = false, close = false;
    if (!w || !g_core.dialog_active() || g_dialog_faults.load(std::memory_order_relaxed) >= 8 || !seh_flags(w, &open, &close))
        return g_h_update.original<UpdateFn>()(window);
    const uint8_t kept = g_h_update.original<UpdateFn>()(window);
    if (!open && !close && !g_core.menu_say_pending()) return kept;
    npcspeech::DialogStep step;
    const bool ok = seh_dialog(&g_core, dialog_npc(), w, open, close, kept != 0, &step) && seh_show(w, step);
    if (!ok && g_dialog_faults.fetch_add(1) == 7)
        NS_W("the dialogue window faulted 8 times: farewells and menu lines are left to the game for this session");
    return kept;
}

// ---- talk pages: Kiln's topics after the game's, and their picks ----
uint32_t seh_append(uint32_t npc, uint8_t* list, bool* fault) {
    __try {
        return g_core.append(npc, list, g_tlay);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
        return 0;
    }
}

bool seh_line_id(const uint8_t* entry, uint32_t* id) {
    __try {
        std::memcpy(id, entry + g_tlay.line, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using BuildFn = void (*)(void*);
using SayFn = void (*)(void*, const void*);

void hk_build(void* window) {
    g_h_build.original<BuildFn>()(window);
    if (!window || !g_core.has_topics() || g_topic_faults.load(std::memory_order_relaxed) >= 8) return;
    bool fault = false;
    seh_append(dialog_npc(), static_cast<uint8_t*>(window) + g_win_topics, &fault);
    if (fault && g_topic_faults.fetch_add(1) == 7) NS_W("the topic list faulted 8 times: talk pages are left to the game for this session");
}

// ---- since 0.2.0-dev.32.3: a topic that closes the talk ends it at the pick ----
// The close path (DialogWindow, its NPC-layer call site and the game's leave after it, SayLine's copy of the entry, the
// box's end-action read) is measured per client build: matching signatures alone do not qualify a build. Its build
// record says so ("qualified": "npcspeech.close", docs/kiln/sigport.md "Qualified on this build"; since
// 0.2.0-dev.32.15, before a hash in this file): client 26430625 today. A new build is a record entry
// (tools/sigport/build_record.py qualify), no code change. tools/sigport/tests/test_npcdialog_close.py checks the record.
constexpr const char* kCloseRow = "npcspeech.close";
constexpr const char* kCloseQualified = "qualified/npcspeech.close";
uintptr_t g_window_at = 0, g_layer_ret = 0;
npcspeech::CloseLayout g_clay;
bool g_close_ok = false;                       // resolved, measured build, layout sane (resolve_close)
std::string g_close_why;                       // why not (resolve_close, install_close)
uint32_t g_close_reason = KILN_CAP_REASON_NONE;
kiln::RawHook g_h_window;
std::atomic<bool> g_close_on{false}, g_close_failed{false};  // both hooks in / refused for the session
std::atomic<bool> g_bubble_wanted{false};      // a close put a reply in the bubble: its hooks go in on the next UI tick
std::atomic<uint32_t> g_close_faults{0};
const KilnCapsApi* g_caps = nullptr;
const KilnUiApi* g_ui_api = nullptr;  // kiln.ui, once its tick is ours
KilnHandle g_ui_tick = 0;

void report_close(uint32_t state, uint32_t reason, const std::string& text) {
    if (!g_caps || !g_caps->report) return;
    g_caps->report(g_owner, KilnStr{kCloseRow, std::strlen(kCloseRow)}, state, reason, KilnStr{text.data(), text.size()});
}

void resolve_close() {
    int64_t v = 0;
    auto off = [](uint32_t reason, std::string why) {
        g_close_ok = false;
        g_close_reason = reason;
        g_close_why = std::move(why);
    };
    if (!g_api->feature(S(kCloseRow))) return off(KILN_CAP_REASON_SYMBOL_MISSING, "the sigdb feature npcspeech.close did not resolve on this game build");
    if (!g_api->feature(S(kCloseQualified)))
        return off(KILN_CAP_REASON_SYMBOL_MISSING,
                   "a topic that closes the talk is measured per game build, and this build's record does not qualify npcspeech.close: the talk stays open");
    const bool ok = g_api->symbol(S("npcdialog/DialogWindow"), &g_window_at) == KILN_OK && g_window_at &&
                    g_api->symbol(S("npcdialog/NpcLayerWindowCall"), &g_layer_ret) == KILN_OK && g_layer_ret &&
                    g_api->symbol(S("npcdialog/SayLine"), &g_say_at) == KILN_OK && g_say_at && constant("npcdialog/win.entry", &v) &&
                    (g_clay.entry = v, true) && constant("npcdialog/win.say_end", &v) && (g_clay.say_end = v, true) &&
                    constant("npcdialog/win.line", &v) && (g_clay.line = v, true) && constant("npcdialog/entry.end_action", &v) &&
                    (g_clay.end = v, true);
    if (!ok) return off(KILN_CAP_REASON_SYMBOL_MISSING, "a symbol or constant of npcspeech.close did not resolve: the talk stays open");
    if (!g_clay.sane())
        return off(KILN_CAP_REASON_SYMBOL_MISSING, "npcspeech.close's captures disagree (win.entry + entry.end_action != win.say_end): the talk stays open");
    if (!g_ui.ui_app) return off(KILN_CAP_REASON_SYMBOL_MISSING, "ui/UiApp (the dialogue's NPC) did not resolve: the talk stays open");
    g_close_ok = true;
}

// SayLine's detour after the game's SayLine: the picked entry's end action and the reply now in the box, under SEH.
bool seh_close_read(const uint8_t* entry, const uint8_t* w, uint8_t* end, uint32_t* reply) {
    __try {
        *end = entry[g_clay.end];
        std::memcpy(reply, w + g_clay.line, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_leave(void* w, uint8_t kept, uint8_t* out) {
    __try {
        *out = g_core.window_leave(w, kept, static_cast<uint8_t*>(w) + g_clay.say_end);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void close_fault() {
    if (g_close_faults.fetch_add(1) == 7)
        NS_W("the dialogue window faulted 8 times while Kiln looked for a closing topic: the talk stays open for this session");
}

void note_close(bool closes, uint32_t npc) {
    if (!closes) return;
    g_bubble_wanted.store(true, std::memory_order_release);
    NS_I("a topic that closes the talk was picked at NPC %u: the talk ends now (the game's own leave)", npc);
}

void hk_say(void* window, const void* entry) {
    const auto* e = static_cast<const uint8_t*>(entry);
    const bool close_on = g_close_on.load(std::memory_order_acquire) && g_close_faults.load(std::memory_order_relaxed) < 8;
    const uint32_t npc = (close_on || g_core.has_topics()) && e ? dialog_npc() : 0;
    uint32_t id = 0;
    bool reply = true, closes = false;
    if (e && g_core.has_topics() && seh_line_id(e, &id) && g_core.picked(npc, id, &reply, &closes) && !reply) {
        // a topic of Kiln's without a reply: reported, and no empty speech box; a close still ends the talk
        if (close_on && closes) note_close(g_core.said(window, npcspeech::kPlayOutro, 0, npc, GetTickCount64()), npc);
        return;
    }
    g_h_say.original<SayFn>()(window, entry);
    if (!close_on || !e || !window) return;
    uint8_t end = 0;
    uint32_t shown = 0;
    if (!seh_close_read(e, static_cast<const uint8_t*>(window), &end, &shown)) return close_fault();
    if (end == npcspeech::kPlayOutro) note_close(g_core.said(window, end, shown, npc, GetTickCount64()), npc);
}

using WindowFn = uint8_t (*)(void*);

// The window's draw: only the HUD's NPC layer's call can end the talk for a pick (the Flame speech window's two calls run
// as the game's). caller() is read before the original runs.
uint8_t hk_window(void* window) {
    if (!window || !g_close_on.load(std::memory_order_acquire) || g_close_faults.load(std::memory_order_relaxed) >= 8)
        return g_h_window.original<WindowFn>()(window);
    g_core.window_enter(window, g_h_window.caller() == g_layer_ret);
    const uint8_t kept = g_h_window.original<WindowFn>()(window);
    uint8_t out = kept;
    if (!seh_leave(window, kept, &out)) {
        close_fault();
        return kept;
    }
    return out;
}

std::mutex g_say_mu;
std::atomic<bool> g_say_installed{false};

// SayLine's hook, shared by talk pages and closing topics: in once.
bool install_say() {
    if (g_say_installed.load()) return true;
    std::lock_guard lock(g_say_mu);
    if (g_say_installed.load()) return true;
    if (!g_say_at || !g_h_say.install(g_api, g_owner, g_say_at, reinterpret_cast<void*>(&hk_say), "npcdialog/SayLine")) return false;
    g_say_installed.store(true);
    return true;
}

std::mutex g_topics_mu;

bool install_topics() {
    if (g_topics_installed.load()) return true;
    if (g_topics_failed.load() || !g_topics_ok) return false;
    std::lock_guard lock(g_topics_mu);
    if (g_topics_installed.load()) return true;
    if (!install_say() ||
        !g_h_build.install(g_api, g_owner, g_build_at, reinterpret_cast<void*>(&hk_build), "npcdialog/BuildTopics")) {
        NS_W("the topic list's hooks could not go in (%s %s): talk pages stay the game's for this session",
             g_h_say.error() ? g_h_say.error() : "", g_h_build.error() ? g_h_build.error() : "");
        g_h_build.revoke();
        g_topics_failed.store(true);
        return false;
    }
    g_topics_installed.store(true);
    NS_I("topic list hooks in (BuildTopics 0x%llx, SayLine 0x%llx)", static_cast<unsigned long long>(g_build_at),
         static_cast<unsigned long long>(g_say_at));
    return true;
}

KilnResult dialog_usable(uint32_t kind) {
    if (g_dialog_failed.load()) return KILN_ERR_UNAVAILABLE;
    if (kind == KILN_SPEECH_KIND_FAREWELL) return g_farewell_ok ? KILN_OK : KILN_ERR_UNAVAILABLE;
    if (kind == KILN_SPEECH_KIND_MENU) return g_menu_ok ? KILN_OK : KILN_ERR_UNAVAILABLE;
    return KILN_ERR_UNAVAILABLE;
}

std::mutex g_dialog_mu;

bool install_dialog() {
    if (g_dialog_installed.load()) return true;
    if (g_dialog_failed.load() || !(g_farewell_ok || g_menu_ok)) return false;
    std::lock_guard lock(g_dialog_mu);
    if (g_dialog_installed.load()) return true;
    if (!g_h_update.install(g_api, g_owner, g_update_at, reinterpret_cast<void*>(&hk_update), "npcdialog/DialogUpdate")) {
        NS_W("the dialogue window's hook could not go in (%s): farewells stay the game's for this session",
             g_h_update.error() ? g_h_update.error() : "");
        g_h_update.revoke();
        g_dialog_failed.store(true);
        return false;
    }
    g_dialog_installed.store(true);
    NS_I("dialogue window hook in (DialogUpdate 0x%llx)", static_cast<unsigned long long>(g_update_at));
    return true;
}

// Both hooks of a closing topic, on kiln.ui's post-frame UI tick (never on a caller's thread), once.
void install_close() {
    if (!g_close_ok || g_close_on.load() || g_close_failed.load()) return;
    if (!install_say() || !g_h_window.install(g_api, g_owner, g_window_at, reinterpret_cast<void*>(&hk_window), "npcdialog/DialogWindow")) {
        g_h_window.revoke();
        g_close_failed.store(true);
        g_close_why = std::string("kiln.hooks refused the dialogue window's hooks (") + (g_h_say.error() ? g_h_say.error() : "") + " " +
                      (g_h_window.error() ? g_h_window.error() : "") + "): the talk stays open after a closing topic";
        NS_W("%s", g_close_why.c_str());
        report_close(KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_FAULTED, g_close_why);
        return;
    }
    g_close_on.store(true, std::memory_order_release);
    NS_I("closing topics end the talk at the pick (DialogWindow 0x%llx, its NPC-layer call 0x%llx, SayLine 0x%llx)",
         static_cast<unsigned long long>(g_window_at), static_cast<unsigned long long>(g_layer_ret), static_cast<unsigned long long>(g_say_at));
}

uint32_t dialog_resolved() { return (g_farewell_ok ? 1u : 0u) | (g_menu_ok ? 2u : 0u) | (g_topics_ok ? 4u : 0u); }
uint32_t dialog_installed() { return (g_dialog_installed.load() ? 1u : 0u) | (g_topics_installed.load() ? 6u : 0u); }
void dialog_counts(KilnNpcDialogStatus* out) {
    const auto c = g_core.counts();
    out->farewells = c.farewells;
    out->menu_lines = c.menu_lines;
    out->topics = c.topics;
    out->topic_rows = c.topic_rows;
    out->picks = c.picks;
}

// ------------------------------------------------------------------------------------------------ table ----------
KilnResult usable() {
    if (!g_bubble_ok || g_install_failed.load()) return KILN_ERR_UNAVAILABLE;
    return KILN_OK;
}
// A tag kiln.content's loca hooks do not answer shows an empty bubble: Replace and Say need them (Suppress does not).

KilnResult KILN_CALL set(KilnEntity npc, uint32_t mode, const uint32_t* tags, uint32_t n) {
    if (KilnResult rc = usable(); rc != KILN_OK) return rc;
    if (!npcspeech::Core::valid_set(npc, mode, tags, n)) return KILN_ERR_INVALID_ARGUMENT;
    if (mode == KILN_SPEECH_REPLACE && !texts_here()) return KILN_ERR_UNAVAILABLE;
    if (mode != KILN_SPEECH_GAME && !install()) return KILN_ERR_UNAVAILABLE;
    g_core.set(npc, mode, tags, n);
    return KILN_OK;
}

KilnResult KILN_CALL say(KilnEntity npc, uint32_t tag, uint32_t ms) {
    if (KilnResult rc = usable(); rc != KILN_OK) return rc;
    if (!npc || ms > KILN_SPEECH_MAX_SAY_MS) return KILN_ERR_INVALID_ARGUMENT;
    if (tag && ms && (!texts_here() || !install())) return KILN_ERR_UNAVAILABLE;
    g_core.say(npc, tag, ms, GetTickCount64());
    return KILN_OK;
}

KilnResult KILN_CALL text(uint32_t tag, const char* json, size_t len) {
    if (!tag || !json || !len || len > 64 * 1024) return KILN_ERR_INVALID_ARGUMENT;
    if (!texts_here()) return KILN_ERR_UNAVAILABLE;
    g_set_texts.load(std::memory_order_acquire)(tag, json, len);
    g_core.count_text(tag);
    return KILN_OK;
}

KilnResult KILN_CALL clear_all() {
    g_core.clear_all();
    return KILN_OK;
}

// ---- since 0.2.0-dev.32 ----
KilnResult KILN_CALL set_lines(KilnEntity npc, uint32_t kind, uint32_t mode, const uint32_t* tags, uint32_t n, uint32_t pick, uint32_t seed) {
    if (!npcspeech::Core::valid_lines(npc, kind, mode, tags, n, pick)) return KILN_ERR_INVALID_ARGUMENT;
    if (kind == KILN_SPEECH_KIND_GREETING) {
        if (KilnResult rc = usable(); rc != KILN_OK) return rc;
        if (mode == KILN_SPEECH_REPLACE && !texts_here()) return KILN_ERR_UNAVAILABLE;
        if (mode != KILN_SPEECH_GAME && !install()) return KILN_ERR_UNAVAILABLE;
    } else if (mode != KILN_SPEECH_GAME) {
        if (KilnResult rc = dialog_usable(kind); rc != KILN_OK) return rc;
        if (!texts_here() || !install_dialog()) return KILN_ERR_UNAVAILABLE;
    }
    g_core.set_lines(npc, kind, mode, tags, n, pick, seed);
    return KILN_OK;
}

KilnResult KILN_CALL next(KilnEntity npc, uint32_t kind, int32_t line) {
    return g_core.next(npc, kind, line) ? KILN_OK : KILN_ERR_INVALID_ARGUMENT;
}

KilnResult KILN_CALL events(KilnSpeechEvent* out, uint32_t max, uint32_t* n) {
    if (!n || (max && !out)) return KILN_ERR_INVALID_ARGUMENT;
    *n = g_core.drain(out, max);
    return KILN_OK;
}

KilnResult KILN_CALL menu_say(KilnEntity npc, uint32_t tag) {
    if (!npc) return KILN_ERR_INVALID_ARGUMENT;
    if (tag) {
        if (KilnResult rc = dialog_usable(KILN_SPEECH_KIND_MENU); rc != KILN_OK) return rc;
        if (!texts_here() || !install_dialog()) return KILN_ERR_UNAVAILABLE;
    }
    g_core.menu_say(npc, tag, GetTickCount64());
    return KILN_OK;
}

KilnResult KILN_CALL topics(KilnEntity npc, const KilnSpeechTopic* t, uint32_t n) {
    if (!npcspeech::Core::valid_topics(npc, t, n)) return KILN_ERR_INVALID_ARGUMENT;
    if (n) {
        if (!g_topics_ok || g_topics_failed.load()) return KILN_ERR_UNAVAILABLE;
        if (!texts_here() || !install_topics()) return KILN_ERR_UNAVAILABLE;
    }
    g_core.topics(npc, t, n);
    return KILN_OK;
}

KilnResult KILN_CALL dialog_status(KilnNpcDialogStatus* out) {
    if (!out || out->size < sizeof(KilnNpcDialogStatus)) return KILN_ERR_INVALID_ARGUMENT;
    std::memset(reinterpret_cast<uint8_t*>(out) + sizeof(uint32_t), 0, sizeof(KilnNpcDialogStatus) - sizeof(uint32_t));
    out->resolved = dialog_resolved();
    out->installed = dialog_installed();
    const auto c = g_core.counts();
    out->lines = c.lines;
    out->queued = c.queued;
    out->opens = c.opens;
    out->dropped = c.dropped;
    dialog_counts(out);
    return KILN_OK;
}

KilnResult KILN_CALL status(KilnNpcSpeechStatus* out) {
    if (!out || out->size < sizeof(KilnNpcSpeechStatus)) return KILN_ERR_INVALID_ARGUMENT;
    out->resolved = (g_bubble_at ? 1u : 0u) | (g_draw_at ? 2u : 0u) | (g_voice_ok ? 4u : 0u) | (texts_here() ? 8u : 0u);
    if (!g_bubble_ok) out->resolved &= ~3u;
    out->installed = g_installed.load() ? 3u : 0u;
    const auto c = g_core.counts();
    out->overrides = c.overrides;
    out->says = c.says;
    out->texts = c.texts;
    out->bubbles = c.bubbles;
    out->changed = c.changed;
    out->muted = c.muted;
    return KILN_OK;
}

const KilnNpcSpeechApi kTable = {{sizeof(KilnNpcSpeechApi), KILN_NPCSPEECH_VERSION}, &set, &say, &text, &clear_all, &status,
                                  &set_lines, &next, &events, &dialog_status, &menu_say, &topics};

// kiln.ui's tick after every UI frame (its UI thread): the closing topic's hooks go in here, and the bubble's after a
// close put a reply there.
void KILN_CALL on_ui_tick(const KilnUiScreen* screen, void*) {
    install_close();
    if (screen && screen->available &&
        (screen->ui_state != KILN_UI_STATE_PLAY || screen->hud_screen != KILN_UI_HUD_NPC_DIALOG))
        g_core.talk_closed();
    if (g_bubble_wanted.exchange(false, std::memory_order_acq_rel) && !install())
        NS_W("a closing topic's reply could not go to the NPC's speech bubble (its hooks are off)");
}

// A topic that closes the talk: its hooks are scheduled for the next post-frame UI tick, or its row says why not.
void ready_close() {
    if (!g_close_ok) {
        NS_I("npcspeech.close is off: %s", g_close_why.c_str());
        report_close(KILN_CAP_UNAVAILABLE, g_close_reason, g_close_why);
        return;
    }
    KilnStr name{KILN_UI_SERVICE, sizeof(KILN_UI_SERVICE) - 1};
    const auto* ui = static_cast<const KilnUiApi*>(g_api->service(name, 1));
    if (!ui || ui->header.size < offsetof(KilnUiApi, subscribe_ui_tick) + sizeof(void*) || !ui->subscribe_ui_tick) {
        g_close_why = "kiln.ui with its post-frame UI tick is not here: the talk stays open after a closing topic";
        NS_W("%s", g_close_why.c_str());
        report_close(KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_SERVICE_MISSING, g_close_why);
        return;
    }
    if (ui->subscribe_ui_tick(g_owner, &on_ui_tick, nullptr, &g_ui_tick) == KILN_OK) {
        g_ui_api = ui;
    } else {
        g_close_why = "kiln.ui refused its post-frame UI tick (the game's UI integration is off): the talk stays open after a closing topic";
        NS_W("%s", g_close_why.c_str());
        report_close(KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_SERVICE_MISSING, g_close_why);
    }
}

void KILN_CALL on_ready(void*) {
    if (!texts_here()) NS_W("kiln.content's loca hooks (content.loca) are not here: Kiln's lines cannot be shown, only Suppress works");
    ready_close();
}

void KILN_CALL on_unload(void*) {
    if (g_ui_api && g_ui_tick && g_ui_api->unsubscribe) g_ui_api->unsubscribe(g_ui_tick);
    g_ui_tick = 0;
    g_core.clear_all();
    g_h_bubble.revoke();
    g_h_draw.revoke();
    g_h_update.revoke();
    g_h_build.revoke();
    g_h_say.revoke();
    g_h_window.revoke();
    g_installed.store(false);
    g_dialog_installed.store(false);
    g_topics_installed.store(false);
    g_say_installed.store(false);
    g_close_on.store(false);
}

}  // namespace

// kiln-core reads this when kiln_plugin_main answers unavailable (since 0.2.0-dev.32.17; api.cpp dll_manifest, caps.cpp
// parse_manifest): the sides this DLL serves and every table it publishes, so that on a side it does not serve their rows
// say wrong-side instead of service-missing. Keep "services" in step with the register_service calls below
// (native/core/tests/test-caps.sh checks it).
extern "C" KILN_EXPORT const char* KILN_CALL kiln_service_manifest(void) {
    return "{\"format\":1,\"sides\":[\"client\"],\"services\":[\"" KILN_NPCSPEECH_SERVICE "\"]}";
}

extern "C" KILN_EXPORT KilnResult KILN_CALL kiln_plugin_main(const KilnApi* api, KilnOwner owner, KilnPluginInfo* info) {
    if (api->abi_version != KILN_ABI_VERSION || api->size < sizeof(KilnApi)) return KILN_ERR_UNAVAILABLE;
    g_api = api;
    g_owner = owner;
    info->id = KilnStr{KILN_NPCSPEECH_SERVICE, sizeof(KILN_NPCSPEECH_SERVICE) - 1};
    info->version = KilnStr{"1", 1};
    info->on_ready = &on_ready;
    info->on_unload = &on_unload;
    if (!api->feature(S("npcspeech.bubble"))) {
        // a dedicated server has no HUD (its decisions go to the clients through Kiln.Npcs); on a game client the
        // feature is off when sigdb did not find the bubble functions on this build
        NS_I("npcspeech.bubble is off in this process (a dedicated server, or a client build without the bubble functions): NPCs keep the game's lines here");
        return KILN_ERR_UNAVAILABLE;
    }
    g_caps = static_cast<const KilnCapsApi*>(api->service(KilnStr{KILN_CAPS_SERVICE, sizeof(KILN_CAPS_SERVICE) - 1}, KILN_CAPS_VERSION));
    resolve();
    resolve_dialog();
    resolve_close();
    if (!g_bubble_ok) {
        NS_W("npcspeech.bubble's symbols or layout did not resolve: NPCs keep the game's lines");
        return KILN_ERR_UNAVAILABLE;
    }
    if (!g_voice_ok) NS_W("the dialogue record's layout did not check out (npcspeech.voice off): Kiln's lines show, voice-overs stay the game's");
    NS_I("ready: bubble 0x%llx, draw 0x%llx, voice %s; hooks go in with the first override or Say",
         static_cast<unsigned long long>(g_bubble_at), static_cast<unsigned long long>(g_draw_at), g_voice_ok ? "on" : "off");
    return api->register_service(owner, KilnStr{KILN_NPCSPEECH_SERVICE, sizeof(KILN_NPCSPEECH_SERVICE) - 1}, &kTable);
}
