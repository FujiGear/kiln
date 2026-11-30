// SPDX-License-Identifier: MIT
// Pure Kiln-side progression caches. No game pointers, calls or public ABI.
#pragma once
#include <atomic>
#include <cstdint>

namespace kiln::progression {
struct BalanceValues {
    uint32_t level_cap = 0, per_level = 0;
    bool operator==(const BalanceValues&) const = default;
    uint32_t clamp_level(uint32_t level) const {
        if (level < 1) level = 1;
        return level_cap && level > level_cap ? level_cap : level;
    }
    uint32_t points_from_level(uint32_t level) const { return level ? per_level * (level - 1) : 0; }
};

class ProgressionCaches {
public:
    BalanceValues values() const {
        const uint64_t pair = pair_.load();
        return {static_cast<uint32_t>(pair >> 32), static_cast<uint32_t>(pair)};
    }
    // Ordinary world setup has no old snapshots to invalidate; retain its normal sampling cadence.
    void initialize(BalanceValues values) {
        pair_.store((static_cast<uint64_t>(values.level_cap) << 32) | values.per_level);
        stale_.store(false);
    }
    bool refresh(BalanceValues values) {
        const uint64_t pair = (static_cast<uint64_t>(values.level_cap) << 32) | values.per_level;
        if (pair_.exchange(pair) == pair) return false;
        stale_.store(true);
        return true;
    }
    // The next Pre samples after a change, even between the normal eight-step samples. Take the flag before sampling,
    // so a concurrent publication during that sample remains pending for the following Pre.
    bool sample_due(uint64_t step) { return stale_.exchange(false) || step % 8 == 0; }
    void reset() { pair_.store(0); stale_.store(false); }
private:
    std::atomic<uint64_t> pair_{0};  // one publication: readers never combine halves from different updates
    std::atomic<bool> stale_{false};
};
}  // namespace kiln::progression
