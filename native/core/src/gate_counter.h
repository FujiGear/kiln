/* SPDX-License-Identifier: MIT
 * Kiln-internal: per-use counts on hot paths (lane G10; DESIGN 4.3, "one counter increment per event write"). A per-use
 * point (a tool's wear debit, a tool action's stroke) runs on the game's worker threads, many times a second: it bumps a
 * lock-free counter of the owner whose rule it applied, and the service flushes the counts into the Gate's event writer
 * at the turn (kiln::gate::events::Kind::flush, gate_events.h), so Conflicts counts per (event field, mod) without a lock
 * or an allocation per use. Header-only, no dependencies: logic headers that are host-tested include it as they are.
 */
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace kiln::gate {

class UseCounter {
public:
    static constexpr size_t kSlots = 64;  // owners per counter for the process (a slot is never freed: owners are few)

    // Any thread, lock-free: one use by `owner` (a probe of up to 64 slots, one relaxed add; the first use of an owner
    // claims its slot with one compare-exchange). False: no owner, or 64 other owners hold every slot (counted).
    bool bump(uint64_t owner) noexcept {
        if (!owner) return false;
        size_t i = static_cast<size_t>((owner * 0x9E3779B97F4A7C15ull) >> 58);  // 6 bits: 0..63
        for (size_t n = 0; n < kSlots; ++n, i = (i + 1) & (kSlots - 1)) {
            Slot& s = slots_[i];
            uint64_t o = s.owner.load(std::memory_order_acquire);
            if (o == 0) {
                uint64_t expect = 0;
                if (s.owner.compare_exchange_strong(expect, owner, std::memory_order_acq_rel)) o = owner;
                else o = expect;
            }
            if (o == owner) {
                s.count.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    // The flushing thread: fn(owner, count, slot) for each owner with uses since the last take; the counts are taken
    // (exchanged to 0). fn returns how many it used; the rest is given back for the next take.
    template <class Fn>
    void take(Fn&& fn) {
        for (Slot& s : slots_) {
            const uint64_t n = s.count.exchange(0, std::memory_order_acq_rel);
            if (!n) continue;
            const uint64_t used = fn(s.owner.load(std::memory_order_acquire), n, static_cast<const void*>(&s));
            if (used < n) s.count.fetch_add(n - used, std::memory_order_relaxed);
        }
    }

    // the uses not counted for want of a slot
    uint64_t dropped() const noexcept { return dropped_.load(std::memory_order_relaxed); }
    // the slots' memory: a flush's dispatch contexts are its slots
    const void* base() const noexcept { return slots_; }
    size_t bytes() const noexcept { return sizeof slots_; }
    // every owner's uses since the last take (tests and status; not taken)
    uint64_t pending() const noexcept {
        uint64_t t = 0;
        for (const Slot& s : slots_) t += s.count.load(std::memory_order_relaxed);
        return t;
    }

private:
    struct alignas(64) Slot {  // one cache line each: worker threads of different owners do not share lines
        std::atomic<uint64_t> owner{0};
        std::atomic<uint64_t> count{0};
    };
    Slot slots_[kSlots];
    std::atomic<uint64_t> dropped_{0};
};

}  // namespace kiln::gate
