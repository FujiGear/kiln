// SPDX-License-Identifier: MIT
// gate: binder raw (the Native tier's read path: hooks_gate.cpp's classification of game data and its guarded copy)
// The parts of read_owned's path that make no system call themselves, shared by hooks_gate.cpp and the host test
// (tests/gate_raw_test.cpp, which models Windows' pages behind them):
//  - classify_span: the class of [a, a+n), the most restrictive class of the regions it covers, one `one(cur, &end)` per
//    region; it stops at the first unmapped one;
//  - classify_now: the class of the region holding `a` for memory outside the exe and the known modules (the heap, stacks,
//    mapped views), asked at the time of the call (one VirtualQuery). Codex R2-01: never remembered between reads. Such a
//    page can turn into a guard page, no-access or decommitted at any moment; a class remembered from an earlier read
//    (fix-step-perf's 250 ms region memo) let the copy touch it, and Windows clears PAGE_GUARD on that touch (a thread's
//    stack guard among them). Module images and the exe's sections are classified from Kiln's tables, as before;
//  - copy_whole: the guarded copy into the destination only once every byte was read, so a copy that faults part-way
//    (the memory changed after its class was asked) leaves the destination as it was.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

#include "../gate_internal.h"

namespace kiln::hooks {

// the most restrictive class first
inline int restrictiveness(uint32_t c) {
    switch (c) {
    case KILN_GATE_RAW_UNMAPPED: return 6;
    case KILN_GATE_RAW_KILN_IMAGE: return 5;
    case KILN_GATE_RAW_OTHER_IMAGE: return 4;
    case KILN_GATE_RAW_GAME_CODE: return 3;
    case KILN_GATE_RAW_GAME_RDATA: return 2;
    case KILN_GATE_RAW_GAME_DATA: return 1;
    default: return 7;
    }
}

template <class One>
uint32_t classify_span(uintptr_t a, size_t n, One&& one) {
    if (!a || !n || a + n < a) return KILN_GATE_RAW_UNMAPPED;
    uint32_t worst = KILN_GATE_RAW_GAME_DATA;
    bool first = true;
    for (uintptr_t cur = a, stop = a + n; cur < stop;) {
        uintptr_t end = 0;
        const uint32_t c = one(cur, &end);
        if (first || restrictiveness(c) > restrictiveness(worst)) worst = c;
        first = false;
        if (c == KILN_GATE_RAW_UNMAPPED) break;
        cur = end;
    }
    return worst;
}

// `query(a, &lo, &hi)`: the class of the region [lo, hi) holding `a`, from the system now
template <class Query>
uint32_t classify_now(uintptr_t a, uintptr_t* end, Query&& query) {
    uintptr_t lo = 0, hi = 0;
    const uint32_t cls = query(a, &lo, &hi);
    *end = hi;
    return cls;
}

// `copy(dst, src, n)`: a guarded copy that may stop part-way. Up to 512 bytes go through the stack, more through the heap
// (without it, out of memory: straight into the destination, as before)
template <class Copy>
bool copy_whole(void* dst, uintptr_t src, size_t n, Copy&& copy) {
    unsigned char small[512];
    std::unique_ptr<unsigned char[]> big;
    unsigned char* tmp = small;
    if (n > sizeof small) {
        big.reset(new (std::nothrow) unsigned char[n]);
        if (!big) return copy(dst, src, n);
        tmp = big.get();
    }
    if (!copy(tmp, src, n)) return false;
    std::memcpy(dst, tmp, n);
    return true;
}

}  // namespace kiln::hooks
