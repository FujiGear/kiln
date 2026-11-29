// SPDX-License-Identifier: MIT
// gate: binder raw (the Native tier's read path: hooks_gate.cpp's classification of game data)
// The last few memory regions one thread asked the system about (fix-step-perf, dev.32): read_owned is a Gate raw view, and
// classifying its address cost two VirtualQuery calls per read (about 4 µs under Wine with eight job threads reading, the
// largest part of the Gate build's slower server step: an old mod's mid hooks read game data some 13,000 times a second).
// A region of committed, readable, non-executable private memory (game data) is remembered for kKeepMs, so the next read
// inside it is classified without a system call. Only game data is remembered: a region that is unmapped, reserved,
// guarded, executable or an image is asked again every time. What can change inside the keep time stays safe for a read:
// memory freed since is caught by the read's own guarded copy (KILN_ERR_UNAVAILABLE, the class's answer too).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace kiln::hooks {

template <size_t N>
class RegionMemo {
public:
    static constexpr uint64_t kKeepMs = 250;

    // the remembered class of the region holding `a` (and where that region ends) while its answer is fresh
    bool find(uintptr_t a, uint64_t now_ms, uintptr_t* end, uint32_t* cls) const {
        for (const Entry& e : e_)
            if (e.hi && a >= e.lo && a < e.hi && now_ms - e.at < kKeepMs) {
                *end = e.hi;
                *cls = e.cls;
                return true;
            }
        return false;
    }

    // remembers [lo, hi): a region the system just described (the oldest entry makes room)
    void put(uintptr_t lo, uintptr_t hi, uint32_t cls, uint64_t now_ms) {
        if (hi <= lo) return;
        for (Entry& e : e_)
            if (e.lo == lo) {
                e.hi = hi, e.cls = cls, e.at = now_ms;
                return;
            }
        e_[next_] = Entry{lo, hi, now_ms, cls};
        next_ = (next_ + 1) % N;
    }

    void clear() {
        e_ = {};
        next_ = 0;
    }

private:
    struct Entry {
        uintptr_t lo = 0, hi = 0;
        uint64_t at = 0;
        uint32_t cls = 0;
    };
    std::array<Entry, N> e_{};
    size_t next_ = 0;
};

// The class of the region holding `a` through `query(a, &lo, &hi)` (one system call: the region it describes and its class),
// remembered in `memo` when it is `remember` (game data). Null `memo`: asked every time (no read path, or another thread's).
template <size_t N, class Query>
uint32_t classify_remembered(RegionMemo<N>* memo, uintptr_t a, uint64_t now_ms, uintptr_t* end, uint32_t remember, Query&& query) {
    uint32_t cls = 0;
    if (memo && memo->find(a, now_ms, end, &cls)) return cls;
    uintptr_t lo = 0, hi = 0;
    cls = query(a, &lo, &hi);
    *end = hi;
    if (memo && cls == remember) memo->put(lo, hi, cls, now_ms);
    return cls;
}

}  // namespace kiln::hooks
