// SPDX-License-Identifier: MIT
// kiln.queries water without the game (water.cpp asks the game; tests/water_test.cpp runs this on the host): the
// request's checks, the level search over an in-water test, and the per-step budget of those tests. The search is Town
// Portals 2.0.4's LevelAt (GreeneyeDS / Greeneye0, MIT; src/portal_water.cpp): 0.25 m steps up, then four halvings.
#pragma once
#include <cmath>
#include <cstdint>

#include "services/kiln_queries.h"

namespace kq {

constexpr double kWaterStep = 0.25;  // metres a step up (Town Portals 2.0.4)
constexpr int kWaterHalvings = 4;    // the last step halved four times: about 1.6 cm

inline bool water_coord(double v) { return std::isfinite(v) && std::fabs(v) < 2147483647.0; }  // 32.32 fixed point

inline bool valid_water_request(const KilnQueryWaterRequest* r) {
    return r && r->size >= sizeof(KilnQueryWaterRequest) && r->reserved == 0 && water_coord(r->at.x) && water_coord(r->at.y) &&
           water_coord(r->at.z) && std::isfinite(r->max_rise) && r->max_rise >= 0 && r->max_rise <= KILN_QUERY_WATER_MAX_RISE;
}

// The most in-water tests one request can take: `at`, the steps up to max_rise, the halvings.
inline uint32_t water_probes_max(double max_rise) {
    if (!(max_rise > 0)) return 1;
    return 1 + static_cast<uint32_t>(std::ceil(max_rise / kWaterStep)) + kWaterHalvings;
}

inline int64_t water_fixed(double metres) { return static_cast<int64_t>(std::llround(metres * 4294967296.0)); }

struct WaterLevel {
    bool wet = false, surface = false, fault = false;
    double depth = 0;
    uint32_t probes = 0;
};

// `probe(rise)`: whether the point `rise` metres above `at` is under water (1), not (0), or the test faulted (-1).
template <class Probe>
WaterLevel water_level(double max_rise, Probe&& probe) {
    WaterLevel r;
    auto ask = [&](double rise) {
        ++r.probes;
        const int v = probe(rise);
        if (v < 0) r.fault = true;
        return v > 0;
    };
    if (!ask(0) || r.fault) return r;
    r.wet = true;
    if (!(max_rise > 0)) return r;
    double wet = 0, dry = -1;
    while (wet < max_rise) {
        const double next = std::fmin(wet + kWaterStep, max_rise);
        const bool under = ask(next);
        if (r.fault) return r;
        if (!under) {
            dry = next;
            break;
        }
        wet = next;
    }
    if (dry < 0) {
        r.depth = max_rise;  // the water goes on above the reach
        return r;
    }
    for (int i = 0; i < kWaterHalvings; ++i) {
        const double mid = 0.5 * (wet + dry);
        const bool under = ask(mid);
        if (r.fault) return r;
        (under ? wet : dry) = mid;
    }
    r.surface = true;
    r.depth = wet;
    return r;
}

// In-water tests per server step, shared by every caller (tick thread). A request is admitted only when its worst
// case fits; it is charged what it took.
class WaterBudget {
public:
    explicit WaterBudget(uint32_t per_step = KILN_QUERY_WATER_PROBES_PER_STEP) : per_step_(per_step) {}
    bool admit(uint32_t session, uint64_t step, uint32_t worst) {
        if (session != session_ || step != step_) session_ = session, step_ = step, used_ = 0;
        return worst <= per_step_ && used_ + worst <= per_step_;
    }
    void charge(uint32_t probes) { used_ += probes; }
    uint32_t used() const { return used_; }

private:
    uint32_t per_step_;
    uint32_t session_ = 0;
    uint64_t step_ = ~0ull;
    uint32_t used_ = 0;
};

}  // namespace kq
