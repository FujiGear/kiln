// SPDX-License-Identifier: MIT
// gate: binder raw (the Native tier's read path: hooks_gate.cpp's classification of game data and its guarded copy)
// The parts of read_owned's path that make no system call themselves, shared by hooks_gate.cpp and the host test
// (tests/gate_raw_test.cpp, which models Windows' pages behind them; tests/hooks_gate_test.cpp runs the real ones):
//  - classify_span: the class of [a, a+n), the most restrictive class of the regions it covers, one `one(cur, &end)` per
//    region; it stops at the first unmapped one;
//  - classify_now: the class of the region holding `a` for memory outside the exe and the known modules (the heap, stacks,
//    mapped views), asked at the time of the call (one VirtualQuery). Codex R2-01: never remembered between reads. Such a
//    page can turn into a guard page, no-access or decommitted at any moment; a class remembered from an earlier read
//    (fix-step-perf's 250 ms region memo) let the copy touch it, and Windows clears PAGE_GUARD on that touch (a thread's
//    stack guard among them). Module images and the exe's sections are classified from Kiln's tables, as before;
//  - copy_whole: the guarded copy into the destination only once every byte was read, so a copy that faults part-way
//    (the memory changed after its class was asked) leaves the destination as it was; the copy into the destination is
//    guarded too, and a bounce buffer that cannot be allocated refuses the read before anything is copied (Codex R3-01);
//  - classify_live (fix-read-perf, 0.2.0-dev.32.1): classify_now without VirtualQuery's cost. VirtualQuery walks every
//    page after the asked one that shares its attributes to compute RegionSize: on Windows 0.55 ms at the start of a
//    344 MB uniform region and 5.3 ms in a 2.5 GB one (win1, Windows 11 26200), so an old mod reading the game's item
//    data every step took a player's client from 2.9 ms to 152 ms a step. classify_live asks about the pages the read
//    touches, at the time of the call, with one QueryWorkingSetEx (~0.28 µs on Windows whatever the region's size): a
//    page is touched only when that call says it is in the working set with a protection that reads. Guard, no-access,
//    decommitted and freed pages are never there (a guard or no-access page must fault on its first access, so its PTE
//    is never valid; Wine reports the same by construction), so the answer is as current as VirtualQuery's and nothing
//    is remembered that could let a read touch a page that turned guard or no-access. Any other answer (a page not in
//    the working set: trimmed, never touched, guard, no-access, gone) is asked of VirtualQuery now, as before. What is
//    remembered (RegionTypes) is only which memory is not an image, for the class's name (game data vs another
//    module's), dropped when a module loads or goes.
#pragma once
#include <algorithm>
#include <array>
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

// ---- classify_live (fix-read-perf) ----------------------------------------------------------------------------------
constexpr size_t kPageSize = 4096;
constexpr size_t kPageBatch = 16;                  // pages one QueryWorkingSetEx call asks about (64 KB of a longer read)
constexpr uint32_t kProtNoAccess = 0x01, kProtGuard = 0x100;  // PAGE_NOACCESS, PAGE_GUARD
constexpr uint32_t kProtExecute = 0xF0;            // PAGE_EXECUTE, _READ, _READWRITE, _WRITECOPY

// One page now, as QueryWorkingSetEx (NtQueryVirtualMemory's MemoryWorkingSetExInformation) tells it: valid = in the
// process's working set; prot its Win32 protection and shared whether it is shared, both only when valid
struct PageNow {
    bool valid = false;
    uint32_t prot = 0;
    bool shared = false;
};

// a page a read may touch now: in the working set with a protection that reads. A guard or no-access page is never valid
// (measured on Windows 11 26200 for touched, untouched, trimmed and stack guard pages; Wine's get_working_set_ex sets
// Valid only without VPROT_GUARD and with some access); the flags are checked as well all the same
inline bool touchable(const PageNow& p) { return p.valid && p.prot && !(p.prot & (kProtNoAccess | kProtGuard)); }
inline bool executable(uint32_t prot) { return (prot & kProtExecute) != 0; }

// what VirtualQuery said about the allocation holding an address, for RegionTypes: private or mapped memory (not an
// image), from its AllocationBase; `other` for an image, free memory or a failed query
enum class RegionKind : uint8_t { other, private_memory, mapped };
struct Queried {
    uintptr_t alloc = 0;  // AllocationBase
    RegionKind kind = RegionKind::other;
};

// The allocations one thread found are not images (VirtualQuery's Type: MEM_PRIVATE or MEM_MAPPED), from the allocation's
// base to the end of the run the query saw: only the class's name comes from here (game data, or another module's for
// executable memory, which the page's protection now tells). Whether a page may be touched never does. Dropped whole when
// `gen` moves (a module loaded or went: an image can take a freed allocation's addresses). A page of private memory that
// is shared now answers only when it is in no image now (classify_live's `image`, no walk): Windows' page combining shares
// identical private pages, system-wide (review, win1: within minutes, also pages read every 30 s), and asking VirtualQuery
// there walked the whole region at every read, as dev.32 did; an image mapped without the loader where a remembered
// private allocation was is still asked. The least recently used entry makes room for a new one (review: a first-in-first-
// out list forgot the thread's busiest allocation, the game's item data, after any 16 others, and its next read paid
// VirtualQuery's walk again: 29 µs a read on average on Windows); an entry whose addresses another allocation holds now
// is dropped when that one is put (its allocation is gone, and it would hide the new one from find).
template <size_t N>
class RegionTypes {
public:
    struct Entry {
        uintptr_t lo = 0, hi = 0;
        bool priv = false;
        uint64_t used = 0;  // when find or put last used it
    };

    const Entry* find(uintptr_t a, uint64_t gen) {
        if (gen != gen_) clear(), gen_ = gen;
        for (Entry& e : e_)
            if (e.hi && a >= e.lo && a < e.hi) return e.used = ++clock_, &e;
        return nullptr;
    }

    // [lo, hi): one allocation (lo its base) that is not an image; the same allocation seen again keeps the longer run
    void put(uintptr_t lo, uintptr_t hi, bool priv) {
        if (hi <= lo) return;
        Entry* slot = nullptr;
        for (Entry& e : e_)
            if (e.hi && e.lo == lo) slot = &e, hi = std::max(hi, e.hi);
        for (Entry& e : e_)
            if (e.hi && &e != slot && e.lo < hi && lo < e.hi) e = Entry{};  // another allocation's addresses: it is gone
        for (Entry& e : e_)
            if (!slot && !e.hi) slot = &e;
        if (!slot) {
            slot = &e_[0];
            for (Entry& e : e_)
                if (e.used < slot->used) slot = &e;
        }
        *slot = Entry{lo, hi, priv, ++clock_};
    }

    void drop(uintptr_t a) {
        for (Entry& e : e_)
            if (e.hi && a >= e.lo && a < e.hi) e = Entry{};
    }

    void clear() { e_ = {}; }

private:
    std::array<Entry, N> e_{};
    uint64_t clock_ = 0;
    uint64_t gen_ = 0;
};

// The class of [a, *end) for memory outside the exe and the known modules, a <= *end <= stop, at the time of the call:
//  - `pages(first, count, out)`: QueryWorkingSetEx for `count` (<= kPageBatch) pages from `first` (false: the call failed);
//  - `query(a, &lo, &hi, &queried)`: classify_now's VirtualQuery (the class of the run [lo, hi) holding `a`), and what it
//    says about the allocation for `types`;
//  - `query_below`: ask `query` instead of `pages` while the run `types` last saw from `a` is shorter than this (under Wine
//    VirtualQuery's walk is cheap for a short run and its QueryWorkingSetEx costs more; 0 on Windows);
//  - `gen`: the module count; 0 while the loader does not tell when modules load and go: `types` is not used then;
//  - `image(page)`: whether the page is in an image now (true when that cannot be told), asked for a shared page of private
//    memory only (MemoryImageInformation on Windows: one lookup, no walk; Wine never reports private memory shared).
// The pages from `a` that are touchable now and like the first (executable or not; shared in private memory only outside
// every image) answer game data (another module's when executable) without VirtualQuery; the rest of the span is the next
// call's. A first page that is not touchable now, memory `types` does not know, or a failed call: `query`, as classify_now.
template <size_t N, class Pages, class Query, class Image>
uint32_t classify_live(uintptr_t a, uintptr_t stop, uintptr_t* end, RegionTypes<N>& types, uint64_t gen, uintptr_t query_below,
                       Pages&& pages, Query&& query, Image&& image) {
    auto asked = [&] {
        uintptr_t lo = 0, hi = 0;
        Queried q;
        const uint32_t cls = query(a, &lo, &hi, &q);
        if (q.kind != RegionKind::other && q.alloc && q.alloc <= a && hi > a) types.put(q.alloc, hi, q.kind == RegionKind::private_memory);
        else types.drop(a);
        *end = hi;
        return cls;
    };
    const auto* t = gen ? types.find(a, gen) : nullptr;
    if (!t || t->hi - a < query_below) return asked();
    const bool priv = t->priv;
    const uintptr_t first = a & ~uintptr_t{kPageSize - 1};
    const uintptr_t last = (std::min(stop, t->hi) - 1) & ~uintptr_t{kPageSize - 1};
    const size_t count = std::min<size_t>(kPageBatch, (last - first) / kPageSize + 1);
    PageNow now[kPageBatch];
    if (!pages(first, count, now)) return asked();
    const bool exec = executable(now[0].prot);
    size_t k = 0;
    while (k < count && touchable(now[k]) && executable(now[k].prot) == exec &&
           !(priv && now[k].shared && image(first + k * kPageSize)))
        ++k;
    if (!k) return asked();
    *end = first + k * kPageSize;
    return exec ? KILN_GATE_RAW_OTHER_IMAGE : KILN_GATE_RAW_GAME_DATA;
}

}  // namespace kiln::hooks
