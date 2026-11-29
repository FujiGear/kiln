// SPDX-License-Identifier: MIT
// Host test of the Native tier's region memo (src/services/region_memo.h, fix-step-perf): read_owned's classification asks
// the system once per region of game data while the answer is fresh (kKeepMs), and every time for anything else.
//  - one region read 1000 times: one query (the path without the memo, as before: 1000);
//  - the keep time: a stale answer is asked again; a region that is not game data is never remembered;
//  - more regions than the memo holds: the oldest makes room, every answer stays the region's own (its end included);
//  - a range over two regions (raw_classify's loop): one query each, then none.
// Run by test-region-memo.sh (ASan/UBSan).
#include <cstdio>
#include <cstdint>
#include <vector>

#include "services/region_memo.h"

namespace {

int g_fail = 0, g_pass = 0;
void check(bool ok, const char* what) {
    (ok ? g_pass : g_fail)++;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
}

constexpr uint32_t kData = 1, kUnmapped = 2, kCode = 3;

// a fake address space: regions [lo, hi) of a class; counts the queries (VirtualQuery's stand-in)
struct Space {
    struct R {
        uintptr_t lo, hi;
        uint32_t cls;
    };
    std::vector<R> regions;
    int queries = 0;
    uint32_t operator()(uintptr_t a, uintptr_t* lo, uintptr_t* hi) {
        ++queries;
        for (const R& r : regions)
            if (a >= r.lo && a < r.hi) return *lo = r.lo, *hi = r.hi, r.cls;
        return *lo = a, *hi = a + 4096, kUnmapped;
    }
};

using Memo = kiln::hooks::RegionMemo<4>;

uint32_t classify(Memo* m, Space& s, uintptr_t a, uint64_t now, uintptr_t* end) {
    return kiln::hooks::classify_remembered(m, a, now, end, kData, [&](uintptr_t x, uintptr_t* lo, uintptr_t* hi) { return s(x, lo, hi); });
}

void test_one_region() {
    Space s{{{0x10000, 0x90000, kData}}};
    Memo m;
    uintptr_t end = 0;
    int ok = 0;
    for (int i = 0; i < 1000; ++i) ok += classify(&m, s, 0x10000 + (i * 64) % 0x80000, 1000, &end) == kData && end == 0x90000;
    check(ok == 1000 && s.queries == 1, "1000 reads in one region of game data: one query, the same class and end each time");
    Space old{{{0x10000, 0x90000, kData}}};
    for (int i = 0; i < 1000; ++i) classify(nullptr, old, 0x10000 + i * 64, 1000, &end);
    check(old.queries == 1000, "without the memo (another path, as before): one query per read");
}

void test_keep_and_classes() {
    Space s{{{0x10000, 0x20000, kData}, {0x30000, 0x40000, kCode}}};
    Memo m;
    uintptr_t end = 0;
    classify(&m, s, 0x10010, 1000, &end);
    classify(&m, s, 0x10020, 1000 + Memo::kKeepMs - 1, &end);
    check(s.queries == 1, "inside the keep time: remembered");
    classify(&m, s, 0x10030, 1000 + Memo::kKeepMs, &end);
    check(s.queries == 2, "at the keep time: asked again");
    classify(&m, s, 0x10030, 1000 + Memo::kKeepMs + 1, &end);
    check(s.queries == 2, "the fresh answer is remembered again");
    for (int i = 0; i < 3; ++i) classify(&m, s, 0x30000 + i, 5000, &end);
    check(s.queries == 5, "a region that is not game data (code) is asked every time");
    for (uintptr_t i = 0; i < 3; ++i) check(classify(&m, s, 0x50000 + i, 5000, &end) == kUnmapped && end == 0x50000 + i + 4096, "unmapped: asked, never remembered");
    check(s.queries == 8, "unmapped memory is asked every time (it may be mapped a moment later)");
}

void test_more_regions_than_slots() {
    Space s;
    for (uintptr_t i = 0; i < 6; ++i) s.regions.push_back({0x100000 * (i + 1), 0x100000 * (i + 1) + 0x8000, kData});
    Memo m;
    uintptr_t end = 0;
    bool right = true;
    for (int round = 0; round < 3; ++round)
        for (uintptr_t i = 0; i < 6; ++i) {
            const uintptr_t a = 0x100000 * (i + 1) + 0x100;
            right = right && classify(&m, s, a, 1000, &end) == kData && end == 0x100000 * (i + 1) + 0x8000;
        }
    check(right, "six regions through four slots: every answer is its own region's (class and end)");
    check(s.queries == 18, "the oldest makes room: six regions in turn through four slots are asked each round");
    s.queries = 0;
    for (int i = 0; i < 100; ++i) classify(&m, s, 0x600100 + i, 1000, &end), classify(&m, s, 0x500100 + i, 1000, &end);
    check(s.queries == 0, "two regions used in turn stay remembered");
}

void test_range_over_two() {
    Space s{{{0x10000, 0x11000, kData}, {0x11000, 0x12000, kData}}};
    Memo m;
    auto range = [&](uintptr_t a, size_t n) {
        uint32_t worst = 0;
        for (uintptr_t cur = a, stop = a + n; cur < stop;) {
            uintptr_t end = 0;
            const uint32_t c = classify(&m, s, cur, 1000, &end);
            if (c > worst) worst = c;
            cur = end;
        }
        return worst;
    };
    check(range(0x10ff0, 32) == kData && s.queries == 2, "a read over two regions: one query each");
    check(range(0x10ff0, 32) == kData && s.queries == 2, "and none the next time");
}

}  // namespace

int main() {
    test_one_region();
    test_keep_and_classes();
    test_more_regions_than_slots();
    test_range_over_two();
    std::printf("region_memo_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
