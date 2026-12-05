// SPDX-License-Identifier: MIT
// kiln.queries water without the game (water.cpp asks the game; tests/water_test.cpp runs this on the host): the
// request's checks and the level search over an in-water test. The search is Town Portals 2.0.4's LevelAt (GreeneyeDS /
// Greeneye0, MIT; src/portal_water.cpp): 0.25 m steps up, then four halvings. Kiln counts no tests or writes a step
// (since 0.2.0-dev.32.17): the checks here are only what the game's own types and Kiln's own memory need.
#pragma once
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "services/kiln_queries.h"

namespace kq {

constexpr double kWaterStep = 0.25;  // metres a step up (Town Portals 2.0.4)
constexpr int kWaterHalvings = 4;    // the last step halved four times: about 1.6 cm

// Safety, not a cap: NaN and infinity are refused, and a coordinate must fit the game's 32.32 fixed point (an int64 with
// 32 fraction bits, water_fixed): past 2^31 m the conversion would overflow the int64.
inline bool water_coord(double v) { return std::isfinite(v) && std::fabs(v) < 2147483647.0; }

inline bool valid_water_request(const KilnQueryWaterRequest* r) {
    return r && r->size >= sizeof(KilnQueryWaterRequest) && r->reserved == 0 && water_coord(r->at.x) && water_coord(r->at.y) &&
           water_coord(r->at.z) && std::isfinite(r->max_rise) && r->max_rise >= 0 && water_coord(r->at.y + r->max_rise);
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
        if (r.probes != UINT32_MAX) ++r.probes; // diagnostic wire count, not a limit on the search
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

// ---- water writes (since 0.2.0-dev.32.17) ----------------------------------------------------------------------------

// The scratch water_add hands the game's Add for its Result (the error byte first, the units added at sigdb's
// queries/water.add_added): larger than what Add writes on every known build.
constexpr size_t kWaterAddResultBytes = 64;  // kiln-game-value: not a game value: Kiln's own scratch size, checked against sigdb queries/water.add_added at start

// water_add (add) or water_remove: the numbers the game is given. No cap on the radius or the amount (a large one is the
// game's work; its own out-of-memory answer is NO_MEMORY). Safety only: the radius must have a float value (the game
// takes an f32, and converting a double past FLT_MAX to float is undefined), and Add's units must fit the i32 its Result
// reports them in (Kiln reads a negative count there as an answer it does not know). Units at least one, the sphere
// flag Add's only.
inline bool valid_water_write(const KilnQueryWaterWriteRequest* r, bool add) {
    return r && r->size >= sizeof(KilnQueryWaterWriteRequest) && r->reserved == 0 &&
           (r->flags & ~(add ? KILN_QUERY_WATER_F_SPHERE : 0u)) == 0 && water_coord(r->at.x) && water_coord(r->at.y) &&
           water_coord(r->at.z) && std::isfinite(r->radius) && r->radius > 0 && r->radius <= FLT_MAX && r->units >= 1 &&
           (!add || r->units <= static_cast<uint32_t>(INT32_MAX));
}

// No cap on the box's size: water_clamp_box clamps it to the simulation's area before the game sees it. Safety only:
// finite coordinates in the game's range, min <= max.
inline bool valid_water_box(const KilnQueryWaterBoxRequest* r) {
    if (!r || r->size < sizeof(KilnQueryWaterBoxRequest) || r->reserved != 0) return false;
    const double lo[3] = {r->min.x, r->min.y, r->min.z}, hi[3] = {r->max.x, r->max.y, r->max.z};
    for (int i = 0; i < 3; ++i)
        if (!water_coord(lo[i]) || !water_coord(hi[i]) || lo[i] > hi[i]) return false;
    return true;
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

// The box clamped to the area (safety, not a cap: it stays for any box size). ClearBox clamps each side once only (the
// min up to the area's start, the max down to its end) and walks the cells between with an unsigned count, so a box
// wholly past one side would walk about 4 billion columns, out of the area's range: such a box (no overlap with the
// area) is refused here, and so is one that the game's own float sums would still see inverted after the clamp (a
// sliver at an edge). False: the box and the area do not meet.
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
// answer Kiln knows: FAULT, and writes go off (fail closed). Safety: this mapping is what keeps the game's own
// out-of-memory answer (a very large radius) a status instead of a guess.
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
        default: return "Faulted";
    }
}

}  // namespace kq
