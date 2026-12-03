// SPDX-License-Identifier: MIT
// kiln.progression: which of the game's XP announcements are quest rewards (0.2.0-dev.32.13, kf-quest-xp). kiln.knowledge
// sees a quest's reward paid inside trigger_quest_rewards (player, the quest's entry id, each amount and source) and tells
// kiln.progression; the game's XPGainedEvent for it carries only {player, amount, source}, so the reader program matches
// each event to the oldest unmatched reward of the same player, amount and source seen in the last steps. Pure: no game
// memory, no locks (the caller holds its own). Tests: native/services/players/tests/progression_xp_tags_test.cpp.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>

namespace kiln::progression {

struct XpTag {
    uint32_t player = 0, entry = 0, amount = 0;
    uint8_t source = 0;
    uint64_t step = 0;
};

class XpTags {
public:
    // Kiln's own bounds, not game values: a reward is announced in its step or the next; a step pays at most 50 quests a
    // player (each up to three amounts), so 256 notes cover a burst.
    static constexpr size_t kMax = 256;
    static constexpr uint64_t kSteps = 16;

    void add(uint32_t player, uint32_t entry, uint32_t amount, uint8_t source, uint64_t step) {
        expire(step);
        if (q_.size() >= kMax) q_.pop_front();
        q_.push_back(XpTag{player, entry, amount, source, step});
    }

    // The entry id of the oldest matching note (taken out), 0 when none matches.
    uint32_t take(uint32_t player, uint32_t amount, uint8_t source, uint64_t step) {
        expire(step);
        for (auto it = q_.begin(); it != q_.end(); ++it) {
            if (it->player != player || it->amount != amount || it->source != source) continue;
            const uint32_t entry = it->entry;
            q_.erase(it);
            return entry;
        }
        return 0;
    }

    void clear() { q_.clear(); }
    size_t size() const { return q_.size(); }

private:
    void expire(uint64_t step) {
        while (!q_.empty() && q_.front().step + kSteps < step) q_.pop_front();
    }
    std::deque<XpTag> q_;
};

}  // namespace kiln::progression
