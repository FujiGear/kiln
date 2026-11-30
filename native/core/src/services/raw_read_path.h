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
//    module's), dropped when a module loads or goes;
//  - ModuleTable (module-unload, 0.2.0-dev.32.2): the modules whose images are answered without a system call, forgotten
//    when the loader says one unloads, with a tombstone over its range until a module loads there (module_lookup,
//    classify_outside), and CallerCache, module_caller's memory of one thread.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <utility>
#include <vector>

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

// ---- the module table (module-unload, 0.2.0-dev.32.2) ------------------------------------------------------------------
// classify_one answers a module's image from this table without a system call (Kiln's image or another module's, to the
// image's end), and module_caller finds its callers' modules there. A module is added the first time an address in its
// image is asked about (VirtualQuery says image: module_at reads its header) and removed when the loader says it unloads
// (LdrRegisterDllNotification). Before 0.2.0-dev.32.2 it was never removed: a read where an unloaded DLL had been took the
// image's class without asking the system, over unmapped memory or whatever was mapped there next (a guard page touched,
// game data named another module's). The loader says so before it unmaps the image (Windows and Wine: DllMain's detach,
// the notification, then the unmap), and a lookup in between still finds an image there: it would add the module again
// and keep it past the unmap. So the unload leaves a tombstone over the image's range: an add that overlaps one is refused
// while it lives (the answer is given, not kept), and so is an add whose answer was asked before a load or an unload since
// (`seen`, the generation then: it may describe an image that is gone, or another one at the same base). A load over the
// range clears its tombstone, and the new module is added the normal way. At most kTombs tombstones live; the oldest whose
// image is gone makes room (review-mu: a FreeLibrary that unloads a module's dependencies tells them all before it unmaps
// the module itself), the oldest only when every image is still mapped (that drops only the guard against an add, never
// brings an entry back). A lookup that finds a module pays nothing for them (review-mu): no entry is ever kept under one.
// Every load and unload moves the generation (RegionTypes and module_caller's memory go with it).
constexpr uint32_t kDllLoaded = 1, kDllUnloaded = 2;  // LDR_DLL_NOTIFICATION_REASON_LOADED, _UNLOADED

// `Mod`: lo, hi (its image) and kiln (Kiln's own image), and whatever else the caller keeps (hooks_gate.cpp: the file name)
template <class Mod, size_t kTombs = 64>
class ModuleTable {
public:
    enum class Added : uint8_t { kept, tombstoned, moved };

    // `f(module)` for the module whose image holds `a`, under the table's shared lock (f copies what it needs); false: none.
    // No tombstone is looked at (review-mu: the read path's table hit, 0.2.0-dev.32's 5 FPS bug): an unload removed what its
    // tombstone covers and add() keeps nothing over one. KILN_DEBUG and the host test count an entry found under a live
    // tombstone (broken(): never), and answer it as a release build would
    template <class F>
    bool find(uintptr_t a, F&& f) const {
        std::shared_lock l(mu_);
        auto it = std::upper_bound(mods_.begin(), mods_.end(), a, [](uintptr_t x, const Mod& m) { return x < m.lo; });
        if (it == mods_.begin() || a >= std::prev(it)->hi) return false;
#if defined(KILN_DEBUG) || defined(KILN_RAW_READ_HOST_TEST)
        if (live_.load(std::memory_order_relaxed) && entombed_locked(a, a + 1)) broken_.fetch_add(1, std::memory_order_relaxed);
#endif
        f(*std::prev(it));
        return true;
    }

    // moves at every load and unload the loader tells (from 1)
    uint64_t gen() const { return gen_.load(std::memory_order_acquire); }

    // keeps `m` (one image: [m.lo, m.hi)) unless a tombstone overlaps it, or the generation moved since `seen` (gen() before
    // the system was asked about it); an entry it overlaps is an image that is gone (two images never overlap)
    Added add(const Mod& m, uint64_t seen) {
        std::unique_lock l(mu_);
        if (live_.load(std::memory_order_relaxed) && entombed_locked(m.lo, m.hi)) return Added::tombstoned;
        if (gen_.load(std::memory_order_relaxed) != seen) return Added::moved;
        const auto [first, last] = overlap_locked(m.lo, m.hi);
        mods_.insert(mods_.erase(first, last), m);
        return Added::kept;
    }

    // the loader's notification (on_module_change, its lock held: no allocation here): kDllUnloaded removes the entries over
    // [base, base + size) and leaves a tombstone over them; kDllLoaded clears the tombstones there and removes an entry there
    // (an older image's); anything else only moves the generation. `mapped(lo)`: whether an image is still mapped at a
    // tombstone's base (asked only with every slot in use, oldest first: the oldest whose image is gone makes room)
    template <class Mapped>
    void note(uint32_t reason, uintptr_t base, size_t size, Mapped&& mapped) {
        std::unique_lock l(mu_);
        const uint64_t g = gen_.load(std::memory_order_relaxed) + 1;
        if (base && (reason == kDllLoaded || reason == kDllUnloaded)) {
            uintptr_t lo = base, hi = base + std::max<size_t>(size, 1);
            const auto [first, last] = overlap_locked(lo, hi);
            if (reason == kDllUnloaded) {
                for (auto it = first; it != last; ++it) lo = std::min(lo, it->lo), hi = std::max(hi, it->hi);
                entomb_locked(lo, hi, g, mapped);
            } else {
                for (Tomb& t : tombs_)
                    if (t.hi && lo < t.hi && t.lo < hi) t = Tomb{};
            }
            mods_.erase(first, last);
            size_t n = 0;
            for (const Tomb& t : tombs_) n += t.hi != 0;
            live_.store(n, std::memory_order_relaxed);
        }
        gen_.store(g, std::memory_order_release);  // after the entry went: a reader that sees this generation finds none
    }

    size_t size() const {
        std::shared_lock l(mu_);
        return mods_.size();
    }
    size_t tombstones() const { return live_.load(std::memory_order_relaxed); }
    // entries find() met under a live tombstone (KILN_DEBUG and the host test only; 0 otherwise): a table that kept an add it
    // had to refuse
    size_t broken() const { return broken_.load(std::memory_order_relaxed); }
    bool entombed(uintptr_t a) const {
        std::shared_lock l(mu_);
        return entombed_locked(a, a + 1);
    }

private:
    struct Tomb {
        uintptr_t lo = 0, hi = 0;
        uint64_t gen = 0;  // the generation of its unload (the oldest makes room)
    };
    using It = typename std::vector<Mod>::iterator;

    // the entries that overlap [lo, hi): sorted by lo and never overlapping, so sorted by hi as well
    std::pair<It, It> overlap_locked(uintptr_t lo, uintptr_t hi) {
        const It first = std::partition_point(mods_.begin(), mods_.end(), [lo](const Mod& m) { return m.hi <= lo; });
        return {first, std::partition_point(first, mods_.end(), [hi](const Mod& m) { return m.lo < hi; })};
    }
    bool entombed_locked(uintptr_t lo, uintptr_t hi) const {
        for (const Tomb& t : tombs_)
            if (t.hi && lo < t.hi && t.lo < hi) return true;
        return false;
    }
    // a free slot, else the oldest tombstone whose image is gone (review-mu: the loader tells a FreeLibrary's dependencies
    // before it unmaps the module itself, so the oldest may be a module still in its window), else the oldest
    template <class Mapped>
    void entomb_locked(uintptr_t lo, uintptr_t hi, uint64_t g, Mapped& mapped) {
        Tomb* slot = nullptr;
        for (Tomb& t : tombs_)
            if (!slot && !t.hi) slot = &t;
        if (!slot) {
            std::array<Tomb*, kTombs> by_age;  // every slot in use: each holds a distinct generation
            for (size_t i = 0; i < kTombs; ++i) by_age[i] = &tombs_[i];
            std::sort(by_age.begin(), by_age.end(), [](const Tomb* x, const Tomb* y) { return x->gen < y->gen; });
            slot = by_age[0];
            for (Tomb* t : by_age)
                if (!mapped(t->lo)) {
                    slot = t;
                    break;
                }
        }
        *slot = Tomb{lo, hi, g};
    }

    mutable std::shared_mutex mu_;
    std::vector<Mod> mods_;  // sorted by lo
    std::array<Tomb, kTombs> tombs_{};
    std::atomic<size_t> live_{0};   // tombstones in use
    std::atomic<uint64_t> gen_{1};
    mutable std::atomic<size_t> broken_{0};
};

// module_at: the module whose image holds `a`, the table's, else `ask(a, &m)`'s (the system now: VirtualQuery and the
// image's header; false: no image there), kept in the table unless it refuses it. *kept: the answer is the table's (an
// answer not kept may be an image that is going: module_caller does not remember it)
template <class Mod, size_t T, class Ask>
bool module_lookup(ModuleTable<Mod, T>& mods, uintptr_t a, Mod* out, bool* kept, Ask&& ask) {
    *kept = mods.find(a, [out](const Mod& m) { *out = m; });
    if (*kept) return true;
    const uint64_t seen = mods.gen();  // before the system is asked
    Mod m;
    if (!ask(a, &m)) return false;
    *kept = mods.add(m, seen) == ModuleTable<Mod, T>::Added::kept;
    *out = std::move(m);
    return true;
}

// classify_one past the exe's sections: a module's image from the table without a system call (Kiln's or another
// module's, to its end), else classify_live. An unloaded module's addresses are never the table's: they are asked.
template <class Mod, size_t T, size_t N, class Pages, class Query, class Image>
uint32_t classify_outside(uintptr_t a, uintptr_t stop, uintptr_t* end, const ModuleTable<Mod, T>& mods, RegionTypes<N>& types,
                          uint64_t gen, uintptr_t query_below, Pages&& pages, Query&& query, Image&& image) {
    uintptr_t hi = 0;
    bool kiln = false;
    if (mods.find(a, [&](const Mod& m) { hi = m.hi, kiln = m.kiln; }))
        return *end = hi, kiln ? KILN_GATE_RAW_KILN_IMAGE : KILN_GATE_RAW_OTHER_IMAGE;
    return classify_live(a, stop, end, types, gen, query_below, pages, query, image);
}

// module_caller's memory, one per thread: the last module whose image held a return address (and its caller), and the last
// K return addresses found outside every module (and their caller). All of it goes when the generation moves (a module
// loaded or went: an image can take addresses that were JIT code or another module's); with generation 0 (the loader does
// not tell) the module is kept as before fix-read-perf, addresses outside every module are not. A module the table did not
// keep (module_lookup's *kept false: it is unloading, or a module loaded or went while it was asked) is not remembered.
template <class C, size_t K = 8>
class CallerCache {
public:
    // the caller remembered for `a` (null: look it up, then found())
    C* find(uintptr_t a, uint64_t gen) {
        if (gen != gen_) gen_ = gen, last_ = nullptr, outside_ = {}, unknown_ = nullptr;
        if (last_ && a >= lo_ && a < hi_) return last_;
        if (unknown_ && a && gen)
            for (const uintptr_t x : outside_)
                if (x == a) return unknown_;
        return nullptr;
    }

    // what the lookup after find(a, gen) found: a module's caller (known; [lo, hi) its image, kept: the table's), or the
    // caller of code outside every module
    void found(uintptr_t a, uint64_t gen, bool known, bool kept, uintptr_t lo, uintptr_t hi, C* c) {
        if (known && kept) lo_ = lo, hi_ = hi, last_ = c;
        else if (!known && a && gen) outside_[next_++ % K] = a, unknown_ = c;
    }

private:
    uintptr_t lo_ = 0, hi_ = 0;
    C* last_ = nullptr;
    uint64_t gen_ = 0;
    std::array<uintptr_t, K> outside_{};
    size_t next_ = 0;
    C* unknown_ = nullptr;
};

}  // namespace kiln::hooks
