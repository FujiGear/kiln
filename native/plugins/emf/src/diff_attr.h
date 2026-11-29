// SPDX-License-Identifier: MIT
// kiln-emf: EMF mods' in-place component writes attributed by comparing (dev.32 round 3, lane G5b; owner answer Q5, DESIGN
// 5.2 "diff attribution"). EMF hands its mods the component's own memory (get_component returns a writable pointer) and
// mods write through it inside their world callbacks (on_tick, run_on_world, on_event, a command, a result callback). EMF's
// semantics stay exactly as they are: the write lands in place at once. What changes is that Kiln sees it:
//  - the first get_component of a component inside one callback copies its bytes (a Frame per callback, per thread);
//  - when the callback returns, every tracked component whose bytes differ is one span, from its first changed byte to
//    its last, handed to `note` (kiln-emf: kiln.hooks note_owned under the mod's sub-owner "emf:<mod>": a raw entry of the
//    package with the bytes before and after, journaled, in Conflicts, reverted with compare-before-write when the package
//    goes); an unchanged component costs one compare;
//  - budget: 256 components and 64 KiB of copies per callback; past it a component is not tracked (counted in `over`, its
//    writes stay best effort, as before the Gate);
//  - a callback inside a callback (a command run from on_tick) has its own Frame; the bytes the inner one changed refresh the
//    outer one's copies, so a change is never attributed to both (and the outer one keeps its own writes).
// Shadow copies (the mod writing a copy that Kiln applies afterwards) were rejected in the design: they change EMF's
// in-place semantics and double the cost. Pure: no Windows, no game; reads go through a ReadFn (a fault guard in kiln-emf,
// a plain copy in the host test tests/diff_attr_test.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace kemf::diff {

constexpr uint32_t kMaxComponents = 256;   // per callback
constexpr uint32_t kMaxBytes = 64 * 1024;  // copied per callback
constexpr uint32_t kSlots = 512;           // the address index (open addressing, a power of two above kMaxComponents)

using ReadFn = bool (*)(void* dst, uintptr_t src, size_t n);

struct Entry {
    uintptr_t addr = 0;
    uint32_t size = 0, at = 0;  // at: its copy's offset in Frame::copy
    uint32_t hash = 0, entity = 0;
};

// One changed span of a tracked component: [addr + off, addr + off + len); before: the bytes at the first get, after: now.
struct Span {
    const Entry* entry = nullptr;
    uint32_t off = 0, len = 0;
    const uint8_t* before = nullptr;
    const uint8_t* after = nullptr;
};

class Frame {
public:
    Frame() { reset(); }
    void reset() {
        entries_.clear();
        copy_.clear();
        std::memset(slots_, 0, sizeof slots_);
        over = 0;
        over_bytes = 0;
    }
    bool empty() const { return entries_.empty(); }
    size_t tracked() const { return entries_.size(); }
    size_t bytes() const { return copy_.size(); }

    // The first get of the component at `addr` in this callback copies its `size` bytes; a later get of it is a lookup.
    // False when it is not tracked: over the budget, unreadable, size 0.
    bool track(uintptr_t addr, uint32_t size, uint32_t hash, uint32_t entity, ReadFn read) {
        if (!addr || !size) return false;
        uint32_t i = slot(addr);
        for (uint32_t probe = 0; slots_[i]; ++probe, i = (i + 1) & (kSlots - 1)) {
            if (entries_[slots_[i] - 1].addr == addr) return true;
            if (probe >= kSlots) return false;
        }
        if (entries_.size() >= kMaxComponents || size > kMaxBytes - copy_.size()) {
            ++over;
            over_bytes += size;
            return false;
        }
        Entry e;
        e.addr = addr, e.size = size, e.at = static_cast<uint32_t>(copy_.size()), e.hash = hash, e.entity = entity;
        copy_.resize(copy_.size() + size);
        if (!read(copy_.data() + e.at, addr, size)) {
            copy_.resize(e.at);
            return false;
        }
        entries_.push_back(e);
        slots_[i] = static_cast<uint32_t>(entries_.size());
        return true;
    }

    // At the callback's end: `note(const Span&)` for every tracked component whose bytes changed. A component that cannot
    // be read now is skipped (it is gone: nothing to attribute). Returns the number of spans.
    template <class Note>
    uint32_t finish(ReadFn read, Note&& note) {
        uint32_t spans = 0;
        now_.resize(copy_.size());
        for (const Entry& e : entries_) {
            uint8_t* now = now_.data() + e.at;
            const uint8_t* was = copy_.data() + e.at;
            if (!read(now, e.addr, e.size) || std::memcmp(now, was, e.size) == 0) continue;
            uint32_t lo = 0, hi = e.size;
            while (lo < hi && now[lo] == was[lo]) ++lo;
            while (hi > lo && now[hi - 1] == was[hi - 1]) --hi;
            Span s;
            s.entry = &e, s.off = lo, s.len = hi - lo, s.before = was + lo, s.after = now + lo;
            note(s);
            ++spans;
        }
        return spans;
    }

    // An inner callback's span [addr, addr + n), its bytes `before` (the inner copy) and `now`: this frame's copies take the
    // bytes the inner callback changed, so that change stays the inner mod's. Only those: a span runs from the first changed
    // byte to the last, and a byte inside it the inner callback left alone may hold this frame's own earlier write (review
    // of G5b: copying the whole span hid it, so it was never attributed nor reverted).
    void refresh(uintptr_t addr, const uint8_t* before, const uint8_t* now, size_t n) {
        for (const Entry& e : entries_) {
            const uintptr_t a = e.addr > addr ? e.addr : addr;
            const uintptr_t b = (e.addr + e.size < addr + n) ? e.addr + e.size : addr + n;
            if (a >= b) continue;
            uint8_t* mine = copy_.data() + e.at + (a - e.addr);
            for (uintptr_t i = 0; i < b - a; ++i)
                if (before[a - addr + i] != now[a - addr + i]) mine[i] = now[a - addr + i];
        }
    }

    uint32_t over = 0;        // components not tracked in this callback (over the budget)
    uint64_t over_bytes = 0;  // their bytes

private:
    static uint32_t slot(uintptr_t addr) {
        uint64_t x = static_cast<uint64_t>(addr);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33;
        return static_cast<uint32_t>(x) & (kSlots - 1);
    }
    std::vector<Entry> entries_;
    std::vector<uint8_t> copy_, now_;
    uint32_t slots_[kSlots];
};

}  // namespace kemf::diff
