// SPDX-License-Identifier: MIT
// The history's allocation-failure path and snapshot cap on host threads; no game, hooks, or Windows emulation.
#include "../history.h"
#include <atomic>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>

thread_local bool reject_allocation = false;
void* operator new(std::size_t n) {
    if (reject_allocation) throw std::bad_alloc();
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

int main() {
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* text) { ++checks; if (!ok) { ++failed; std::printf("FAIL %s\n", text); } };
    kitems::MoveHistory h;
    h.start();
    const uint32_t first = 5000, second = 5001;
    const uint64_t before = h.mark(first);
    bool escaped = false;
    reject_allocation = true;
    try { h.moved(&first, 1); } catch (const std::bad_alloc&) { escaped = true; }
    reject_allocation = false;
    check(!escaped, "allocation failure must not escape into the game's commit");
    check(h.mark(first) != before && h.mark(second) != before,
          "allocation failure must invalidate every previously issued mark");
    h.moved(&first, 1);
    check(h.mark(first) > h.mark(second), "recording recovers after an allocation failure");

    std::barrier phase(2);
    std::thread worker([&] {
        for (int i = 0; i < 10000; ++i) {
            phase.arrive_and_wait();
            h.moved(&first, 1);
            phase.arrive_and_wait();
            phase.arrive_and_wait();
        }
    });
    const uint64_t neighbour = h.mark(second);
    for (int i = 0; i < 10000; ++i) {
        const uint64_t snapshot = h.now();
        phase.arrive_and_wait();
        phase.arrive_and_wait();
        check(h.mark_seen(first, snapshot) != h.mark(first), "a move during a read cannot hand out the new current mark");
        check(h.mark_seen(second, snapshot) == neighbour, "an unrelated move leaves the neighbour's mark alone");
        phase.arrive_and_wait();
    }
    worker.join();
    const uint64_t steady = h.mark(first);
    h.commit_begin();
    const uint64_t overlapping = h.now();
    check(h.mark_seen(first, overlapping) != steady && h.mark_seen(first, overlapping) != 0,
          "an active original commit must never return a usable or zero mark");
    h.commit_begin();
    h.commit_end();
    check(h.now() == kitems::MoveHistory::kStaleMark, "ending a nested commit cannot clear its parent's read guard");
    h.commit_end();
    check(h.mark_seen(first, overlapping) != steady, "a read begun inside a commit stays stale after it completes");
    check(h.mark_seen(first, h.now()) == steady, "the next read outside the commit is usable");
    const uint64_t idle = h.now();
    h.commit_begin();
    check(h.mark_seen(first, idle) == kitems::MoveHistory::kStaleMark,
          "a commit beginning after the snapshot but before its marks also makes the read stale");
    h.commit_end();
    std::printf("move history: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
