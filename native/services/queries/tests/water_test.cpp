// SPDX-License-Identifier: MIT
// kiln.queries water's logic on the host (water_core.h): the request's checks, the level search over a fake water
// surface (Town Portals 2.0.4's 0.25 m steps and four halvings), a fault mid-search, and the per-step test budget.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "../water_core.h"

static int g_fail = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                             \
        }                                                                         \
    } while (0)

namespace {

KilnQueryWaterRequest req(double y, double rise) {
    KilnQueryWaterRequest r{};
    r.size = sizeof r;
    r.at = KilnVec3{100, y, 200};
    r.max_rise = rise;
    return r;
}

void requests() {
    auto r = req(10, 4);
    CHECK(kq::valid_water_request(&r));
    CHECK(!kq::valid_water_request(nullptr));
    auto b = r;
    b.size = 32;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.reserved = 1;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.max_rise = -0.1;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.max_rise = KILN_QUERY_WATER_MAX_RISE + 0.01;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.max_rise = NAN;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.at.x = INFINITY;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.at.z = -3e9;
    CHECK(!kq::valid_water_request(&b));
    b = r, b.max_rise = 0;
    CHECK(kq::valid_water_request(&b));
    CHECK(kq::water_probes_max(0) == 1);
    CHECK(kq::water_probes_max(1) == 1 + 4 + 4);
    CHECK(kq::water_probes_max(KILN_QUERY_WATER_MAX_RISE) == 1 + 64 + 4);
    CHECK(kq::water_probes_max(0.1) == 1 + 1 + 4);
    CHECK(kq::water_fixed(1.5) == (int64_t(3) << 31) && kq::water_fixed(-2.0) == -(int64_t(2) << 32));
}

// The surface `s` metres above `at`: a rise under it is wet.
auto surface(double s, int* calls = nullptr) {
    return [s, calls](double rise) -> int {
        if (calls) ++*calls;
        return rise < s ? 1 : 0;
    };
}

void levels() {
    // dry at `at`
    auto l = kq::water_level(4, surface(-1));
    CHECK(!l.wet && !l.surface && l.depth == 0 && l.probes == 1 && !l.fault);
    // wet, no rise asked: one test
    l = kq::water_level(0, surface(2));
    CHECK(l.wet && !l.surface && l.depth == 0 && l.probes == 1);
    // a surface 1.3 m up: steps to 1.25 wet, 1.5 dry, then four halvings of [1.25, 1.5]
    l = kq::water_level(4, surface(1.3));
    CHECK(l.wet && l.surface && !l.fault);
    CHECK(l.depth <= 1.3 && 1.3 - l.depth < 0.25 / 16 + 1e-9);
    CHECK(l.probes == 1 + 6 + 4);
    // deeper than the reach: depth = max_rise, no surface
    l = kq::water_level(2, surface(10));
    CHECK(l.wet && !l.surface && l.depth == 2 && l.probes == 1 + 8);
    // a reach that is no whole number of steps: the last step stops at max_rise
    l = kq::water_level(0.6, surface(0.55));
    CHECK(l.wet && l.surface && l.depth <= 0.55 && 0.55 - l.depth < 0.1 / 16 + 1e-9);
    CHECK(l.probes <= kq::water_probes_max(0.6));
    // the worst case is what water_probes_max says
    for (double s : {0.01, 0.24, 0.26, 3.33, 15.99, 16.0, 40.0}) {
        int calls = 0;
        l = kq::water_level(KILN_QUERY_WATER_MAX_RISE, surface(s, &calls));
        CHECK(int(l.probes) == calls && l.probes <= kq::water_probes_max(KILN_QUERY_WATER_MAX_RISE));
    }
    // a fault: the search stops at once
    int n = 0;
    l = kq::water_level(4, [&](double) { return ++n == 3 ? -1 : 1; });
    CHECK(l.fault && l.probes == 3);
    l = kq::water_level(4, [](double) { return -1; });
    CHECK(l.fault && !l.wet && l.probes == 1);
}

void budget() {
    kq::WaterBudget b(100);
    CHECK(b.admit(1, 10, 69));
    b.charge(69);
    CHECK(!b.admit(1, 10, 69));  // 69 + 69 > 100
    CHECK(b.admit(1, 10, 31));
    b.charge(5);
    CHECK(b.used() == 74);
    CHECK(b.admit(1, 11, 69) && b.used() == 0);  // a new step
    b.charge(69);
    CHECK(b.admit(2, 11, 69) && b.used() == 0);  // a new world
    CHECK(!b.admit(2, 12, 101));                 // never fits
}

}  // namespace

int main() {
    requests();
    levels();
    budget();
    if (g_fail) {
        std::fprintf(stderr, "water_test: %d failed\n", g_fail);
        return 1;
    }
    std::printf("water_test: ok\n");
    return 0;
}
