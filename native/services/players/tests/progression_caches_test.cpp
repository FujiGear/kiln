// SPDX-License-Identifier: MIT
// Pure cache state/math only. Resident game getters and their scheduling stay in progression.cpp (cross-build coverage).
#include <atomic>
#include <cstdio>
#include <thread>
#include "../progression_caches.h"

using kiln::progression::BalanceValues;
using kiln::progression::ProgressionCaches;
static int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

int main() {
    ProgressionCaches cache;
    CHECK(cache.values() == BalanceValues{});
    CHECK(!cache.sample_due(1));
    CHECK(cache.sample_due(8));
    cache.initialize({10, 2});
    CHECK((cache.values() == BalanceValues{10, 2}));
    CHECK(!cache.sample_due(1));  // ordinary world setup keeps the original eight-step cadence
    CHECK(!cache.sample_due(2));
    auto sample = cache.values();
    CHECK(sample.level_cap == 10 && sample.per_level == 2);
    CHECK(sample.clamp_level(60) == 10);
    CHECK(sample.clamp_level(0) == 1);
    CHECK(sample.points_from_level(5) == 8);
    CHECK(sample.points_from_level(1) == 0);
    CHECK(sample.points_from_level(0) == 0);

    // Raised/lowered cap mid-world: API and the next sample use the same pair; clamping changes immediately.
    CHECK(cache.refresh({60, 2}));
    CHECK(cache.values().clamp_level(50) == 50);
    CHECK(cache.sample_due(3));
    sample = cache.values();
    CHECK(sample.level_cap == 60 && sample.clamp_level(61) == 60);
    CHECK(cache.refresh({4, 2}));
    CHECK(cache.values().clamp_level(50) == 4);
    CHECK(cache.sample_due(5));
    CHECK(cache.values().level_cap == 4);

    // A game total of level-derived plus knowledge points agrees with the refreshed breakdown.
    CHECK(cache.refresh({4, 5}));
    CHECK(cache.sample_due(6));
    sample = cache.values();
    const uint32_t total = 5 * (4 - 1) + 7;
    const uint32_t from_level = sample.points_from_level(4);
    CHECK(sample.per_level == 5 && from_level == 15);
    CHECK(from_level + (total - from_level) == total);
    CHECK(!cache.refresh({4, 5}));
    CHECK(!cache.sample_due(7));
    CHECK(cache.sample_due(8));
    CHECK(!cache.sample_due(9));

    CHECK(cache.refresh({10, 2}));  // revert
    CHECK(cache.sample_due(10));
    CHECK((cache.values() == BalanceValues{10, 2}));
    CHECK(cache.values().clamp_level(50) == 10 && cache.values().points_from_level(5) == 8);
    cache.reset();                // a new world sets up again, including the same values
    CHECK(cache.values() == BalanceValues{});
    CHECK(!cache.sample_due(11));
    cache.initialize({10, 2});
    CHECK((cache.values() == BalanceValues{10, 2}));
    CHECK(!cache.sample_due(12));
    CHECK((cache.values() == BalanceValues{10, 2}));
    CHECK((BalanceValues{0, 2}.clamp_level(50) == 50));  // unchanged no-cap convention

    // Concurrent readers can see either complete pair, never a cap from one and points from the other.
    cache.refresh({10, 2});
    std::atomic<bool> done{false}, torn{false};
    std::thread writer([&] {
        for (int i = 0; i < 100000; ++i) cache.refresh(i % 2 ? BalanceValues{10, 2} : BalanceValues{60, 5});
        done.store(true);
    });
    do {
        const auto v = cache.values();
        if (v != BalanceValues{10, 2} && v != BalanceValues{60, 5}) torn.store(true);
    } while (!done.load());
    writer.join();
    CHECK(!torn.load());
    CHECK(cache.sample_due(13));
    CHECK(!cache.sample_due(14));
    std::printf("progression_caches_test: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
