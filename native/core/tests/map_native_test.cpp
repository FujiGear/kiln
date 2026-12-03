// SPDX-License-Identifier: MIT
// Host tests of kiln.map v3's pure parts (src/services/ui_map_native.h; lane gel-native-map): the explored map's texel
// addressing and copy against Worst Map's formula (GreeneyeDS, worst-map-mod-enshrouded, MIT: IsPositionExploredByCharacter),
// the zoom steps' sliding window, the discovery range's newest-owner rule. Run by test-ui-map.sh (ASan/UBSan).
#include <cstdio>
#include <cstring>
#include <vector>

#include "../src/services/ui_map_native.h"

using namespace kiln::uivalues::mapnative;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                      \
    do {                                      \
        if (cond) {                           \
            ++g_pass;                         \
        } else {                              \
            std::printf("FAIL " __VA_ARGS__); \
            std::printf("\n");                \
            ++g_fail;                         \
        }                                     \
    } while (0)

// Worst Map's byte for a world point (x, z): px = x >> 3, pz = (depth - z) >> 3, tile (pz >> 5) * tiles_x + (px >> 5),
// << 10, + (pz & 31) << 5 + (px & 31).
static size_t greeneye_offset(uint32_t tiles_x, float depth, int32_t wx, int32_t wz) {
    const int32_t px = wx >> 3, pz = static_cast<int32_t>(depth - static_cast<float>(wz)) >> 3;
    const uint32_t cx = static_cast<uint32_t>(px) >> 5, cz = static_cast<uint32_t>(pz) >> 5;
    const uint32_t lx = static_cast<uint32_t>(px) & 31u, lz = static_cast<uint32_t>(pz) & 31u;
    return (static_cast<size_t>(cz * tiles_x + cx) << 10) + (static_cast<size_t>(lz) << 5) + lx;
}

static void test_grid() {
    FogGrid g{8.0f, 10240.0f, 40, 40, 5, 10};
    CHECK(g.valid() && g.width() == 1280 && g.height() == 1280 && g.bytes() == 40ull * 40 * 1024, "grid: the measured shape");
    // every texel of a few world points lands where Worst Map reads it
    const int32_t pts[][2] = {{0, 10239}, {8, 10232}, {255, 10000}, {256, 9984}, {5000, 5000}, {10239, 1}, {3333, 7777}};
    for (const auto& p : pts) {
        uint64_t at = 0;
        const uint32_t col = static_cast<uint32_t>(p[0] / 8);
        const uint32_t row = static_cast<uint32_t>(static_cast<int32_t>(g.depth - static_cast<float>(p[1])) >> 3);
        CHECK(g.offset(col, row, &at) && at == greeneye_offset(40, g.depth, p[0], p[1]), "grid: (%d, %d) at Worst Map's byte",
              p[0], p[1]);
    }
    uint64_t at = 0;
    CHECK(!g.offset(1280, 0, &at) && !g.offset(0, 1280, &at), "grid: outside is refused");
    FogGrid bad = g;
    bad.tile_shift = 9;
    CHECK(!bad.valid(), "grid: a tile that is not edge x edge bytes is refused");
    bad = g;
    bad.texel = 0;
    CHECK(!bad.valid(), "grid: a zero texel is refused");
    bad = g;
    bad.tiles_x = 0;
    CHECK(!bad.valid(), "grid: no tiles is refused");
}

static void test_copy() {
    FogGrid g{8.0f, 512.0f, 2, 2, 5, 10};  // 64 x 64 texels in 4 tiles
    std::vector<uint8_t> block(g.bytes());
    for (uint32_t r = 0; r < g.height(); ++r)
        for (uint32_t c = 0; c < g.width(); ++c) {
            uint64_t at = 0;
            g.offset(c, r, &at);
            block[at] = static_cast<uint8_t>((r * 7 + c * 3) & 0xff);
        }
    // a rectangle across all four tiles and past the east and south edges
    const uint32_t col = 20, row = 25, w = 50, h = 45, stride = 64;
    std::vector<uint8_t> out(static_cast<size_t>(stride) * h, 0xee);
    int fetches = 0;
    auto fetch = [&](uint64_t tile, uint8_t* bytes) {
        ++fetches;
        if (tile >= 4) return false;
        std::memcpy(bytes, block.data() + (tile << g.tile_shift), size_t{1} << g.tile_shift);
        return true;
    };
    CHECK(fog_copy(g, fetch, col, row, w, h, out.data(), stride) && fetches == 4, "copy: each touched tile once");
    bool ok = true;
    for (uint32_t j = 0; j < h; ++j)
        for (uint32_t i = 0; i < w; ++i) {
            const uint32_t c = col + i, r = row + j;
            const uint8_t want = c < 64 && r < 64 ? static_cast<uint8_t>((r * 7 + c * 3) & 0xff) : 0;
            ok = ok && out[static_cast<size_t>(j) * stride + i] == want;
        }
    CHECK(ok, "copy: texels in the image's order, 0 outside the grid");
    bool tail = true;
    for (uint32_t j = 0; j < h; ++j)
        for (uint32_t i = w; i < stride; ++i) tail = tail && out[static_cast<size_t>(j) * stride + i] == 0xee;
    CHECK(tail, "copy: bytes past width in a row are not written");
    auto failing = [&](uint64_t, uint8_t*) { return false; };
    CHECK(!fog_copy(g, failing, 0, 0, 8, 8, out.data(), stride), "copy: a fetch that faults fails the copy");
    fetches = 0;
    CHECK(fog_copy(g, fetch, 64, 0, 8, 8, out.data(), stride) && fetches == 0 && out[0] == 0, "copy: outside the grid reads 0");
}

static void test_zoom_window() {
    // Worst Map's list (the game's order on the measured builds: the closest first) with a view of room 5
    ZoomWindow z;
    z.list = {64.0f, 32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.42f};
    const uint32_t room = 5;
    float view[8] = {16.0f, 8.0f, 4.0f, 2.0f};  // the game's own four, index 1 (8)
    uint32_t count = 4;
    uint64_t index = 1;
    ZoomWrite w = zoom_window_frame(&z, room, view, count, index, view[index]);
    CHECK(w.write && w.count == 5 && z.list[z.start + w.index] == 8.0f, "zoom: the view takes the window at its own scale");
    std::memcpy(view, zoom_window_scales(z), sizeof(float) * w.count);
    count = w.count, index = w.index;
    CHECK(zoom_window_shown(z, room, view, count), "zoom: the view holds the window");
    w = zoom_window_frame(&z, room, view, count, index, view[index]);
    CHECK(!w.write, "zoom: nothing to do inside the window");
    // press towards the wide end until the window's last step: it slides, the zoom stays
    float seen = 0;
    for (int press = 0; press < 12; ++press) {
        index = std::min<uint64_t>(index + 1, count - 1);
        const float before = view[index];
        w = zoom_window_frame(&z, room, view, count, index, before);
        if (w.write) {
            std::memcpy(view, zoom_window_scales(z), sizeof(float) * w.count);
            index = w.index;
            CHECK(view[index] == before, "zoom: a slide keeps the zoom (%g)", before);
        }
        seen = view[index];
    }
    CHECK(seen == 0.42f && z.start == 3, "zoom: the presses reach the list's last scale");
    for (int press = 0; press < 12; ++press) {
        index = index ? index - 1 : 0;
        const float before = view[index];
        w = zoom_window_frame(&z, room, view, count, index, before);
        if (w.write) std::memcpy(view, zoom_window_scales(z), sizeof(float) * w.count), index = w.index;
        seen = view[index];
    }
    CHECK(seen == 64.0f && z.start == 0, "zoom: and back to its first");
    // the map opens again with the game's steps: the window comes back at the view's scale
    const float game[4] = {16.0f, 8.0f, 4.0f, 2.0f};
    std::memcpy(view, game, sizeof game);
    count = 4, index = 3;
    w = zoom_window_frame(&z, room, view, count, index, view[index]);
    CHECK(w.write && z.list[z.start + w.index] == 2.0f, "zoom: a reopened map is taken at its scale (2)");
    // a list shorter than the room is written whole
    ZoomWindow s;
    s.list = {12.0f, 6.0f, 3.0f};
    w = zoom_window_frame(&s, room, game, 4, 0, 16.0f);
    CHECK(w.write && w.count == 3 && s.start == 0 && w.index == 0, "zoom: a short list fills the view (nearest 12)");
    ZoomWindow one;
    one.list = {5.0f};
    CHECK(!zoom_window_frame(&one, room, game, 4, 0, 16.0f).write, "zoom: one scale writes nothing");
}

static void test_range() {
    std::vector<RangeEntry> e;
    CHECK(range_in_force(e) == 1.0f, "range: the game's own without owners");
    range_set(&e, 1, 2.0f);
    range_set(&e, 2, 0.5f);
    CHECK(range_in_force(e) == 0.5f, "range: the newest owner wins");
    range_set(&e, 1, 3.0f);
    CHECK(range_in_force(e) == 3.0f, "range: setting again makes it the newest");
    range_set(&e, 1, 1.0f);
    CHECK(range_in_force(e) == 0.5f && e.size() == 1, "range: 1 drops the owner's");
    range_set(&e, 2, 1.0f);
    CHECK(range_in_force(e) == 1.0f && e.empty(), "range: none left");
}

int main() {
    test_grid();
    test_copy();
    test_zoom_window();
    test_range();
    std::printf("map_native_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
