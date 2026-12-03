// SPDX-License-Identifier: MIT
// kiln.progression's quest-reward notes (progression_xp_tags.h): the game's XP announcements matched to quest rewards.
#include <cstdio>
#include "../progression_xp_tags.h"

static int passed = 0, failed = 0;
#define CHECK(c) do { if (c) ++passed; else { ++failed; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace kiln::progression;
    XpTags t;
    // two quests of one player paid in one step, the same amount: announced in order, matched oldest first
    t.add(1, 0xaaaa, 500, 3, 10);
    t.add(1, 0xbbbb, 500, 3, 10);
    t.add(2, 0xcccc, 250, 3, 10);
    CHECK(t.take(1, 500, 3, 11) == 0xaaaa);
    // another player's, another amount or another source never matches
    CHECK(t.take(2, 500, 3, 11) == 0);
    CHECK(t.take(1, 250, 3, 11) == 0);
    CHECK(t.take(1, 500, 4, 11) == 0);
    CHECK(t.take(1, 500, 3, 11) == 0xbbbb);
    CHECK(t.take(1, 500, 3, 11) == 0);   // each note is used once
    // a note the reader never saw expires after kSteps
    CHECK(t.take(2, 250, 3, 10 + XpTags::kSteps) == 0xcccc);
    t.add(3, 0xdddd, 100, 3, 20);
    CHECK(t.take(3, 100, 3, 21 + XpTags::kSteps) == 0 && t.size() == 0);
    // bounded: the oldest note goes first
    for (uint32_t i = 0; i < XpTags::kMax + 5; ++i) t.add(4, i + 1, 10, 3, 30);
    CHECK(t.size() == XpTags::kMax);
    CHECK(t.take(4, 10, 3, 30) == 6);
    t.clear();
    CHECK(t.size() == 0);
    std::printf("progression_xp_tags_test: %d PASS, %d FAIL\n", passed, failed);
    return failed ? 1 : 0;
}
