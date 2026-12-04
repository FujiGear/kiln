// SPDX-License-Identifier: MIT
// The display's scale and a live Windows display-scale change (display_scale.h): the scale rule vk.cpp uses at the game's
// swapchain, and the window messages (simulated as input.cpp's window procedure passes them) that make the next overlay
// frame work it out again. Host only: no game, Windows or GPU.
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "../display_scale.h"

namespace dpi = kui::dpi;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_fail;                                                   \
        }                                                               \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

// wParam of WM_DPICHANGED: the new DPI in both words (MAKEWPARAM(x, y))
static uint64_t dpi_wparam(uint32_t dpi) { return (static_cast<uint64_t>(dpi) << 16) | dpi; }

static void scale_rule() {
    // Windows' scale over 96 dpi, at 1080p
    CHECK(near(dpi::scale_of(96, 1080), 1.0f));
    CHECK(near(dpi::scale_of(120, 1080), 1.25f));
    CHECK(near(dpi::scale_of(144, 1080), 1.5f));
    CHECK(near(dpi::scale_of(192, 1080), 2.0f));
    // unknown DPI: 96; the height's share of 1440 when larger (Wine reports 96 dpi on large screens)
    CHECK(near(dpi::scale_of(0, 1080), 1.0f));
    CHECK(near(dpi::scale_of(96, 2160), 1.5f));
    CHECK(near(dpi::scale_of(144, 2160), 1.5f));
    CHECK(near(dpi::scale_of(192, 2160), 2.0f));
    // within 1..3 (Windows at 350 %, a nonsense height)
    CHECK(near(dpi::scale_of(336, 1080), 3.0f));
    CHECK(near(dpi::scale_of(48, 1080), 1.0f));
    CHECK(near(dpi::scale_of(96, NAN), 1.0f));
    CHECK(near(dpi::scale_of(96, -5), 1.0f));
}

static void simulated_messages() {
    dpi::Watch w;
    int asked = 0;
    uint32_t window_dpi = 96;
    auto ask = [&] {
        ++asked;
        return window_dpi;
    };
    auto no_monitor = [] { return static_cast<const void*>(nullptr); };
    float s = -1;
    // nothing seen: the frame keeps its scale
    CHECK(!w.pending());
    CHECK(!w.take(1080, ask, &s) && s == -1 && asked == 0);
    // a message the scale does not follow
    dpi::on_message(w, 0x0200 /* WM_MOUSEMOVE */, 0, no_monitor);
    CHECK(!w.pending());

    // the player sets Windows to 150 %: WM_DPICHANGED with 144 dpi; the next frame has 1.5 without asking the window
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(144), no_monitor);
    CHECK(w.pending());
    CHECK(w.take(1080, ask, &s) && near(s, 1.5f) && asked == 0);
    // taken once: the frame after keeps it
    s = -1;
    CHECK(!w.take(1080, ask, &s) && s == -1);
    // back to 100 %: 1.0 (the clamp keeps the display part at 1 or more)
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(96), no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.0f));
    // 200 % on a 4K picture
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(192), no_monitor);
    CHECK(w.take(2160, ask, &s) && near(s, 2.0f));
    // several before a frame: the last wins
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(192), no_monitor);
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(120), no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.25f) && asked == 0);
    // a DPI of 0 in the message: the window's own is asked at the frame start
    window_dpi = 144;
    dpi::on_message(w, dpi::kDpiChanged, 0, no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.5f) && asked == 1);

    // the desktop's resolution or monitors changed: the window's DPI asked again
    window_dpi = 120;
    dpi::on_message(w, dpi::kDisplayChange, 0, no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.25f) && asked == 2);
    // a later WM_DPICHANGED beats the earlier ask, and the other way round
    dpi::on_message(w, dpi::kDisplayChange, 0, no_monitor);
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(192), no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 2.0f) && asked == 2);
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(192), no_monitor);
    dpi::on_message(w, dpi::kDisplayChange, 0, no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.25f) && asked == 3);
    // the window cannot say (0): 96
    window_dpi = 0;
    dpi::on_message(w, dpi::kDisplayChange, 0, no_monitor);
    CHECK(w.take(1080, ask, &s) && near(s, 1.0f) && asked == 4);

    // The first observed monitor is queried (it may already differ from the swapchain's); onto another, asked again;
    // moves on the same one, nothing.
    int a = 0, b = 0;
    const void* mon = &a;
    auto monitor = [&] { return mon; };
    window_dpi = 144;
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(w.pending());
    CHECK(w.take(1080, ask, &s) && near(s, 1.5f) && asked == 5);
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(!w.pending());
    mon = &b;
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(w.pending());
    CHECK(w.take(1080, ask, &s) && near(s, 1.5f) && asked == 6);
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(!w.pending());
    // a monitor that cannot be told (null): nothing, and the last one known stays
    mon = nullptr;
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(!w.pending());
    mon = &b;
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(!w.pending());
    mon = &a;
    dpi::on_message(w, dpi::kPosChanged, 0, monitor);
    CHECK(w.pending());
}

// The swapchain's monitor is not seeded into Watch. The first position message may already be a move to a second
// monitor (especially when Wine does not deliver WM_DPICHANGED), so it must query the current DPI, not assume a baseline.
static void first_monitor_move() {
    dpi::Watch w;
    int monitor = 0, asks = 0, rebuilds = 0;
    float scale = 1.0f;
    auto frame = [&] {
        float next = 0;
        if (w.take(1080, [&] { ++asks; return 192u; }, &next) && next != scale) {
            scale = next;
            ++rebuilds;
        }
    };
    dpi::on_message(w, dpi::kPosChanged, 0, [&] { return &monitor; });
    frame();
    CHECK(near(scale, 2.0f) && asks == 1 && rebuilds == 1);
    for (int i = 0; i < 1000; ++i) {
        dpi::on_message(w, dpi::kPosChanged, 0, [&] { return &monitor; });
        frame();
    }
    CHECK(asks == 1 && rebuilds == 1);  // movement on that monitor never rebuilds per move
    dpi::on_message(w, dpi::kDisplayChange, 0, [] { return nullptr; });
    frame();
    CHECK(asks == 2 && rebuilds == 1);  // an unchanged queried scale does not rebuild either
}

// An event posted while the render thread queries a consumed DISPLAYCHANGE remains for the next safe frame.
static void message_during_take() {
    dpi::Watch w;
    w.display_changed();
    float scale = 0;
    CHECK(w.take(1080, [&] { w.dpi_changed(192); return 144u; }, &scale) && near(scale, 1.5f));
    CHECK(w.pending());
    CHECK(w.take(1080, [] { return 96u; }, &scale) && near(scale, 2.0f));
    CHECK(!w.take(1080, [] { return 96u; }, &scale));
}

// The window thread notes, the render thread takes: every change noted is seen by a frame start, none twice.
static void two_threads() {
    dpi::Watch w;
    std::atomic<bool> done{false};
    int taken = 0;
    float last = 0;
    std::thread render([&] {
        for (;;) {
            const bool end = done.load(std::memory_order_acquire);
            float s = 0;
            if (w.take(1080, [] { return 96u; }, &s)) {
                ++taken;
                last = s;
            }
            if (end) break;
        }
    });
    for (int i = 0; i < 20000; ++i) dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(i % 2 ? 144 : 192), [] { return nullptr; });
    dpi::on_message(w, dpi::kDpiChanged, dpi_wparam(120), [] { return nullptr; });
    done.store(true, std::memory_order_release);
    render.join();
    float s = 0;
    if (w.take(1080, [] { return 96u; }, &s)) last = s, ++taken;
    CHECK(taken >= 1);
    CHECK(near(last, 1.25f));  // the last change is the one the frames end with
    CHECK(!w.pending());
}

int main() {
    scale_rule();
    simulated_messages();
    first_monitor_move();
    message_during_take();
    two_threads();
    std::printf("display_scale_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
