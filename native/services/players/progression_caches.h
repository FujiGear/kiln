// SPDX-License-Identifier: MIT
// Pure Kiln-side progression caches and the live-balance refresh's order and schedule. No game pointers, calls or public ABI.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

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

// ---- live-balance 4b: a loaded character's copied Level maximum and XP requirement ----
// What stopped or limited one character's refresh (bits of CharacterRefresh.problems). Nothing past a stop is written.
enum : uint32_t {
    kRefreshCapUnreadable = 1u << 0,   // the table's cap did not read, or is 0 (no table): nothing written
    kRefreshMaxMissing = 1u << 1,      // no Level maximum slot here: the maximum is not refreshed, the requirement still is
    kRefreshMaxWrite = 1u << 2,        // marking, writing or recomputing the maximum failed: stopped
    kRefreshLevelUnreadable = 1u << 3, // the resulting Level did not read: stopped
    kRefreshLevelZero = 1u << 4,       // Level 0 is no valid input of the game's requirement getter: stopped
    kRefreshNeedFault = 1u << 5,       // the game's requirement getter faulted: stopped
    kRefreshNeedZero = 1u << 6,        // the game's requirement for this level is 0: not written (0 never invalidates)
    kRefreshNeedMissing = 1u << 7,     // the requirement slot did not resolve: stopped
    kRefreshNeedWrite = 1u << 8,       // marking, writing or recomputing the requirement failed
};
constexpr uint32_t kRefreshProblemCount = 9;
inline uint32_t refresh_problem_index(uint32_t bit) {
    for (uint32_t i = 0; i < kRefreshProblemCount; ++i)
        if (bit == 1u << i) return i;
    return kRefreshProblemCount;
}
inline const char* refresh_problem_name(uint32_t bit) {
    switch (bit) {
    case kRefreshCapUnreadable: return "the table's level cap did not read (or is 0): nothing written";
    case kRefreshMaxMissing: return "no Level maximum slot: the maximum was not refreshed";
    case kRefreshMaxWrite: return "the Level maximum's marked write or recompute failed";
    case kRefreshLevelUnreadable: return "the resulting Level did not read";
    case kRefreshLevelZero: return "Level 0 has no XP requirement in the game's getter";
    case kRefreshNeedFault: return "the game's XP requirement getter faulted";
    case kRefreshNeedZero: return "the game's XP requirement is 0 for this level: not written";
    case kRefreshNeedMissing: return "the XP requirement slot did not resolve";
    case kRefreshNeedWrite: return "the XP requirement's marked write or recompute failed";
    default: return "?";
    }
}

struct CharacterRefresh {
    uint32_t problems = 0;
    uint32_t cap = 0, max_before = 0, max_after = 0, level_before = 0, level_after = 0, need_before = 0, need_after = 0;
    bool wrote_max = false, wrote_need = false;
};

// One character, in this order (rbal4 sections 1-2): the copied maximum to the table's CURRENT cap (Ops::write_max = mark
// the Level component, write Level_Max, the UInt32 recompute: lowering below the current Level is the game's own clamp, as
// its load path does), then the requirement from the RESULTING Level through the game's getter (Ops::need_for), nonzero,
// written with Ops::write_need (mark Experience, write, the requirement's recompute). Equal values are not written. Earned
// and granted experience are never an Ops operation. Ops: bool cap(u32*), read_max(u32*), write_max(u32),
// read_level(u32*), need_for(u32, u32*), read_need(u32*), write_need(u32).
template <class Ops>
CharacterRefresh refresh_character(Ops& ops) {
    CharacterRefresh r;
    if (!ops.cap(&r.cap) || r.cap == 0) {
        r.problems |= kRefreshCapUnreadable;
        return r;
    }
    ops.read_level(&r.level_before);
    if (ops.read_max(&r.max_before)) {
        r.max_after = r.max_before;
        if (r.max_before != r.cap) {
            if (!ops.write_max(r.cap)) {
                r.problems |= kRefreshMaxWrite;
                return r;
            }
            r.wrote_max = true;
            if (!ops.read_max(&r.max_after)) r.max_after = r.cap;
        }
    } else {
        r.problems |= kRefreshMaxMissing;
    }
    if (!ops.read_level(&r.level_after)) {
        r.problems |= kRefreshLevelUnreadable;
        return r;
    }
    if (r.level_after == 0) {
        r.problems |= kRefreshLevelZero;
        return r;
    }
    uint32_t need = 0;
    if (!ops.need_for(r.level_after, &need)) {
        r.problems |= kRefreshNeedFault;
        return r;
    }
    if (need == 0) {
        r.problems |= kRefreshNeedZero;
        return r;
    }
    if (!ops.read_need(&r.need_before)) {
        r.problems |= kRefreshNeedMissing;
        return r;
    }
    r.need_after = r.need_before;
    if (r.need_before == need) return r;
    if (!ops.write_need(need)) {
        r.problems |= kRefreshNeedWrite;
        return r;
    }
    r.wrote_need = true;
    r.need_after = need;
    return r;
}

// Which pass runs a pending refresh: the Before stage on the game's player_level (before its update, same step) or Kiln's
// own progression program (after player_level: one step late). None: neither can run now (the revision is kept).
enum class RefreshPath : uint8_t { None = 0, Wrap = 1, Program = 2 };

// When the refresh runs. arm/settle/reset/take_fallback_note: the tick thread, between steps (no pass runs then).
// wrap_pending/program_pending/ran/failed: inside a pass (any thread). Revisions only grow, so a pass of an older one never
// clears a newer one, and a newer change before the pass supersedes the older (the pass reads the table as it is then).
class RefreshSchedule {
public:
    RefreshPath arm(bool wrap_ready, bool program_ready) {
        const uint64_t rev = ++next_;
        return place(rev, wrap_ready, program_ready);
    }
    // The pass's first (and, when idle, only) operation.
    uint64_t wrap_pending() const { return wrap_.load(std::memory_order_acquire); }
    uint64_t program_pending() const { return program_.load(std::memory_order_acquire); }
    void ran(RefreshPath p, uint64_t rev) { (p == RefreshPath::Wrap ? ran_wrap_ : ran_program_).store(rev, std::memory_order_release); }
    // A pass that could not reach every character (a wrap view or mark that failed): not done, handed on at the next Pre.
    void failed(RefreshPath p) { (p == RefreshPath::Wrap ? failed_wrap_ : failed_program_).store(true, std::memory_order_release); }
    // Pre: a revision whose pass completed in an earlier step is done (*done = it); a pending one moves to the path that can
    // run it now (the wrap first). Returns where a pending revision is now.
    RefreshPath settle(bool wrap_ready, bool program_ready, uint64_t* done = nullptr) {
        if (done) *done = 0;
        uint64_t pending = 0;
        for (auto* p : {&wrap_, &program_}) {
            const bool is_wrap = p == &wrap_;
            const uint64_t rev = p->load(std::memory_order_acquire);
            const bool bad = (is_wrap ? failed_wrap_ : failed_program_).exchange(false, std::memory_order_acq_rel);
            if (!rev) continue;
            if (!bad && (is_wrap ? ran_wrap_ : ran_program_).load(std::memory_order_acquire) == rev) {
                p->store(0, std::memory_order_release);
                if (done) *done = rev;
                continue;
            }
            if (rev > pending) pending = rev;
        }
        if (parked_ > pending) pending = parked_;
        if (!pending) return RefreshPath::None;
        return place(pending, wrap_ready, program_ready);
    }
    uint64_t parked() const { return parked_; }  // tick thread: a revision neither pass can run now
    // Once per world: true the first time a refresh had to take the program's path.
    bool take_fallback_note() { return !std::exchange(noted_, true); }
    void reset() {
        wrap_.store(0), program_.store(0), ran_wrap_.store(0), ran_program_.store(0);
        failed_wrap_.store(false), failed_program_.store(false);
        parked_ = 0;
        noted_ = false;
    }

private:
    RefreshPath place(uint64_t rev, bool wrap_ready, bool program_ready) {
        wrap_.store(wrap_ready ? rev : 0, std::memory_order_release);
        program_.store(!wrap_ready && program_ready ? rev : 0, std::memory_order_release);
        parked_ = wrap_ready || program_ready ? 0 : rev;
        return wrap_ready ? RefreshPath::Wrap : program_ready ? RefreshPath::Program : RefreshPath::None;
    }
    std::atomic<uint64_t> wrap_{0}, program_{0}, ran_wrap_{0}, ran_program_{0};
    std::atomic<bool> failed_wrap_{false}, failed_program_{false};
    uint64_t next_ = 0, parked_ = 0;  // tick thread
    bool noted_ = false;               // tick thread
};

inline std::string fallback_line(std::string_view reason) {
    return "level cap refresh runs one step late (wrap unavailable: " + std::string(reason) +
           "); a character at the old cap may lose one level's XP in that step";
}
}  // namespace kiln::progression
