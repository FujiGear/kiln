// SPDX-License-Identifier: MIT
// Host test of kiln.markers.map v1 (map_hits.cpp, abi/services/kiln_markers_map.h; GitHub issue 154): the rows a client
// step put on the map, copied out at the caller's stride with their owner, key, icon and position; argument errors; an
// empty step; the stop that clears them; a writer thread against readers.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "map_hits.h"

static int g_fail = 0, g_pass = 0;
#define CHECK(c, ...)                                         \
    do {                                                      \
        if (c) ++g_pass, std::printf("PASS " __VA_ARGS__);    \
        else ++g_fail, std::printf("FAIL " __VA_ARGS__);      \
        std::printf("\n");                                    \
    } while (0)

using namespace kmk;

int main() {
    MapHits h;
    uint32_t count = 99;
    uint64_t step = 99;
    CHECK(h.copy(nullptr, 0, &count, &step) == KILN_OK && count == 0 && step == 0, "nothing yet: 0 rows, step 0");
    CHECK(h.copy(nullptr, 0, nullptr, &step) == KILN_ERR_INVALID_ARGUMENT, "a null count is an invalid argument");
    KilnMarkerMapRow small{};
    small.size = sizeof small - 8;
    CHECK(h.copy(&small, 1, &count, &step) == KILN_ERR_INVALID_ARGUMENT, "a stride below v1 is an invalid argument");

    std::vector<MapHit> rows = {{KILN_MARKER_LOCAL, 0x8e313547u, 100.5, 20, 9000.25, "remove-base", "base:3"},
                                {KILN_MARKER_RECEIVED, 0xd486f2ceu, 4000, 0, 3000, "server-mod", "altar-7"}};
    h.publish(std::move(rows), 12);
    KilnMarkerMapRow out[4]{};
    out[0].size = sizeof(KilnMarkerMapRow);
    CHECK(h.copy(out, 4, &count, &step) == KILN_OK && count == 2 && step == 12, "two rows of step 12");
    CHECK(out[0].source == KILN_MARKER_LOCAL && out[0].icon_type == 0x8e313547u && out[0].position.x == 100.5 &&
              out[0].position.z == 9000.25 && std::strcmp(out[0].owner, "remove-base") == 0 &&
              std::strcmp(out[0].key, "base:3") == 0 && out[0].size == sizeof(KilnMarkerMapRow),
          "the first row: local, its icon, position, owner and key");
    CHECK(out[1].source == KILN_MARKER_RECEIVED && std::strcmp(out[1].owner, "server-mod") == 0 && out[1].position.x == 4000,
          "the second row: received");
    // a capacity smaller than the rows: count says all, the first ones are written
    KilnMarkerMapRow one[1]{};
    one[0].size = sizeof(KilnMarkerMapRow);
    CHECK(h.copy(one, 1, &count, &step) == KILN_OK && count == 2 && std::strcmp(one[0].key, "base:3") == 0,
          "capacity 1: count 2, the first written");
    // a larger stride: rows land at it, the tail of each untouched
    struct Wide {
        KilnMarkerMapRow r;
        uint32_t tail;
    } wide[2]{};
    wide[0].r.size = sizeof(Wide);
    wide[0].tail = wide[1].tail = 0x5a5a;
    CHECK(h.copy(&wide[0].r, 2, &count, &step) == KILN_OK && std::strcmp(wide[1].r.key, "altar-7") == 0 &&
              wide[0].tail == 0x5a5a && wide[1].tail == 0x5a5a && wide[1].r.size == sizeof(Wide),
          "a wider stride: rows at the caller's stride, tails untouched");
    // a key of 64 bytes is kept whole
    std::string k64(64, 'k');
    h.publish({{KILN_MARKER_LOCAL, 1, 0, 0, 0, std::string(64, 'n'), k64}}, 13);
    CHECK(h.copy(out, 4, &count, &step) == KILN_OK && count == 1 && std::strlen(out[0].key) == 64 &&
              std::strlen(out[0].owner) == 64,
          "64-byte owner and key fit with their NUL");
    // more rows than the table's maximum are cut (the store never has more)
    std::vector<MapHit> many(KILN_MARKERS_MAP_ROWS_MAX + 5, MapHit{KILN_MARKER_LOCAL, 1, 0, 0, 0, "m", "k"});
    h.publish(std::move(many), 14);
    CHECK(h.copy(nullptr, 0, &count, &step) == KILN_OK && count == KILN_MARKERS_MAP_ROWS_MAX, "at most 1024 rows");
    // ge-map-bits: a step whose map did not change keeps the rows and moves only the step; a different list does not
    CHECK(h.restep_if([](const std::vector<MapHit>& was) { return was.size() == KILN_MARKERS_MAP_ROWS_MAX; }, 15) &&
              h.copy(nullptr, 0, &count, &step) == KILN_OK && count == KILN_MARKERS_MAP_ROWS_MAX && step == 15,
          "the same rows again: kept, step 15");
    CHECK(!h.restep_if([](const std::vector<MapHit>&) { return false; }, 16) &&
              h.copy(nullptr, 0, &count, &step) == KILN_OK && step == 15,
          "other rows: not restepped (the caller publishes), the step stays 15");
    // the client world stops: cleared
    h.clear();
    CHECK(!h.restep_if([](const std::vector<MapHit>&) { return true; }, 17) &&
              h.copy(nullptr, 0, &count, &step) == KILN_OK && count == 0 && step == 0,
          "nothing published: no restep");
    CHECK(h.copy(out, 4, &count, &step) == KILN_OK && count == 0 && step == 0, "cleared at the world's stop");

    // a writer against readers: every copy sees one whole step
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};
    std::thread w([&] {
        for (uint64_t s = 1; s < 3000; ++s) {
            std::vector<MapHit> v(s % 7, MapHit{KILN_MARKER_LOCAL, static_cast<uint32_t>(s), double(s), 0, double(s), "o", "k"});
            h.publish(std::move(v), s);
        }
        stop = true;
    });
    std::vector<std::thread> readers;
    for (int i = 0; i < 3; ++i)
        readers.emplace_back([&] {
            KilnMarkerMapRow r[8]{};
            r[0].size = sizeof(KilnMarkerMapRow);
            while (!stop) {
                uint32_t n = 0;
                uint64_t st = 0;
                if (h.copy(r, 8, &n, &st) != KILN_OK) torn++;
                if (st && n != st % 7) torn++;
                for (uint32_t j = 0; j < n && j < 8; ++j)
                    if (r[j].icon_type != st || r[j].position.x != double(st)) torn++;
            }
        });
    w.join();
    for (auto& t : readers) t.join();
    CHECK(torn == 0, "a writer and three readers: no torn step");
    std::printf("map hits: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
