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
//    (the memory changed after its class was asked) leaves the destination as it was; the copy into the destination is
//    guarded too, and a bounce buffer that cannot be allocated refuses the read before anything is copied (Codex R3-01).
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

// `copy(dst, src, n)`: a guarded copy of game memory that may stop part-way; `put(dst, tmp, n)`: the guarded copy from the
// bounce buffer into the caller's destination, false when that cannot be written (Codex R3-01: a plain memcpy's fault
// left kiln.gate raw_read, which has no handler, or became kiln.hooks' KILN_ERR_INTERNAL past the strict budget's refund;
// now it is the read's normal refusal, as 31.33's read answered KILN_ERR_NOT_FOUND); `scratch(n)`: the bounce buffer for
// more than the 512 bytes on the stack, null when it cannot be allocated: the read is refused before anything is copied
// (Codex R3-01: it was copied straight into the destination, so a source that faulted part-way left part of its bytes)
template <class Copy, class Put, class Scratch>
bool copy_whole(void* dst, uintptr_t src, size_t n, Copy&& copy, Put&& put, Scratch&& scratch) {
    unsigned char small[512];
    std::unique_ptr<unsigned char[]> big;
    unsigned char* tmp = small;
    if (n > sizeof small) {
        big = scratch(n);
        if (!big) return false;
        tmp = big.get();
    }
    return copy(tmp, src, n) && put(dst, tmp, n);
}

// the bounce buffer from the heap (out of memory: null)
inline std::unique_ptr<unsigned char[]> heap_scratch(size_t n) {
    return std::unique_ptr<unsigned char[]>(new (std::nothrow) unsigned char[n]);
}

}  // namespace kiln::hooks
