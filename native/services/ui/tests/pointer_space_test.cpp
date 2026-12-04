// SPDX-License-Identifier: MIT
// Host test of pointer_space.h: Kiln's pointer while a Kiln screen has the mouse, without a window. Space maps the window's
// client coordinates onto the swapchain (exactly the identity when they are the same or either is unknown; a 150 % DPI
// override's 2560x1440 client area onto a 3840x2160 picture; unequal scales per axis); RawButtons pairs a left or right
// press's raw record with its button message (one press in either order, a late message after a lone record dropped, a
// lone record fed after kRawWaitMs or ahead of a later message, in order). input.cpp applies them in input_replay; the
// window procedure with them runs in window_input/harness.cpp (on Windows: win1).
#include "../pointer_space.h"

#include <cstdio>

using namespace kui::pointer;

namespace {
int g_fails = 0, g_checks = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    ++g_checks;
    if (!ok) ++g_fails;
}

void space() {
    const Space unknown{};
    check(unknown.identity() && unknown.map_px(1417) == 1417 && unknown.map_y(548.5f) == 548.5f,
          "no client size known: positions as they are");
    const Space no_display{2560, 1440, 0, 0};
    check(no_display.identity() && no_display.map_px(1417) == 1417, "no display size known: positions as they are");
    const Space same{3840, 2160, 3840, 2160};
    check(same.identity() && same.map_px(3839) == 3839 && same.map_py(-5) == -5 && same.map_x(12.25f) == 12.25f,
          "client area = swapchain: exactly the identity (also off the window)");
    const Space dpi150{2560, 1440, 3840, 2160};
    check(!dpi150.identity() && dpi150.map_px(1417) == 2126 && dpi150.map_py(548) == 822,
          "150 %: (1417, 548) of a 2560x1440 client area is (2126, 822) of a 3840x2160 picture (nearest pixel)");
    check(dpi150.map_x(1417) == 2125.5f && dpi150.map_y(548) == 822.0f, "150 %: the unrounded place for float positions");
    check(dpi150.map_px(0) == 0 && dpi150.map_px(2560) == 3840 && dpi150.map_py(1440) == 2160, "150 %: the corners");
    check(dpi150.map_px(-10) == -15, "150 %: a place left of the window stays left of the picture");
    const Space dpi125{3072, 1728, 3840, 2160};
    check(dpi125.map_px(1000) == 1250 && dpi125.map_py(1000) == 1250, "125 %");
    const Space skew{1000, 500, 2000, 2000};
    check(skew.map_px(10) == 20 && skew.map_py(10) == 40, "unequal scales per axis");
    const Space zero_h{2560, 0, 3840, 2160};
    check(zero_h.identity(), "a client area with a zero side counts as unknown");
}

void sizes() {
    const uint64_t s = pack_size(2560, 1440);
    check(size_w(s) == 2560 && size_h(s) == 1440, "the client size packs into one word and back");
    check(size_w(0) == 0 && size_h(0) == 0, "0: no size known");
    check(usable_size(0, 2560, 1440) && usable_size(2, 3840, 2160), "WM_SIZE restored / maximised: kept");
    check(!usable_size(1, 0, 0) && !usable_size(1, 2560, 1440), "WM_SIZE minimised: ignored");
    check(!usable_size(0, 0, 1440) && !usable_size(0, 2560, 0), "a zero side: ignored");
}

using Presses = std::vector<RawButtons::Press>;

void raw_buttons() {
    {
        RawButtons r;
        Presses before;
        check(r.message(0, true, 1000, &before) && before.empty(), "a message alone is fed at once");
        r.raw(0, true, 1000, 5000, 10, 10);
        Presses due;
        r.due(5000 + kRawWaitMs, &due);
        check(r.waiting() == 0 && due.empty(), "its raw record after it: a twin, never fed");
    }
    {
        RawButtons r;
        r.raw(0, true, 1000, 5000, 10, 10);
        Presses due;
        r.due(5000, &due);
        check(due.empty() && r.waiting() == 1, "a raw record waits for its message");
        Presses before;
        check(r.message(0, true, 1001, &before) && before.empty() && r.waiting() == 0,
              "its message: fed, the record dropped (one press)");
        r.due(5000 + kRawWaitMs, &due);
        check(due.empty(), "nothing left to feed");
    }
    {
        RawButtons r;
        r.raw(0, true, 1000, 5000, 30, 40);
        r.raw(0, false, 1008, 5008, 30, 40);
        Presses due;
        r.due(5000 + kRawWaitMs - 1, &due);
        check(due.empty(), "a lone record waits kRawWaitMs");
        r.due(5008 + kRawWaitMs, &due);
        check(due.size() == 2 && due[0].down && !due[1].down && due[0].button == 0 && due[0].x == 30 && due[0].y == 40 &&
                  due[0].time == 1000,
              "a click whose messages never came: its press and release, in order, at Kiln's pointer then");
        Presses before;
        check(!r.message(0, true, 1002, &before) && !r.message(0, false, 1009, &before) && before.empty(),
              "their messages arriving late anyway: dropped (no second press)");
        check(r.message(0, true, 2000, &before), "a later press's message: fed");
    }
    {
        RawButtons r;
        r.raw(1, true, 1000, 5000, 1, 2);  // a lone right press
        Presses before;
        check(r.message(0, true, 1600, &before) && before.size() == 1 && before[0].button == 1 && before[0].down &&
                  r.waiting() == 0,
              "a later message of another press: a lone record before it goes first (in order)");
    }
    {
        RawButtons r;
        Presses before;
        check(r.message(0, true, 1000, &before), "a message");
        r.raw(0, true, 1030, 5000, 0, 0);
        check(r.waiting() == 0, "its record 30 ms later: its twin (Windows' ticks)");
        r.raw(0, true, 1100, 5000, 0, 0);
        check(r.waiting() == 1, "a record 100 ms after a message: another press, waiting");
    }
    {
        RawButtons r;
        r.raw(0, true, 1000, 5000, 0, 0);
        Presses before;
        check(r.message(1, true, 1000, &before) && r.waiting() == 1 && before.empty(),
              "the right button's message is no twin of the left's record");
        check(r.message(0, false, 1000, &before) && r.waiting() == 1, "nor is a release of a press");
    }
    {
        RawButtons r;
        const uint32_t t = 0xFFFFFFF0u;
        r.raw(0, true, t, 5000, 0, 0);
        Presses before;
        check(r.message(0, true, t + 0x20u, &before) && r.waiting() == 0, "message times that wrap still pair");
    }
    {
        RawButtons r;
        r.raw(0, true, 1000, 5000, 0, 0);
        r.clear();
        Presses due;
        r.due(9000, &due);
        check(due.empty() && r.waiting() == 0, "clear (a capture's end) forgets what waits");
    }
}
}  // namespace

int main() {
    space();
    sizes();
    raw_buttons();
    std::printf("pointer_space_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
