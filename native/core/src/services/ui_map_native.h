// SPDX-License-Identifier: MIT
// kiln.map v3's pure parts (abi/services/kiln_map.h; lane gel-native-map, guided by Worst Map, GreeneyeDS,
// worst-map-mod-enshrouded, MIT): the explored map's texel addressing and the zoom steps' sliding window. No game memory
// here: ui_map_native.cpp reads and writes the game's objects under its guards and calls these; the host test
// (tests/map_native_test.cpp) drives them on plain arrays.
#ifndef KILN_UI_MAP_NATIVE_H
#define KILN_UI_MAP_NATIVE_H
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace kiln::uivalues::mapnative {

// The explored map of one client world (FogOfWar, sigdb map.fog): tiles_x by tiles_z tiles, each (1 << edge_shift)
// texels a side stored row by row in (1 << tile_shift) bytes, one byte a texel; the tiles row by row. A texel is
// `texel` metres a side; column = x / texel, row = (depth - z) / texel (row 0 the north edge).
struct FogGrid {
    float texel = 0;  // metres a texel's side (1 / the game's texels-per-metre)
    float depth = 0;  // metres the map covers north
    uint32_t tiles_x = 0, tiles_z = 0;
    uint32_t edge_shift = 0, tile_shift = 0;

    bool valid() const {
        return std::isfinite(texel) && texel >= 0.5f && texel <= 64.0f && std::isfinite(depth) && depth > 0 &&
               depth <= 1.0e6f && tiles_x >= 1 && tiles_x <= 1024 && tiles_z >= 1 && tiles_z <= 1024 && edge_shift >= 1 &&
               edge_shift <= 8 && tile_shift == 2 * edge_shift;
    }
    uint32_t edge() const { return 1u << edge_shift; }
    uint32_t width() const { return tiles_x << edge_shift; }
    uint32_t height() const { return tiles_z << edge_shift; }
    uint64_t bytes() const { return static_cast<uint64_t>(tiles_x) * tiles_z << tile_shift; }
    // The byte of texel (column, row) in the texel block; false outside the grid.
    bool offset(uint32_t column, uint32_t row, uint64_t* out) const {
        if (column >= width() || row >= height()) return false;
        const uint32_t tx = column >> edge_shift, tz = row >> edge_shift, mask = edge() - 1;
        *out = ((static_cast<uint64_t>(tz) * tiles_x + tx) << tile_shift) +
               (static_cast<uint64_t>(row & mask) << edge_shift) + (column & mask);
        return true;
    }
};

// Copies texels [column, column + w) x [row, row + h) to out, `stride` bytes a row; texels outside the grid are 0.
// fetch(tile index, uint8_t* bytes) copies one whole tile ((1 << tile_shift) bytes) and says whether it could: each
// touched tile is fetched once. False: a fetch failed (out is then partly written).
template <class Fetch>
bool fog_copy(const FogGrid& g, Fetch&& fetch, uint32_t column, uint32_t row, uint32_t w, uint32_t h, uint8_t* out,
              uint32_t stride) {
    for (uint32_t j = 0; j < h; ++j) std::fill(out + static_cast<uint64_t>(j) * stride, out + static_cast<uint64_t>(j) * stride + w, uint8_t{0});
    if (!w || !h || column >= g.width() || row >= g.height()) return true;
    const uint32_t c1 = static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(column) + w, g.width()));
    const uint32_t r1 = static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(row) + h, g.height()));
    std::vector<uint8_t> tile(static_cast<size_t>(1) << g.tile_shift);
    for (uint32_t tz = row >> g.edge_shift; tz <= (r1 - 1) >> g.edge_shift; ++tz)
        for (uint32_t tx = column >> g.edge_shift; tx <= (c1 - 1) >> g.edge_shift; ++tx) {
            if (!fetch(static_cast<uint64_t>(tz) * g.tiles_x + tx, tile.data())) return false;
            const uint32_t x0 = std::max(column, tx << g.edge_shift), x1 = std::min(c1, (tx + 1) << g.edge_shift);
            const uint32_t z0 = std::max(row, tz << g.edge_shift), z1 = std::min(r1, (tz + 1) << g.edge_shift);
            for (uint32_t r = z0; r < z1; ++r) {
                const uint8_t* src = tile.data() + (static_cast<size_t>(r - (tz << g.edge_shift)) << g.edge_shift) +
                                     (x0 - (tx << g.edge_shift));
                std::copy(src, src + (x1 - x0), out + static_cast<uint64_t>(r - row) * stride + (x0 - column));
            }
        }
    return true;
}

// ---- the zoom steps' sliding window (Worst Map's ApplyMapZoomSteps, as a mechanism) ----
// The map's view has room for `room` scales (sigdb map.zoom) and a step index into them. A list longer than the room
// shows a window of it; when the index reaches the window's first or last step and the list goes on, the window moves one
// along and the index one back, so the scale at the index (the zoom) stays and the next step press goes on.
struct ZoomWindow {
    std::vector<float> list;  // the owner's scales in the view's order (the game's own order: see ui_map_native.cpp)
    uint32_t start = 0;       // the window's first scale in `list`
    bool active = false;      // the view holds our window (written at least once since the list was set)
};

// What the view should hold after this frame: `steps`/`count` (the view's now), `index` (its step index now).
struct ZoomWrite {
    bool write = false;    // write window() into the view, count and index
    uint32_t count = 0;    // the view's count to write
    uint64_t index = 0;    // the step index to write
};

inline uint32_t zoom_window_size(const ZoomWindow& z, uint32_t room) {
    return static_cast<uint32_t>(std::min<size_t>(z.list.size(), room));
}

// True when the view's scales are exactly the window's (the view is still ours).
inline bool zoom_window_shown(const ZoomWindow& z, uint32_t room, const float* steps, uint32_t count) {
    const uint32_t n = zoom_window_size(z, room);
    if (count != n || z.start + n > z.list.size()) return false;
    for (uint32_t i = 0; i < n; ++i)
        if (steps[i] != z.list[z.start + i]) return false;
    return true;
}

// One frame of the window. A view that does not hold the window (the map opened and the game wrote its own steps, or
// the list changed) takes the window at the list's scale nearest the view's current one (`scale_now`, the scale at the
// index); else the window slides at its ends.
inline ZoomWrite zoom_window_frame(ZoomWindow* z, uint32_t room, const float* steps, uint32_t count, uint64_t index,
                                   float scale_now) {
    ZoomWrite w;
    const uint32_t n = zoom_window_size(*z, room);
    if (n < 2) return w;
    const uint32_t len = static_cast<uint32_t>(z->list.size());
    if (!z->active || !zoom_window_shown(*z, room, steps, count)) {
        // the nearest scale of the list to the view's now; the window keeps it inside, as near its old place as it can
        uint32_t near = 0;
        for (uint32_t i = 1; i < len; ++i)
            if (std::fabs(std::log(z->list[i] / scale_now)) < std::fabs(std::log(z->list[near] / scale_now))) near = i;
        if (!(scale_now > 0) || !std::isfinite(scale_now)) near = std::min(z->start, len - 1);
        uint32_t start = std::min(z->start, len - n);
        if (near < start) start = near;
        if (near >= start + n) start = near - n + 1;
        z->start = start;
        z->active = true;
        w.write = true;
        w.count = n;
        w.index = near - start;
        return w;
    }
    const uint64_t i = std::min<uint64_t>(index, n - 1);
    if (i == n - 1 && z->start + n < len) {
        z->start += 1;
        w.write = true, w.count = n, w.index = i - 1;
    } else if (i == 0 && z->start > 0) {
        z->start -= 1;
        w.write = true, w.count = n, w.index = 1;
    }
    return w;
}

// The window's scales (zoom_window_size of them) to write.
inline const float* zoom_window_scales(const ZoomWindow& z) { return z.list.data() + z.start; }

// fog_range's owners: the newest owner's scale wins.
struct RangeEntry {
    uint64_t owner = 0;
    float scale = 1;
};
inline float range_in_force(const std::vector<RangeEntry>& e) { return e.empty() ? 1.0f : e.back().scale; }
inline void range_set(std::vector<RangeEntry>* e, uint64_t owner, float scale) {
    e->erase(std::remove_if(e->begin(), e->end(), [&](const RangeEntry& r) { return r.owner == owner; }), e->end());
    if (scale != 1.0f) e->push_back(RangeEntry{owner, scale});
}

}  // namespace kiln::uivalues::mapnative
#endif
