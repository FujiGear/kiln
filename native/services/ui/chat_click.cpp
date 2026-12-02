// SPDX-License-Identifier: MIT
// gate: binder localRender (kiln.ui's own drawing and the game client's window, UI, render and upscaler memory it
// hooks or reads: the client-owned kind localRender, schema/registry/localRender.json (outlines, the overlay, Kiln's
// menu lines; nothing of it reaches another player); DESIGN 8.1 G15)
// Clickable Kiln lines in the game's own chat (GitHub issue 44 phase 3, slice S3.1; out/chat-design/DESIGN.md 4.2 and 10;
// sigdb client.d/chatui-rich.json feature chat.ui.click). The rules and the checks are
// chat_click.h (host test tests/chat_click_test.cpp); this file installs the one mid hook, reads game memory under SEH,
// and publishes the lines to Kiln.Ui (kiln.ui's internal chat_lines slot, op 5), whose overlay highlights the hovered
// line, shows what a click does and takes the mouse only over it (Kiln.Ui ChatLineOverlay.cs).
//
// The hook: a mid hook at chatui/LineTextReturn, its own link beside chat_rich.cpp's (kiln.hooks chains them; neither
// writes what the other reads). For each line LineRender drew it records the text object's node, the line's Kiln id and
// the chat that drew it. Nothing of a line is logged.
//
// Off, each with one kiln.log line: kiln.json "ui": {"chatClicks": false} or KILN_CHAT_CLICKS=0; a build without
// chat.ui.click; no chat field geometry (Tab completion and the history's search both off); a chat whose line rectangles
// break the checks (that chat only, for the rest of the game); a fault or a frame not laid out as the build says (all
// clicks, for the rest of the game). The server is told through Caps (KILN_UI_CHAT_FEATURE_CLICK).
#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

#include "chat_click.h"
#include "kiln_hook.hpp"
#include "ui.h"

namespace kui {
std::atomic<uint32_t> g_chat_click_demand{0};
namespace {

namespace cc = chat_click;

constexpr uintptr_t kNullPageLimit = uintptr_t{1} << 16;  // not a game value: Windows' lowest valid address
constexpr uint32_t kCleanupFrames = 3; // frames the overlay keeps drawing after the last clickable line (hover state)

// ---- game memory, guarded (no C++ objects in the __try frames) ----
__declspec(noinline) bool seh_copy(void* dst, const void* src, size_t n) {
    if (!dst || !src || reinterpret_cast<uintptr_t>(dst) < kNullPageLimit || reinterpret_cast<uintptr_t>(src) < kNullPageLimit)
        return false;
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
struct GameMem final : cc::Mem {
    bool read(uintptr_t at, void* out, size_t n) const override { return seh_copy(out, reinterpret_cast<const void*>(at), n); }
    bool write(uintptr_t, const void*, size_t) const override { return false; }  // nothing of the game is written here
};
const GameMem kMem;

using RectFn = const float*(__fastcall*)(void*);
uintptr_t g_rect_fn = 0;
// ui/UiNodeRect(node): the node's laid-out rectangle (UI units), as chat_input_probe.cpp reads the chat field's.
__declspec(noinline) bool node_rect(uintptr_t node, float raw[4]) {
    if (!g_rect_fn || node < kNullPageLimit) return false;
    const float* r = nullptr;
    __try {
        r = reinterpret_cast<RectFn>(g_rect_fn)(reinterpret_cast<void*>(node));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return r && seh_copy(raw, r, 4 * sizeof(float));
}

// ---- state ----
cc::Layout L;
uintptr_t g_hud_ret = 0, g_social_ret = 0;
int64_t g_frame_arg = 0, g_viewport = 0, g_ppu = 0;
kiln::MidHook2 g_line_hook;
std::atomic<bool> g_installed{false};       // the hook is in
std::atomic<bool> g_clicks{false};           // clicks installed
std::atomic<bool> g_hud_on{false}, g_social_on{false};
std::atomic<uint32_t> g_changes{0};
std::atomic<uint32_t> g_last_flags{0};

// UI thread only
cc::Collector g_seen;
uint32_t g_cleanup = 0;

// The last frame's lines (UI thread writes, any thread reads)
std::mutex g_pub_mu;
KilnUiChatLineRects g_pub{};

bool sym(const char* n, uintptr_t* out) { return g_api->symbol(KilnStr{n, std::strlen(n)}, out) == KILN_OK && *out; }
bool cst(const char* n, int64_t* out) { return g_api->constant(KilnStr{n, std::strlen(n)}, out) == KILN_OK; }
bool feat(const char* n) { return g_api->feature(KilnStr{n, std::strlen(n)}); }

void surface_off(uint8_t surface, const char* why) {
    std::atomic<bool>& on = surface == cc::kHud ? g_hud_on : g_social_on;
    if (!on.exchange(false)) return;
    g_changes.fetch_add(1, std::memory_order_acq_rel);
    logf(KILN_LOG_WARN, "ui: clickable chat lines off in the %s for this game: %s",
         surface == cc::kHud ? "HUD chat" : "Social tab's chat", why ? why : "?");
}
void clicks_off(const char* why) {
    surface_off(cc::kHud, why);
    surface_off(cc::kSocial, why);
}
// The mid hook at chatui/LineTextReturn (UI thread). Every line passes; nothing is written.
void on_line(KilnRegisters& r) {
    if (g_hud_on.load(std::memory_order_relaxed) || g_social_on.load(std::memory_order_relaxed)) {
        cc::Seen s;
        switch (cc::observe(kMem, L, r.rbp, r.rbx, g_hud_ret, g_social_ret, &s)) {
            case cc::Observe::recorded: g_seen.add(s); break;
            case cc::Observe::frame:
                clicks_off("the chat line renderer was called by neither chat (its frame is not as this build's sigdb says)");
                break;
            case cc::Observe::fault: clicks_off("the chat line or its renderer's frame could not be read"); break;
        }
    }
}

bool metrics(uintptr_t sys10, cc::Metrics* m) {
    if (!sys10 || sys10 <= static_cast<uintptr_t>(g_frame_arg)) return false;
    const uintptr_t sys = sys10 - static_cast<uintptr_t>(g_frame_arg);
    float vp[4] = {0, 0, 0, 0}, ppu = 0;
    if (!seh_copy(vp, reinterpret_cast<const void*>(sys + g_viewport), sizeof vp) ||
        !seh_copy(&ppu, reinterpret_cast<const void*>(sys + g_ppu), sizeof ppu))
        return false;
    *m = cc::Metrics{vp[0], vp[1], vp[2], vp[3], ppu};
    return cc::usable(*m);
}

uint32_t flags_now() {
    const bool on = g_clicks.load(std::memory_order_acquire) && overlay_draws() &&
                    (g_hud_on.load(std::memory_order_acquire) || g_social_on.load(std::memory_order_acquire));
    return on ? static_cast<uint32_t>(KILN_UI_CHAT_FEATURE_CLICK) : 0u;
}

}  // namespace

// game_install: clickable lines unless the player switched them off.
bool chat_click_install() {
    const int forced = chat_env_switch("KILN_CHAT_CLICKS");
    bool clicks = forced >= 0 ? forced == 1 : chat_kiln_json_option("chatClicks", true);
    const char* why = nullptr;
    if (!clicks) why = forced == 0 ? "KILN_CHAT_CLICKS=0" : "kiln.json ui.chatClicks";
    else if (!feat("chat.ui.click")) why = "this game build lacks feature chat.ui.click";
    else if (!chat_field_geometry()) why = "the chat field's rectangle is not followed (Tab completion and the history's search are off)";
    if (!why) {
        int64_t tag1 = 0, tag2 = 0, node = 0, entry = 0;
        if (!cst("chatui/line.tag1", &tag1) || !cst("chatui/line.tag2", &tag2) || !cst("chatui/lr.textobj_node", &node) ||
            !cst("chatui/lr.entry", &entry) || !cc::layout_click(tag1, tag2, node, entry, &L) ||
            !sym("chatui/HudLineReturn", &g_hud_ret) || !sym("chatui/SocialLineReturn", &g_social_ret) ||
            g_hud_ret == g_social_ret || !sym("ui/UiNodeRect", &g_rect_fn) || !cst("ui/sys.frame_arg", &g_frame_arg) ||
            !cst("ui/sys.viewport", &g_viewport) || !cst("ui/sys.px_per_unit", &g_ppu) || g_frame_arg < 0 || g_viewport < 0 ||
            g_ppu < 0 || g_frame_arg >= 0x10000 || g_viewport >= 0x10000 || g_ppu >= 0x10000)
            why = "chat.ui.click's layout is not usable on this build";
    }
    clicks = !why;
    if (!clicks) {
        logf(KILN_LOG_INFO, "ui: clickable chat lines off (%s)", why);
        return false;
    }

    uintptr_t site = 0;
    if (!sym("chatui/LineTextReturn", &site) ||
        !g_line_hook.install_checked(g_api, g_owner, site, &on_line, "kiln.ui/chat lines (LineTextReturn)")) {
        logf(KILN_LOG_WARN, "ui: clickable chat lines off: the hook in the chat line renderer failed "
                            "(%s)", g_line_hook.error() ? g_line_hook.error() : "unresolved");
        return false;
    }
    g_hud_on.store(clicks, std::memory_order_release);
    g_social_on.store(clicks, std::memory_order_release);
    g_clicks.store(clicks, std::memory_order_release);
    g_installed.store(true, std::memory_order_release);
    logf(KILN_LOG_INFO, "ui: clickable chat lines on (%s): Kiln's lines with actions react to the mouse while the chat is open",
         forced == 1 ? "KILN_CHAT_CLICKS=1" : "kiln.json ui.chatClicks");
    return true;
}

// After each UI frame, after chat_input_frame_end (game.cpp after_frame).
void chat_click_after_frame(uintptr_t sys10) {
    if (!g_installed.load(std::memory_order_acquire) || !g_clicks.load(std::memory_order_relaxed)) {
        g_seen.clear();
        g_chat_click_demand.store(0, std::memory_order_relaxed);
        return;
    }
    const bool hud = g_hud_on.load(std::memory_order_relaxed), social = g_social_on.load(std::memory_order_relaxed);
    cc::FrameResult fr;
    cc::Metrics m;
    if ((hud || social) && g_seen.count > 0 && overlay_draws() && metrics(sys10, &m)) {
        cc::Field hud_field, social_field;
        uint32_t field = 0;
        float px[4] = {0, 0, 0, 0};
        if (chat_field_focus(&field, px)) {
            const cc::Field f{true, cc::Rect{px[0], px[1], px[2], px[3]}};
            if (field == cc::kHud) hud_field = f;
            else if (field == cc::kSocial) social_field = f;
        }
        fr = cc::frame_end(g_seen, &node_rect, m, hud_field, social_field, hud, social);
        if (!fr.hud.ok) surface_off(cc::kHud, fr.hud.why);
        if (!fr.social.ok) surface_off(cc::kSocial, fr.social.why);
    }
    g_seen.clear();
    {
        std::lock_guard lk(g_pub_mu);
        g_pub.count = static_cast<uint32_t>(fr.count);
        g_pub.surfaces = fr.surfaces;
        g_pub.frame = game_frames();
        for (size_t i = 0; i < fr.count; ++i) {
            const cc::Published& p = fr.lines[i];
            g_pub.lines[i] = KilnUiChatLineRect{p.r.x, p.r.y, p.r.w, p.r.h, p.id, p.surface};
        }
    }
    if (fr.count > 0) g_cleanup = kCleanupFrames;
    else if (g_cleanup > 0) --g_cleanup;
    g_chat_click_demand.store(fr.count > 0 || g_cleanup > 0 ? 1u : 0u, std::memory_order_relaxed);
}

// chat_lines op 5. Any thread.
KilnResult chat_click_io(KilnUiChatLines* io) {
    if (!io->data || io->data_len < sizeof(KilnUiChatLineRects)) return KILN_ERR_INVALID_ARGUMENT;
    auto* out = reinterpret_cast<KilnUiChatLineRects*>(const_cast<uint8_t*>(io->data));
    if (out->size < sizeof(KilnUiChatLineRects)) return KILN_ERR_INVALID_ARGUMENT;
    if (!flags_now()) {
        out->count = 0;
        out->surfaces = 0;
        return KILN_ERR_UNAVAILABLE;
    }
    std::lock_guard lk(g_pub_mu);
    const uint32_t size = out->size;
    *out = g_pub;
    out->size = size;
    return KILN_OK;
}

uint32_t chat_click_features() {
    const uint32_t now = flags_now();
    if (g_last_flags.exchange(now, std::memory_order_acq_rel) != now) g_changes.fetch_add(1, std::memory_order_acq_rel);
    return now;
}
uint32_t chat_click_changes() { return g_changes.load(std::memory_order_acquire); }

static_assert(sizeof(KilnUiChatLineRect) == 24 && sizeof(KilnUiChatLineRects) == 792 &&
                  offsetof(KilnUiChatLineRects, frame) == 16 && offsetof(KilnUiChatLineRects, lines) == 24,
              "kiln_ui.h KilnUiChatLineRects (chat_lines op 5; Kiln.Ui ChatLineOverlay.cs mirrors it)");
static_assert(cc::kMaxPublished == KILN_UI_CHAT_RECTS_MAX && cc::kHud == KILN_UI_CHAT_SURFACE_HUD &&
                  cc::kSocial == KILN_UI_CHAT_SURFACE_SOCIAL,
              "chat_click.h's limits and surfaces are kiln_ui.h's");

}  // namespace kui
