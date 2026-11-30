// SPDX-License-Identifier: MIT
// gate: binder localRender (kiln.ui's own drawing and the game client's window, UI, render and upscaler memory it
// hooks or reads: the client-owned kind localRender, schema/registry/localRender.json (outlines, the overlay, Kiln's
// menu lines; nothing of it reaches another player); DESIGN 8.1 G15)
// kiln.ui.theme's one UI scale: the game's canvas, read after each game UI frame (game.cpp after_frame, the game's UI
// thread) from the UI system's fields menu_page.cpp and menu_footer.cpp read too (sigdb ui/sys.canvas_w, canvas_h,
// viewport, px_per_unit, frame_arg; docs/re/game-ui.md "Canvas"), published for any thread (ui_scale.h's rules).
#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "theme.h"
#include "ui.h"
#include "ui_scale.h"

namespace kui {
namespace {

struct Offsets {
    int64_t frame_arg = 0, canvas_w = 0, canvas_h = 0, viewport = 0, ppu = 0;
};
Offsets O;
std::atomic<int> g_resolved{0};  // 0 not yet, 1 on, 2 off on this build

std::mutex g_mu;
uiscale::Metrics g_metrics;
bool g_have = false;
uint64_t g_read_ms = 0, g_read_frame = 0;

bool copy(void* dst, uintptr_t src, size_t n) {
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool cst(const char* n, int64_t* out) { return g_api && g_api->constant(KilnStr{n, std::strlen(n)}, out) == KILN_OK; }

bool resolve() {
    const int r = g_resolved.load(std::memory_order_acquire);
    if (r) return r == 1;
    const bool ok = cst("ui/sys.frame_arg", &O.frame_arg) && cst("ui/sys.canvas_w", &O.canvas_w) &&
                    cst("ui/sys.canvas_h", &O.canvas_h) && cst("ui/sys.viewport", &O.viewport) && cst("ui/sys.px_per_unit", &O.ppu);
    g_resolved.store(ok ? 1 : 2, std::memory_order_release);
    logf(ok ? KILN_LOG_INFO : KILN_LOG_WARN, ok ? "ui: the game's UI scale is read each UI frame (kiln.ui.theme)"
                                                : "ui: the game's UI canvas constants are missing on this build: Kiln's game-look UI "
                                                  "scales by the window (min(width / 1920, height / 1080))");
    return ok;
}

}  // namespace

void scale_after_frame(uintptr_t sys10, uint64_t frame) {
    if (!sys10 || !resolve()) return;
    const uintptr_t sys = sys10 - static_cast<uintptr_t>(O.frame_arg);
    uiscale::Metrics m;
    float vp[4] = {0, 0, 0, 0};
    if (!copy(&m.canvas_w, sys + O.canvas_w, 4) || !copy(&m.canvas_h, sys + O.canvas_h, 4) || !copy(&m.ppu, sys + O.ppu, 4) ||
        !copy(vp, sys + O.viewport, sizeof vp))
        return;
    m.vx = vp[0], m.vy = vp[1], m.vw = vp[2], m.vh = vp[3];
    if (!uiscale::plausible(m)) return;
    std::lock_guard lk(g_mu);
    g_metrics = m;
    g_have = true;
    g_read_ms = now_ms();
    g_read_frame = frame;
}

KilnUiScale scale_now(float overlay_w, float overlay_h, float text_scale) {
    uiscale::Metrics m;
    bool have = false;
    uint64_t at = 0, frame = 0;
    {
        std::lock_guard lk(g_mu);
        m = g_metrics;
        have = g_have;
        at = g_read_ms;
        frame = g_read_frame;
    }
    const uint64_t now = now_ms();
    return uiscale::compute(have, m, now >= at ? now - at : 0, frame, overlay_w, overlay_h, user_scale(), text_scale);
}

}  // namespace kui
