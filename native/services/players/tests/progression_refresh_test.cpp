// SPDX-License-Identifier: MIT
// live-balance 4b, pure parts only: a character's refresh in the game's order (refresh_character) and when it runs
// (RefreshSchedule). The game's calls, the wrap on player_level and Kiln's program stay in progression.cpp.
// The XP getter below is the rbal4 transcription of the game's (out/research/rbal4/ANSWER.md section 1): a test fixture
// only; production calls the game's own getter. player_level below is a model of what rbal4 sections 1-2 proved
// (eligibility from the table's cap, one level per execution, the Level formula clamps to the copied maximum, the
// requirement is subtracted either way), not the game.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../progression_caches.h"

using namespace kiln::progression;
static int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

struct Table {
    uint32_t per[5] = {100, 250, 450, 700, 1000};
    uint32_t start = 10, end = 40, level_max = 50, seed = 7, from_knowledge = 25;
    uint32_t cap = 50;
};

// Separate single-precision steps, as the getter does them (no double, no fused multiply-add).
uint32_t xp_transcription(uint32_t L, const Table& t) {
    if (L <= 5) return t.per[L - 1];
    const uint32_t lo = std::min(t.start, t.end), span = std::max(t.start, t.end) - lo;
    volatile float v = static_cast<float>(span) * (static_cast<float>(L) / static_cast<float>(t.level_max));
    v = v + static_cast<float>(lo);
    v = v * static_cast<float>(t.seed);
    volatile float w = v * 0.5f;
    w = w + v;
    w = w + static_cast<float>(t.from_knowledge);
    const float r = w >= 0 ? w + 0.5f : w - 0.5f;
    const int32_t i = static_cast<int32_t>(r);
    const float f = static_cast<float>(i);
    return static_cast<uint32_t>(static_cast<int64_t>(f));
}

struct Character {
    uint32_t level = 1, level_max = 50, earned = 0, pending = 0, need = 100;
};

struct ModelOps {
    const Table* table;
    Character* c;
    std::vector<std::string>* trace = nullptr;
    int max_writes = 0, need_writes = 0, reads = 0;
    bool fail_cap = false, missing_max = false, fault_need = false, zero_need = false, fail_max_write = false;
    bool cap(uint32_t* out) {
        ++reads;
        if (fail_cap) return false;
        *out = table->cap;
        return true;
    }
    bool read_max(uint32_t* out) {
        if (missing_max) return false;
        *out = c->level_max;
        return true;
    }
    bool write_max(uint32_t v) {
        if (fail_max_write) return false;
        ++max_writes;
        if (trace) trace->push_back("max");
        c->level_max = v;
        c->level = std::min(c->level, c->level_max);  // the Level formula: Load(0), Push(0), Load(1), Clamp
        return true;
    }
    bool read_level(uint32_t* out) {
        *out = c->level;
        return true;
    }
    bool need_for(uint32_t level, uint32_t* out) {
        if (fault_need) return false;
        *out = zero_need ? 0 : xp_transcription(level, *table);
        return true;
    }
    bool read_need(uint32_t* out) {
        *out = c->need;
        return true;
    }
    bool write_need(uint32_t v) {
        ++need_writes;
        if (trace) trace->push_back("need");
        c->need = v;
        return true;
    }
};

void player_level(Character& c, const Table& t) {
    if (c.level >= t.cap) {
        c.pending = 0;  // at the cap: granted experience is discarded, no level-up
        return;
    }
    c.earned += c.pending;
    c.pending = 0;
    if (c.need && c.earned >= c.need) {
        c.level = std::min(c.level + 1, c.level_max);  // the increment, then the Level formula's clamp
        c.earned -= c.need;
        c.need = xp_transcription(c.level, t);
    }
}

struct World {
    Table table;
    std::vector<Character> chars;
    RefreshSchedule sched;
    bool wrap_ready = true, program_ready = true;
    std::vector<std::string> trace;
    int passes = 0;
    void refresh_all(RefreshPath path, uint64_t rev) {
        trace.push_back(path == RefreshPath::Wrap ? "wrap" : "program");
        ++passes;
        for (Character& c : chars) {
            ModelOps ops{&table, &c};
            refresh_character(ops);
        }
        sched.ran(path, rev);
    }
    void step() {
        sched.settle(wrap_ready, program_ready);  // Pre: no slice runs
        // Sim: player_level's slice (its Before stage, then its update), later Kiln's own program.
        if (const uint64_t rev = sched.wrap_pending()) refresh_all(RefreshPath::Wrap, rev);
        trace.push_back("player_level");
        for (Character& c : chars) player_level(c, table);
        if (const uint64_t rev = sched.program_pending()) refresh_all(RefreshPath::Program, rev);
    }
};

void need_exact_values() {
    Table t;
    const std::pair<uint32_t, uint32_t> cases[] = {{1, 100}, {5, 1000}, {6, 168}, {50, 445}, {60, 508}};
    for (const auto& [level, need] : cases) {
        Character c;
        c.level = level, c.level_max = 100, c.need = 1, c.earned = 77, c.pending = 9;
        t.cap = 100;
        ModelOps ops{&t, &c};
        const CharacterRefresh r = refresh_character(ops);
        CHECK(r.problems == 0 && r.wrote_need && c.need == need && r.need_after == need && r.level_after == level);
        CHECK(c.earned == 77 && c.pending == 9);  // earned and granted experience are never touched
    }
    Table reversed = t;
    std::swap(reversed.start, reversed.end);
    CHECK(xp_transcription(6, reversed) == xp_transcription(6, t) && xp_transcription(6, t) == 168);
    CHECK(xp_transcription(60, t) == 508);  // above the curve's levelMax: extrapolated, not clamped
}

void earned_and_pending_bytes_unchanged() {
    Table t;
    t.cap = 60;
    Character c;
    c.level = 50, c.level_max = 50, c.earned = 0xdeadbeef, c.pending = 0x01020304, c.need = 1;
    Character before = c;
    ModelOps ops{&t, &c};
    const CharacterRefresh r = refresh_character(ops);
    CHECK(r.wrote_max && r.wrote_need && r.max_before == 50 && r.max_after == 60);
    CHECK(std::memcmp(&c.earned, &before.earned, 4) == 0 && std::memcmp(&c.pending, &before.pending, 4) == 0);
}

void identical_values_do_no_work() {
    Table t;
    Character c;
    c.level = 7, c.level_max = t.cap, c.need = xp_transcription(7, t);
    ModelOps ops{&t, &c};
    const CharacterRefresh r = refresh_character(ops);
    CHECK(r.problems == 0 && !r.wrote_max && !r.wrote_need && ops.max_writes == 0 && ops.need_writes == 0);
}

void lowering_clamps_and_need_follows_the_clamped_level() {
    Table t;
    t.cap = 40;
    Character c;
    c.level = 50, c.level_max = 50, c.need = xp_transcription(50, t), c.earned = 12, c.pending = 3;
    std::vector<std::string> trace;
    ModelOps ops{&t, &c, &trace};
    const CharacterRefresh r = refresh_character(ops);
    CHECK(r.level_before == 50 && r.level_after == 40 && c.level == 40 && c.level_max == 40);  // the vanilla clamp
    CHECK(c.need == xp_transcription(40, t) && r.need_before == xp_transcription(50, t));
    CHECK((trace == std::vector<std::string>{"max", "need"}));  // the maximum first, then the need from the result
    CHECK(c.earned == 12 && c.pending == 3);
}

void diagnostics_write_nothing() {
    Table t;
    t.cap = 60;
    {
        Character c;
        c.level = 50, c.level_max = 50, c.need = 445;
        ModelOps ops{&t, &c};
        ops.zero_need = true;
        const CharacterRefresh r = refresh_character(ops);
        CHECK((r.problems & kRefreshNeedZero) && !r.wrote_need && ops.need_writes == 0 && c.need == 445);
        CHECK(r.wrote_max && c.level_max == 60);  // the maximum is still the table's
    }
    {
        Character c;
        c.level = 50, c.level_max = 50, c.need = 445;
        ModelOps ops{&t, &c};
        ops.fault_need = true;
        const CharacterRefresh r = refresh_character(ops);
        CHECK((r.problems & kRefreshNeedFault) && ops.need_writes == 0 && c.need == 445);
    }
    {
        Character c;
        c.level = 50, c.level_max = 50, c.need = 445;
        ModelOps ops{&t, &c};
        ops.fail_cap = true;
        const CharacterRefresh r = refresh_character(ops);
        CHECK(r.problems == kRefreshCapUnreadable && ops.max_writes == 0 && ops.need_writes == 0 && c.level_max == 50);
    }
    {
        Table z = t;
        z.cap = 0;  // no cap is no table: nothing is written
        Character c;
        c.level = 50, c.level_max = 50, c.need = 445;
        ModelOps ops{&z, &c};
        CHECK(refresh_character(ops).problems == kRefreshCapUnreadable && ops.max_writes == 0 && ops.need_writes == 0);
    }
    {
        Character c;
        c.level = 0, c.level_max = 50, c.need = 445;
        ModelOps ops{&t, &c};
        const CharacterRefresh r = refresh_character(ops);
        CHECK((r.problems & kRefreshLevelZero) && ops.need_writes == 0);  // level 0 is not a valid getter input
    }
    {
        Character c;
        c.level = 50, c.level_max = 50, c.need = 1;
        ModelOps ops{&t, &c};
        ops.missing_max = true;
        const CharacterRefresh r = refresh_character(ops);
        CHECK((r.problems & kRefreshMaxMissing) && ops.max_writes == 0 && r.wrote_need && c.need == 445);
    }
    {
        Character c;
        c.level = 50, c.level_max = 50, c.need = 1;
        ModelOps ops{&t, &c};
        ops.fail_max_write = true;
        const CharacterRefresh r = refresh_character(ops);
        CHECK((r.problems & kRefreshMaxWrite) && ops.need_writes == 0 && c.need == 1);  // stopped: never a need from a half write
    }
    CHECK(std::string(refresh_problem_name(kRefreshNeedZero)).find("0") != std::string::npos);
    CHECK(refresh_problem_index(kRefreshNeedWrite) == kRefreshProblemCount - 1);
}

// Raised cap, a character sitting at the old cap with enough experience for the next level.
void at_old_cap(World& w) {
    w.table.cap = 50;
    Character c;
    c.level = 50, c.level_max = 50, c.need = xp_transcription(50, w.table), c.earned = 2000;
    w.chars.push_back(c);
    w.step();  // a vanilla step at the cap: nothing happens
    w.trace.clear();
}

void wrap_refreshes_before_the_update() {
    World w;
    at_old_cap(w);
    w.table.cap = 60;  // the batch lands on the tick thread (Pre or Post), then the change notifies
    CHECK(w.sched.arm(w.wrap_ready, w.program_ready) == RefreshPath::Wrap);
    w.step();
    CHECK((w.trace == std::vector<std::string>{"wrap", "player_level"}));
    const Character& c = w.chars[0];
    CHECK(c.level_max == 60 && c.level == 51 && c.earned == 2000 - 445 && c.need == xp_transcription(51, w.table));
    // one pass per effective revision: the next Pre finds it ran and clears it; the stage is idle afterwards
    for (int i = 0; i < 5; ++i) w.step();
    CHECK(w.passes == 1 && w.sched.wrap_pending() == 0 && w.sched.program_pending() == 0);
}

void idle_wrap_does_nothing() {
    World w;
    at_old_cap(w);
    for (int i = 0; i < 20; ++i) w.step();
    CHECK(w.passes == 0 && w.sched.wrap_pending() == 0);
    CHECK(std::count(w.trace.begin(), w.trace.end(), "player_level") == 20);
    CHECK(w.chars[0].level == 50 && w.chars[0].earned == 2000);  // vanilla at the cap: nothing written, nothing taken
}

void fallback_runs_after_the_update_and_says_so() {
    World w;
    at_old_cap(w);
    w.wrap_ready = false;  // native SET, a refused or disabled wrap, systems.wraps off
    w.table.cap = 60;
    CHECK(w.sched.arm(w.wrap_ready, w.program_ready) == RefreshPath::Program);
    CHECK(w.sched.take_fallback_note() && !w.sched.take_fallback_note());  // once per world
    w.step();
    CHECK((w.trace == std::vector<std::string>{"player_level", "program"}));
    // the documented one-step hazard: the level-up was clamped by the old maximum and its requirement was still taken
    const Character& c = w.chars[0];
    CHECK(c.level == 50 && c.level_max == 60 && c.earned == 2000 - 445);
    w.step();
    CHECK(c.level == 51 && w.passes == 1);  // the next step levels normally
    w.sched.reset();  // a new world logs again
    CHECK(w.sched.take_fallback_note());
    const std::string line = fallback_line("native SET is loaded");
    CHECK(line == "level cap refresh runs one step late (wrap unavailable: native SET is loaded); a character at the old cap may "
                  "lose one level's XP in that step");
}

void newer_change_supersedes_a_pending_one() {
    World w;
    at_old_cap(w);
    w.table.cap = 55;
    w.sched.arm(true, true);
    const uint64_t first = w.sched.wrap_pending();
    w.table.cap = 60;
    w.sched.arm(true, true);
    CHECK(w.sched.wrap_pending() > first);
    w.step();
    CHECK(w.passes == 1 && w.chars[0].level_max == 60);  // one pass, with the newest values
    w.step();
    CHECK(w.passes == 1);
    // a change after the pass ran but before the next Pre (a Post batch) is a new revision: it is not cleared by the old one
    w.sched.arm(true, true);
    const uint64_t later = w.sched.wrap_pending();
    w.sched.settle(true, true);
    CHECK(w.sched.wrap_pending() == later);
}

void restoration_refreshes_again() {
    World w;
    at_old_cap(w);
    w.table.cap = 60;
    w.sched.arm(true, true);
    w.step();
    w.step();
    w.table.cap = 50;  // the change is reverted: the restored value is an effective change too
    w.sched.arm(true, true);
    w.step();
    CHECK(w.passes == 2 && w.chars[0].level_max == 50 && w.chars[0].level <= 50);
}

void moves_between_paths() {
    World w;
    at_old_cap(w);
    w.wrap_ready = false;
    w.table.cap = 60;
    w.sched.arm(false, true);
    w.wrap_ready = true;  // the wrap became active in this Pre: the pending revision runs before the update
    w.step();
    CHECK((w.trace == std::vector<std::string>{"wrap", "player_level"}) && w.chars[0].level == 51);

    World v;
    at_old_cap(v);
    v.table.cap = 60;
    v.sched.arm(true, true);
    v.sched.failed(RefreshPath::Wrap);  // a stage that could not use the program's view: the program takes it over
    v.wrap_ready = false;
    v.step();
    CHECK((v.trace == std::vector<std::string>{"player_level", "program"}) && v.passes == 1);

    World n;
    at_old_cap(n);
    n.wrap_ready = n.program_ready = false;  // neither can run: kept, not lost
    n.table.cap = 60;
    CHECK(n.sched.arm(false, false) == RefreshPath::None && n.sched.parked() != 0);
    n.step();
    CHECK(n.passes == 0);
    n.program_ready = true;
    n.step();
    CHECK(n.passes == 1 && n.chars[0].level_max == 60 && n.sched.parked() == 0);
}

int main() {
    need_exact_values();
    earned_and_pending_bytes_unchanged();
    identical_values_do_no_work();
    lowering_clamps_and_need_follows_the_clamped_level();
    diagnostics_write_nothing();
    wrap_refreshes_before_the_update();
    idle_wrap_does_nothing();
    fallback_runs_after_the_update_and_says_so();
    newer_change_supersedes_a_pending_one();
    restoration_refreshes_again();
    moves_between_paths();
    std::printf("progression_refresh_test: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
