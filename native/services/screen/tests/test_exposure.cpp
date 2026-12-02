// SPDX-License-Identifier: MIT
// The blurred backdrop's exposure levelling on its own (exposure.cpp): the measurement's reduction, the frame-rate independent adaptation, the
// clamps, a re-seed after the backdrop was away. tests/run.sh builds it with sanitizers. The measurement on a GPU and the pixels: test_gpu.py.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

#include "../exposure.h"

using namespace kscreen;

static int g_fails = 0;
static void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}
static bool near(double a, double b, double eps = 1e-5) { return std::fabs(a - b) <= eps; }

// IEEE half, round to nearest (the values here are exact in half)
static uint16_t to_half(float f) {
    if (f == 0) return 0;
    const uint16_t sign = f < 0 ? 0x8000 : 0;
    f = std::fabs(f);
    int e = 0;
    const float m = std::frexp(f, &e);  // f = m * 2^e, m in [0.5, 1)
    const int he = e - 1 + 15;
    const uint16_t mant = static_cast<uint16_t>(std::lround((m * 2 - 1) * 1024));
    return static_cast<uint16_t>(sign | (he << 10) | mant);
}

// A 16x16 grid of RGBA16F texels as the GPU's measure step leaves it: r the mean log2 luminance of its block, g the block's texel count.
static std::vector<uint16_t> grid(float log2_mean, float count) {
    std::vector<uint16_t> g(kExposureGrid * kExposureGrid * 4, 0);
    for (uint32_t i = 0; i < kExposureGrid * kExposureGrid; ++i) {
        g[i * 4 + 0] = to_half(log2_mean);
        g[i * 4 + 1] = to_half(count);
        g[i * 4 + 3] = to_half(1);
    }
    return g;
}

int main() {
    const ExposureTuning t = kExposureTuning;
    {
        check(t.min_gain < 1 && t.max_gain > 1 && t.strength > 0 && t.strength <= 1 && t.tau > 0 && t.target > 0 && t.reseed_gap > 0,
              "the tuning is sane: the gain can go both ways, within clamps");
        check(near(half_to_float(to_half(1.0f)), 1.0) && near(half_to_float(to_half(-3.25f)), -3.25) && near(half_to_float(0x7bff), 65504.0) &&
                  near(half_to_float(0x0001), std::ldexp(1.0, -24), 1e-12) && std::isinf(half_to_float(0x7c00)) && std::isnan(half_to_float(0x7e00)),
              "half floats decode (normal, negative, the largest, a subnormal, inf, NaN)");
    }
    {
        // the reduction: blocks weighted by their texel count, so an uneven split of the eighth is still its mean
        std::vector<uint16_t> g = grid(-2.0f, 6);
        g[0] = to_half(-6.0f);
        g[1] = to_half(256);
        float v = 0;
        check(reduce_measure(g.data(), kExposureGrid * kExposureGrid, &v), "a grid reduces");
        const double want = (-6.0 * 256 + -2.0 * 6 * 255) / (256 + 6 * 255);
        check(near(v, want, 1e-4), "to the count-weighted mean of its blocks' log2 luminance");
        std::vector<uint16_t> z = grid(-2.0f, 0);
        check(!reduce_measure(z.data(), kExposureGrid * kExposureGrid, &v), "no texels counted: no measurement");
        std::vector<uint16_t> n = grid(-2.0f, 4);
        n[4 * 7] = 0x7e00;  // NaN in one block
        check(!reduce_measure(n.data(), kExposureGrid * kExposureGrid, &v), "a NaN anywhere: no measurement (the gain stays as it was)");
    }
    {
        // the gain: the target over the adapted luminance, to the strength, clamped
        check(near(gain_for(std::log2(t.target)), 1.0, 1e-6), "a scene at the target: gain 1");
        const float stop_darker = std::log2(t.target) - 0.5f;
        check(near(gain_for(stop_darker), std::exp2(0.5 * t.strength), 1e-5), "half a stop darker: lifted by half a stop times the strength");
        check(near(gain_for(-20.0f), t.max_gain) && near(gain_for(std::log2(t.target) - 30), t.max_gain), "a black scene is lifted no more than max_gain (not to grey)");
        check(near(gain_for(4.0f), t.min_gain), "a very bright scene comes down no more than min_gain (not to mud)");
        check(gain_for(NAN) == 1.0f, "NaN: gain 1");
    }
    {
        Exposure e;
        check(!e.seeded() && e.gain() == 1.0f && e.measurements() == 0, "before any measurement: gain 1");
        e.measured(10.0, -5.0f);
        check(e.seeded() && near(e.adapted(), -5.0) && near(e.gain(), gain_for(-5.0f)), "the first measurement seeds it at once (no slow climb at the menu's open)");
        e.measured(10.5, -1.0f);
        const double k = 1 - std::exp(-0.5 / t.tau);
        check(near(e.adapted(), -5.0 + 4.0 * k, 1e-5), "then it moves by 1 - exp(-dt / tau) of the way, in log2");
        check(e.measurements() == 2 && near(e.last_measured(), -1.0), "and counts what it was given");
    }
    {
        // frame-rate independent: 30, 60 and 144 fps reach the same level after the same time
        double at[3];
        const int fps[3] = {30, 60, 144};
        for (int f = 0; f < 3; ++f) {
            Exposure e;
            e.measured(0.0, -6.0f);
            for (int i = 1; i <= fps[f]; ++i) e.measured(static_cast<double>(i) / fps[f], -2.0f);
            at[f] = e.adapted();
        }
        const double want = -2.0 - 4.0 * std::exp(-1.0 / t.tau);
        check(near(at[0], want, 1e-4) && near(at[1], want, 1e-4) && near(at[2], want, 1e-4), "30, 60 and 144 fps: the same level after a second");
        // an uneven frame rate as well
        Exposure e;
        e.measured(0.0, -6.0f);
        double now = 0;
        for (int i = 0; now < 1.0 - 1e-9; ++i) {
            now = std::min(1.0, now + (i % 3 == 0 ? 0.031 : 0.007));
            e.measured(now, -2.0f);
        }
        check(near(e.adapted(), want, 1e-4), "and with uneven frame times");
    }
    {
        // a lightning flash (a few frames much brighter) moves it a little, not all the way
        Exposure e;
        e.measured(0.0, -4.0f);
        for (int i = 1; i <= 6; ++i) e.measured(i / 60.0, 0.0f);
        check(e.adapted() < -3.5f && e.adapted() > -4.0f, "a 0.1 s flash of four stops moves the level less than half a stop");
    }
    {
        Exposure e;
        e.measured(0.0, -4.0f);
        e.measured(0.1, -4.0f);
        e.measured(0.1 + t.reseed_gap + 0.01, -1.0f);
        check(near(e.adapted(), -1.0), "away for longer than the re-seed gap (the menu was closed): the next measurement seeds again");
        e.measured(1.0, -6.0f);
        check(near(e.adapted(), -1.0) && e.measurements() == 3, "a frame a little older than the last, read back late: dropped");
        e.measured(0.05, -3.0f);
        check(near(e.adapted(), -1.0) && e.measurements() == 3 && e.seeds() == 2,
              "a frame more than the re-seed gap older, read back late: also dropped without re-seeding");
        e.measured(1.2, NAN);
        check(near(e.adapted(), -1.0) && e.measurements() == 3, "a NaN measurement is ignored");
        e.measured(1.3, 40.0f);
        check(e.last_measured() == kExposureLog2Max && e.adapted() <= kExposureLog2Max, "a measurement is clamped into range");
        e.reset();
        check(!e.seeded() && e.gain() == 1.0f, "reset: gain 1 until the next measurement");
    }
    {
        // kiln/config/screen.json "backdropExposure" (the text with its white space removed, as screen.cpp reads it)
        check(exposure_from_config("") && exposure_from_config("{\"enabled\":true}") && exposure_from_config("{\"backdropExposure\":true}"),
              "absent or true: on");
        check(!exposure_from_config("{\"backdropExposure\":false}") && !exposure_from_config("{\"backdropExposure\":0}") &&
                  !exposure_from_config("{\"backdropExposure\":0.0,\"enabled\":true}"),
              "false or 0: off");
        check(exposure_from_config("{\"backdropExposure\":1}") && exposure_from_config("{\"backdropExposure\":\"x\"}") &&
                  exposure_from_config("{\"backdropExposure\":null}"),
              "another number, or anything else: on (the switch has to be said to count)");
    }
    {
        // each seeding counts, so that the blur's smoothing writes the newly levelled picture over what it kept
        Exposure e;
        check(e.seeds() == 0, "no seeding yet");
        e.measured(0.0, -4.0f);
        e.measured(0.1, -3.0f);
        check(e.seeds() == 1, "the first measurement seeds once; the next ones adapt");
        e.measured(5.0, -2.0f);
        check(e.seeds() == 2, "a re-seed after the gap counts again");
        e.reset();
        e.measured(6.0, -2.0f);
        check(e.seeds() == 3, "and one after a reset");
    }
    {
        // the render thread measures while another reads the gain
        Exposure e;
        std::thread r([&] {
            for (int i = 0; i < 20000; ++i) (void)e.gain();
        });
        for (int i = 0; i < 20000; ++i) e.measured(i / 120.0, (i % 7) - 5.0f);
        r.join();
        check(e.seeded(), "measured and read on two threads");
    }
    printf("%s: %d failed\n", g_fails ? "FAIL" : "PASS", g_fails);
    return g_fails ? 1 : 0;
}
