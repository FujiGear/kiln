// SPDX-License-Identifier: MIT
// kiln.content, host test (EMBER #3): the store's layout flag and what a flush per value cost. A joining game froze 7 to 8.5 s
// applying a content state of 10,997 changes: gd_item_path flushed the store before every item config value it resolved, so
// each value was a write batch of its own on the game's read-only item memory (a VirtualQuery and a VirtualProtect pair per
// value, "2583 change(s) ... 2310 VirtualProtect pairs"). Now a put made as a leaf value (StoreLeafPuts) leaves
// store_layout_pending as it is, and gd_item_path flushes only when it is set (gdundo_test.cpp checks that side).
//  - checks: leaf puts, other puts, drops, evaluations, flushes and resets against the flag and the flush count, over the real
//    store.cpp;
//  - the measurement: N values on N pages of a read-only mapping, written the way game.cpp's write_batch writes them (sorted,
//    clusters of neighbouring pages of at most 16, one mprotect pair each), once with a flush after every value (before) and
//    once with one flush at the end (after). Linux mprotect stands for VirtualProtect here (Proton maps it to it); Windows's own
//    cost is not measured (no game, no Windows run).
// store_layout_test.sh builds and runs it.
#include <windows.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include "../content.h"
#include "../store.cpp"

namespace kc {
const KilnApi* g_api = nullptr;
Engine E;
namespace {
Registry g_items;
uint64_t g_pairs = 0, g_batches = 0;  // mprotect pairs and write_batch calls (the measurement)
uintptr_t g_ro_lo = 0, g_ro_hi = 0;   // the read-only mapping: written through mprotect, as the game's item memory
}  // namespace
void logf(int, const char*, ...) {}
bool rd(uintptr_t address, void* out, size_t n) {
    if (!address) return false;
    std::memcpy(out, reinterpret_cast<const void*>(address), n);
    return true;
}
// game.cpp's write_batch on Linux: sorted, a cluster of neighbouring pages (at most 16, only pages that hold a write) made
// writable, written and made read-only again; memory outside the mapping is written directly.
size_t write_batch(std::vector<Write>& w, uintptr_t*) {
    ++g_batches;
    std::sort(w.begin(), w.end(), [](const Write& a, const Write& b) { return a.addr < b.addr; });
    const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    size_t done = 0, k = 0;
    while (k < w.size()) {
        if (w[k].addr < g_ro_lo || w[k].addr >= g_ro_hi) {
            std::memcpy(reinterpret_cast<void*>(w[k].addr), w[k].bytes, w[k].n);
            ++done, ++k;
            continue;
        }
        uintptr_t lo = w[k].addr & ~(page - 1), hi = (w[k].addr + w[k].n + page - 1) & ~(page - 1);
        size_t m = k + 1;
        while (m < w.size() && w[m].addr < g_ro_hi && (w[m].addr & ~(page - 1)) <= hi &&
               ((w[m].addr + w[m].n + page - 1) & ~(page - 1)) - lo <= 16 * page) {
            hi = std::max(hi, (w[m].addr + w[m].n + page - 1) & ~(page - 1));
            ++m;
        }
        if (mprotect(reinterpret_cast<void*>(lo), hi - lo, PROT_READ | PROT_WRITE) == 0) {
            ++g_pairs;
            for (size_t q = k; q < m; ++q) std::memcpy(reinterpret_cast<void*>(w[q].addr), w[q].bytes, w[q].n), ++done;
            mprotect(reinterpret_cast<void*>(lo), hi - lo, PROT_READ);
        }
        k = m;
    }
    return done;
}
Registry& reg(uint32_t) { return g_items; }
const Entry* Registry::get(uint32_t id) const {
    auto it = by_id.find(id);
    return it == by_id.end() ? nullptr : &entries[it->second];
}
const Field* Schema::find(const std::string&) const { return nullptr; }
KilnContentValue decode(const Field&, const uint8_t* b) {
    KilnContentValue v{};
    uint32_t x = 0;
    std::memcpy(&x, b, 4);
    v.type = KILN_CV_INT, v.i = x;
    return v;
}
std::string show(const Field&, const KilnContentValue& v) { return std::to_string(v.i); }
bool patch_code_byte(uintptr_t, uint8_t, uint8_t) { return false; }
}  // namespace kc

namespace {
using namespace kc;
int checks = 0, failures = 0;
void check(bool yes, const std::string& name) {
    ++checks;
    std::printf("  %s %s\n", yes ? "ok  " : "FAIL", name.c_str());
    if (!yes) ++failures;
}

constexpr KilnOwner SYNC = 77;
uint32_t g_scratch[64];  // ordinary writable memory for the checks
uintptr_t at(int i) { return reinterpret_cast<uintptr_t>(&g_scratch[i]); }

bool put(uintptr_t a, uint32_t v, KilnOwner o = SYNC) {
    uint8_t b[4];
    std::memcpy(b, &v, 4);
    return store_put(o, next_code_seq(), 1, 1, 0, -1, a, 4, b, "server sync");
}
void flush() {
    std::string e;
    store_flush(&e);
}
void fresh() {
    std::string e;
    store_reset(false, &e);
    for (int i = 0; i < 64; ++i) g_scratch[i] = 100 + i;
}

void flag() {
    fresh();
    check(!store_layout_pending(), "a fresh store: nothing pending");
    {
        StoreLeafPuts leaf;
        check(put(at(0), 7) && put(at(1), 8), "two values put as leaves");
    }
    check(!store_layout_pending(), "leaf values: no layout change pending");
    const uint64_t f0 = store_flush_count();
    flush();
    check(g_scratch[0] == 7 && g_scratch[1] == 8 && store_flush_count() == f0 + 1, "one flush writes both");
    flush();
    check(store_flush_count() == f0 + 1, "a flush with nothing to write does not count");

    put(at(2), 9);  // not a leaf: a list header, as far as the store knows
    check(store_layout_pending(), "a put outside StoreLeafPuts: pending");
    {
        StoreLeafPuts leaf;
        put(at(3), 10);
    }
    check(store_layout_pending(), "a leaf put after it: still pending");
    flush();
    check(!store_layout_pending() && g_scratch[2] == 9 && g_scratch[3] == 10, "the flush writes them and clears it");

    check(store_drop(SYNC, at(0)), "a drop");
    check(store_layout_pending(), "a drop: pending (a reset can be a list's)");
    flush();
    check(g_scratch[0] == 100 && !store_layout_pending(), "the drop is written: the game's value back");

    {
        StoreLeafPuts leaf;
        check(store_put_eval(SYNC, next_code_seq(), 1, 1, 0, -1, at(4), 4,
                             [](const uint8_t* below, uint8_t n, uint8_t* out, std::string*) { std::memcpy(out, below, n); return true; }, "eval"),
              "an evaluated layer inside StoreLeafPuts");
    }
    check(store_layout_pending(), "an evaluation is never a leaf put");
    std::string e;
    store_reset(false, &e);
    check(!store_layout_pending(), "a reset clears it");
}

// The measurement: n values of a content state, one per item, the items `stride` bytes apart in a read-only mapping.
struct Cost {
    double ms;
    uint64_t pairs, batches;
};
Cost apply(int n, size_t stride, bool flush_each) {
    std::string e;
    store_reset(false, &e);
    const size_t bytes = static_cast<size_t>(n) * stride + 4096;
    void* map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) throw std::runtime_error("mmap");
    for (int i = 0; i < n; ++i) *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(map) + static_cast<size_t>(i) * stride) = 250;
    mprotect(map, bytes, PROT_READ);
    g_ro_lo = reinterpret_cast<uintptr_t>(map), g_ro_hi = g_ro_lo + bytes;
    g_pairs = g_batches = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) {
        if (flush_each) flush();  // before: gd_item_path's flush ahead of every value it resolved
        StoreLeafPuts leaf;
        put(g_ro_lo + static_cast<size_t>(i) * stride, 1000 + static_cast<uint32_t>(i));
    }
    flush();  // the document's end
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    bool all = true;
    for (int i = 0; i < n; ++i) all = all && *reinterpret_cast<const uint32_t*>(g_ro_lo + static_cast<size_t>(i) * stride) == 1000u + i;
    const Cost c{ms, g_pairs, g_batches};
    store_reset(false, &e);
    munmap(map, bytes);
    g_ro_lo = g_ro_hi = 0;
    if (!all) throw std::runtime_error("a value did not land");
    return c;
}

void measure() {
    const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    for (const int n : {2583, 10997})
        for (const size_t stride : {page, 2 * page}) {
            const Cost before = apply(n, stride, true), after = apply(n, stride, false);
            std::printf("store layout bench: %d values %s: before (a flush per value) %.1f ms, %llu write batches, %llu mprotect pairs; "
                        "after (one flush) %.1f ms, %llu write batch, %llu mprotect pairs\n",
                        n, stride == page ? "on neighbouring pages" : "a page apart", before.ms, static_cast<unsigned long long>(before.batches),
                        static_cast<unsigned long long>(before.pairs), after.ms, static_cast<unsigned long long>(after.batches),
                        static_cast<unsigned long long>(after.pairs));
            check(after.batches == 1 && before.batches >= static_cast<uint64_t>(n), "one write batch for the whole document instead of one per value");
            check(after.pairs <= before.pairs, "no more protection pairs than before");
            if (stride == page) check(after.pairs * 15 <= static_cast<uint64_t>(n), "neighbouring pages share a pair (16 pages each)");
        }
}
}  // namespace

int main() {
    flag();
    measure();
    std::printf("store-layout-test: %s, %d checks\n", failures ? "FAIL" : "all passed", checks);
    return failures ? 1 : 0;
}
