// SPDX-License-Identifier: MIT
// kiln.screen's backdrop on its own (backdrop.cpp): who asks, the fades, the ranges, threads against the render thread. tests/run.sh builds it with
// sanitizers. The pixels on a GPU: test_gpu.py.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "../backdrop.h"
#include "../core.h"

using namespace kscreen;

static int g_fails = 0;
static void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}
static bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

static float weight_at(Backdrop& b, double t, bool can_draw = true) {
    BackdropFrame f;
    return b.compose(t, can_draw, f) ? f.weight : 0.0f;
}

int main() {
    {
        const KilnScreenBackdrop d = kiln_screen_backdrop_defaults();
        check(sizeof(KilnScreenBackdrop) == 80 && sizeof(KilnScreenBackdropStatus) == 176 && sizeof(KilnScreenApi) == 72, "the sizes the mirrors check");
        check(d.mode == KILN_SCREEN_BACKDROP_BLUR && near(d.tint[0], 192 / 255.0f) && near(d.darken[3], 112 / 255.0f) && near(d.fade_in, 0.22f),
              "defaults: the game's frosted-glass tint and darkener, the design's 220 ms");
        const GpuLook g = to_gpu(d);
        // tint #c0c0c0 x darkener #909090 at 112/255, in linear light: about 0.36, which is the design's brightness 0.63 in sRGB terms
        check(near(g.gain[0], 0.5271f * (1 + (0.2789f - 1) * (112 / 255.0f)), 0.002f) && near(g.gain[3], 0.72f), "gain and saturation");
        check(near(g.shape[2], 0.6f) && near(g.shape[3], 0.4f), "the soft clip is the game's: 0.6 and 0.4");
    }
    {
        KilnScreenBackdrop b = kiln_screen_backdrop_defaults();
        b.strength = 7;
        b.fade_in = NAN;
        b.fade_out = -1;
        b.saturation = 9;
        b.tint[0] = 2;
        b.darken[3] = NAN;
        b.vignette_softness = 0;
        const KilnScreenBackdrop s = sanitize(b);
        check(s.strength == 1 && near(s.fade_in, 0.22f) && s.fade_out == 0 && s.saturation == 4 && s.tint[0] == 1 && near(s.darken[3], 112 / 255.0f) &&
                  s.vignette_softness > 0,
              "values are clamped, and a NaN reads as the default");
    }
    {
        check(soft_clip_scale(0.5f) == 1 && near(soft_clip_scale(1.0f) * 1.0f, 0.8f) && soft_clip_scale(1000.0f) * 1000.0f < 1.0f,
              "the soft clip: under 0.6 untouched, 1 becomes 0.8, nothing reaches 1");
    }
    {
        Backdrop bd;
        KilnScreenBackdrop b = kiln_screen_backdrop_defaults();
        b.mode = 7;
        check(!bd.ask(1, b) && bd.owners() == 0, "a mode that is neither BLUR nor DIM is refused");
        b = kiln_screen_backdrop_defaults();
        b.size = 8;
        check(!bd.ask(1, b), "a struct too small is refused");
    }
    {
        Backdrop bd;
        KilnScreenBackdrop b = kiln_screen_backdrop_defaults();
        b.fade_in = 1;
        b.fade_out = 2;
        check(!bd.active(), "nothing asked: not active");
        check(bd.ask(1, b) && bd.active() && bd.owners() == 1 && bd.asked_mode() == KILN_SCREEN_BACKDROP_BLUR, "an ask");
        check(weight_at(bd, 10.0, false) == 0 && weight_at(bd, 11.0, false) == 0, "while the pass cannot draw it its clock waits");
        check(near(weight_at(bd, 20.0), 0), "its clock starts at the first frame the pass can draw");
        check(near(weight_at(bd, 20.5), 0.5f), "half way up");
        check(near(weight_at(bd, 21.5), 1), "full");
        check(bd.let_go(1, false) && bd.active() && bd.owners() == 0 && bd.asked_mode() == KILN_SCREEN_BACKDROP_NONE, "let go: still fading");
        check(near(weight_at(bd, 22.5), 0.5f), "half way down its fade out");
        check(near(weight_at(bd, 23.5), 0) && !bd.active(), "then gone");
        check(!bd.let_go(1, false), "letting go twice says so");
        check(bd.ask(1, b) && near(weight_at(bd, 100.0), 0) && near(weight_at(bd, 100.25), 0.25f), "a new ask fades in from nothing again");
        check(bd.let_go(1, false) && near(weight_at(bd, 100.75), 0.0f) && !bd.active(), "a let go in the fade in fades from where it was");
    }
    {
        Backdrop bd;
        KilnScreenBackdrop b = kiln_screen_backdrop_defaults();
        b.fade_in = 0;
        b.fade_out = 5;
        bd.ask(1, b);
        check(near(weight_at(bd, 1.0), 1), "no fade in: full at once");
        bd.ask(1, b);
        check(bd.owners() == 1, "the same owner asking again is one owner");
        check(bd.let_go(1, true) && !bd.active() && near(weight_at(bd, 1.1), 0), "immediate: gone at once");
    }
    {
        Backdrop bd;
        KilnScreenBackdrop a = kiln_screen_backdrop_defaults(), d = kiln_screen_backdrop_defaults();
        a.fade_in = 0;
        a.fade_out = 1;
        a.strength = 0.5f;
        d.mode = KILN_SCREEN_BACKDROP_DIM;
        d.fade_in = 0;
        d.fade_out = 1;
        bd.ask(1, a);
        bd.ask(2, d);
        BackdropFrame f;
        check(bd.compose(1, true, f) && f.mode == KILN_SCREEN_BACKDROP_DIM && near(f.weight, 1) && bd.owners() == 2, "two owners: the latest call's parameters");
        bd.let_go(2, true);
        check(bd.compose(2, true, f) && f.mode == KILN_SCREEN_BACKDROP_BLUR && near(f.weight, 0.5f), "that owner lets go: the other's again");
        bd.let_go(1, false);
        check(bd.compose(2.5, true, f) && f.mode == KILN_SCREEN_BACKDROP_BLUR, "the last one lets go: it fades out with its own parameters");
        check(!bd.compose(10, true, f) && !bd.active(), "and ends");
    }
    {
        // asks and let-gos from other threads against a render thread
        Backdrop bd;
        std::atomic<bool> stop{false};
        std::thread render([&] {
            double t = 0;
            BackdropFrame f;
            while (!stop) {
                bd.compose(t, true, f);
                bd.active();
                t += 0.001;
            }
        });
        std::vector<std::thread> workers;
        for (int w = 0; w < 4; ++w)
            workers.emplace_back([&, w] {
                KilnScreenBackdrop b = kiln_screen_backdrop_defaults();
                for (int i = 0; i < 20000; ++i) {
                    bd.ask(static_cast<KilnOwner>(w + 1), b);
                    bd.asked_mode();
                    bd.let_go(static_cast<KilnOwner>(w + 1), (i & 1) != 0);
                }
            });
        for (auto& t : workers) t.join();
        stop = true;
        render.join();
        check(bd.owners() == 0, "threads against the render thread");
    }
    printf("%d failed\n", g_fails);
    return g_fails ? 1 : 0;
}
