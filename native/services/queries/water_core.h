// SPDX-License-Identifier: MIT
// kiln.queries water without the game (water.cpp asks the game; tests/water_test.cpp runs this on the host): the
// request's checks, the level search over an in-water test, and the per-step budget of those tests. The search is Town
// Portals 2.0.4's LevelAt (GreeneyeDS / Greeneye0, MIT; src/portal_water.cpp): 0.25 m steps up, then four halvings.
#pragma once
#include <cmath>
#include <cstddef>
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

// ---- water writes (since 0.2.0-dev.32.18) ----------------------------------------------------------------------------

// The scratch water_add hands the game's Add for its Result (the error byte first, the units added at sigdb's
// queries/water.add_added): larger than what Add writes on every known build.
constexpr size_t kWaterAddResultBytes = 64;  // kiln-game-value: not a game value: Kiln's own scratch size, checked against sigdb queries/water.add_added at start

// water_add (add) or water_remove: the numbers the game is given. The radius cap bounds the game's fill queue (its
// radius cubed); units at least one, the sphere flag Add's only.
inline bool valid_water_write(const KilnQueryWaterWriteRequest* r, bool add) {
    return r && r->size >= sizeof(KilnQueryWaterWriteRequest) && r->reserved == 0 &&
           (r->flags & ~(add ? KILN_QUERY_WATER_F_SPHERE : 0u)) == 0 && water_coord(r->at.x) && water_coord(r->at.y) &&
           water_coord(r->at.z) && std::isfinite(r->radius) && r->radius > 0 && r->radius <= KILN_QUERY_WATER_MAX_RADIUS &&
           r->units >= 1 && r->units <= KILN_QUERY_WATER_MAX_UNITS;
}

inline bool valid_water_box(const KilnQueryWaterBoxRequest* r) {
    if (!r || r->size < sizeof(KilnQueryWaterBoxRequest) || r->reserved != 0) return false;
    const double lo[3] = {r->min.x, r->min.y, r->min.z}, hi[3] = {r->max.x, r->max.y, r->max.z};
    for (int i = 0; i < 3; ++i)
        if (!water_coord(lo[i]) || !water_coord(hi[i]) || lo[i] > hi[i]) return false;
    return hi[0] - lo[0] <= KILN_QUERY_WATER_MAX_BOX && hi[2] - lo[2] <= KILN_QUERY_WATER_MAX_BOX;
}

// The simulation's area as the game's own code reads it (InArea, its area test, ClearBox): an origin and a size in cells
// (sigdb queries/water.origin, origin_z, size, size_z) and the cell's size in metres (queries/WaterCellSize). A point is
// inside when 0 <= world + origin * cell < size * cell on each axis.
struct WaterArea {
    int32_t origin[3];
    uint32_t size[3];
    float cell;
};

inline bool water_area_ok(const WaterArea& a) {
    return std::isfinite(a.cell) && a.cell > 0 && a.size[0] > 0 && a.size[1] > 0 && a.size[2] > 0;
}

// What ClearBox is given: {min xyz, 0, max xyz, 0} in world metres, 16-byte aligned (it reads them with movaps), and the
// same box in doubles for the caller.
struct WaterClamp {
    alignas(16) float box[8];
    KilnVec3 min, max;
};

// The box clamped to the area. ClearBox clamps each side once only (the min up to the area's start, the max down to its
// end) and walks the cells between with an unsigned count, so a box wholly past one side would walk about 4 billion
// columns: such a box (no overlap with the area) is refused here, and so is one that the game's own float sums would
// still see inverted after the clamp (a sliver at an edge). False: the box and the area do not meet.
inline bool water_clamp_box(const WaterArea& a, const KilnVec3& min, const KilnVec3& max, WaterClamp* out) {
    if (!water_area_ok(a)) return false;
    const double lo[3] = {min.x, min.y, min.z}, hi[3] = {max.x, max.y, max.z};
    double cmin[3], cmax[3];
    for (int i = 0; i < 3; ++i) {
        const double start = -static_cast<double>(a.origin[i]) * a.cell;
        const double end = (static_cast<double>(a.size[i]) - a.origin[i]) * a.cell;
        const double l = std::fmax(lo[i], start), h = std::fmin(hi[i], end);
        if (!(l <= h)) return false;
        const float fl = static_cast<float>(l), fh = static_cast<float>(h);
        // the game's sums, one float operation a statement (no fused multiply-add)
        const float offset = static_cast<float>(a.origin[i]) * a.cell;
        float rl = fl;
        rl = rl + offset;
        float rh = fh;
        rh = rh + offset;
        const float span = static_cast<float>(a.size[i]) * a.cell;
        if (rl <= 0.0f) rl = 0.0f;
        if (span <= rh) rh = span;
        if (!(rl <= rh)) return false;
        out->box[i] = fl;
        out->box[4 + i] = fh;
        cmin[i] = fl;
        cmax[i] = fh;
    }
    out->box[3] = out->box[7] = 0.0f;
    out->min = KilnVec3{cmin[0], cmin[1], cmin[2]};
    out->max = KilnVec3{cmax[0], cmax[1], cmax[2]};
    return true;
}

// Add's Result.error (AddCore, decompiled on server 27054986 and wired on four builds): 0 done (added may be 0), 2 out
// of memory, 3 the chunk is not active (the game asked for it) or the simulation is not running. Any other code is no
// answer Kiln knows: FAULT, and writes go off (fail closed).
inline uint32_t water_add_status(uint8_t error) {
    switch (error) {
        case 0: return KILN_QUERY_WATER_WRITE_DONE;
        case 2: return KILN_QUERY_WATER_WRITE_NO_MEMORY;
        case 3: return KILN_QUERY_WATER_WRITE_NOT_LOADED;
        default: return KILN_QUERY_WATER_WRITE_FAULT;
    }
}

inline const char* water_write_reason(uint32_t status) {
    switch (status) {
        case KILN_QUERY_WATER_WRITE_DONE: return "";
        case KILN_QUERY_WATER_WRITE_OUTSIDE: return "Outside";
        case KILN_QUERY_WATER_WRITE_NOT_LOADED: return "NotLoaded";
        case KILN_QUERY_WATER_WRITE_NO_MEMORY: return "OutOfMemory";
        case KILN_QUERY_WATER_WRITE_NOT_READY: return "WorldNotReady";
        case KILN_QUERY_WATER_WRITE_BUDGET: return "BudgetExceeded";
        default: return "Faulted";
    }
}

}  // namespace kq
