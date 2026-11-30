// SPDX-License-Identifier: MIT
// kiln.items host test (no game, no Wine), live-balance 4c: the durability refresh sweep after a live change of the durability
// balance rows (durability_refresh.h), against a fake world (its find over ItemState entities, each entity's components) and a
// fake gear queue (gear.cpp's: admits up to its capacity, its program applies 32 per step and rechecks entity and stamp, then
// gear_logic.h's real plan). The game's item_durability_init below is a model of rbal4 section 3 (ratio = current / old max,
// 1.0 when the old max is 0; new max from the table; current = ratio x new max + 0.5, truncated), a fixture, not the game.
// Also kiln.internal.items' leaf names and table checks (items_internal.h).
//   g++ -std=c++20 -Wall -Wextra -I native/core/abi native/services/items/tests/durability_refresh_test.cpp -o t && ./t
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../durability_refresh.h"
#include "../gear_logic.h"
#include "../items_internal.h"

namespace {
int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

using namespace kitems;
using refresh::Admit;
using refresh::Candidate;
using refresh::StepReport;
using refresh::Sweep;

constexpr uint16_t kInit = 0x0002, kEquipped = 0x0008;  // ItemStateFlag DurabilityInitialized (1), IsEquipped (3) as masks

// One loaded entity with ItemState. Where it is (worn, a backpack, storage, the ground) is only a label: the sweep never asks.
struct FakeItem {
    uint32_t item = 0x1001;
    bool registered = true;  // its item is in the registry (gear's read_state finds it)
    bool used = true;        // UsedItem (item_durability_init's required read)
    bool durability = true;  // a Durability with both values
    bool init = true;        // DurabilityInitialized
    int32_t cur = 100, max = 100;
    uint16_t other_bits = 0;  // other ItemState bits (IsEquipped...)
    uint32_t stamp = 7;
    int32_t game_max = 150;   // what the game's getter gives at the current coefficients (the model's new max)
    const char* where = "backpack";
};

struct FakeWorld {
    std::map<KilnEntity, FakeItem> items;  // every entity with ItemState (find answers these, in this order)
    uint32_t finds = 0, grow_calls = 0, grow_by = 0;  // grow_calls: so many finds each add grow_by new entities first
    int fail_finds = 0;                               // so many finds answer fail_rc
    KilnResult fail_rc = KILN_ERR_UNAVAILABLE;
    bool no_type = false;                             // no ItemState type in this world: NOT_FOUND
    KilnEntity next_entity = 100000;
    std::vector<uint32_t> capacities;                 // what each find was given
    KilnResult find(KilnEntity* out, uint32_t cap, uint32_t* n) {
        ++finds;
        capacities.push_back(cap);
        *n = 0;
        if (fail_finds > 0) return --fail_finds, fail_rc;
        if (no_type) return KILN_ERR_NOT_FOUND;
        if (grow_calls > 0) {
            --grow_calls;
            for (uint32_t i = 0; i < grow_by; ++i) items[next_entity++] = FakeItem{};
        }
        uint32_t k = 0;
        for (const auto& [e, f] : items) {
            if (k < cap) out[k] = e;
            ++k;
        }
        *n = k;
        return k > cap ? KILN_ERR_BUFFER_TOO_SMALL : KILN_OK;
    }
};

KilnItemsGearState state_of(const FakeItem& f) {
    KilnItemsGearState s{};
    s.item = f.item;
    s.state = static_cast<uint16_t>((f.init ? kInit : 0) | f.other_bits);
    if (f.durability) {
        s.flags |= KILN_ITEMS_GEAR_HAS_DURABILITY;
        s.durability = f.cur;
        s.durability_max = f.max;
    }
    if (f.init) s.flags |= KILN_ITEMS_GEAR_DURABILITY_INIT;
    if (f.other_bits & kEquipped) s.flags |= KILN_ITEMS_GEAR_EQUIPPED_NOW;
    return s;
}

struct Queued {
    uint64_t ticket;
    KilnItemsGearRequest r;
};
struct FakeQueue {
    uint32_t capacity = 1024, applies = 32;
    std::deque<Queued> pending;
    uint64_t next_ticket = 1;
    bool unavailable = false;
    int full_once = 0;  // so many submits answer Full although room() said there was room (another caller took it)
    std::vector<KilnItemsGearRequest> all;
};

struct Env {
    FakeWorld& w;
    FakeQueue& q;
    uint32_t reads = 0;
    KilnResult find(KilnEntity* out, uint32_t cap, uint32_t* n) { return w.find(out, cap, n); }
    refresh::Seen read(KilnEntity e, Candidate* c) {
        ++reads;
        const auto it = w.items.find(e);
        if (it == w.items.end()) return refresh::Seen::Other;
        const FakeItem& f = it->second;
        *c = Candidate{e, f.stamp, f.item};
        return refresh::classify(f.registered, state_of(f), f.used, f.stamp);
    }
    uint32_t room() const { return q.capacity - static_cast<uint32_t>(std::min<size_t>(q.pending.size(), q.capacity)); }
    Admit submit(const Candidate& c, uint64_t* ticket) {
        if (q.unavailable) return Admit::Unavailable;
        if (q.full_once > 0) return --q.full_once, Admit::Full;
        if (q.pending.size() >= q.capacity) return Admit::Full;
        const KilnItemsGearRequest r = refresh::request(c);
        *ticket = q.next_ticket++;
        q.pending.push_back(Queued{*ticket, r});
        q.all.push_back(r);
        return Admit::Queued;
    }
};

struct Result {
    uint64_t ticket;
    int32_t status;
    uint32_t changed;
};

// The tick: Pre (the last step's results reach their callbacks, then the sweep), then the step (item_durability_init for the
// items whose bit is clear, then kiln_items_gear, appended after the game's programs).
struct Sim {
    FakeWorld w;
    FakeQueue q;
    Sweep sweep;
    uint64_t step = 0;
    bool world = true, program = true, drop = false;
    std::vector<Result> results;
    std::vector<StepReport> reports;
    std::map<KilnEntity, int> executed, cleared;  // per entity: requests run, bits cleared
    std::vector<std::pair<KilnItemsGearRequest, gear::Plan>> plans;
    uint32_t total_reads = 0, steps_skipped = 0;  // steps_skipped: Pres with a change in the session but nothing to do
    StepReport last{};
    void di_model() {
        for (auto& [e, f] : w.items) {
            if (f.init || !f.durability || !f.used || !f.registered) continue;
            const float ratio = f.max != 0 ? static_cast<float>(f.cur) / static_cast<float>(f.max) : 1.0f;
            f.max = f.game_max;
            f.cur = static_cast<int32_t>(ratio * static_cast<float>(f.max) + 0.5f);
            f.init = true;
        }
    }
    void run_program() {
        for (uint32_t n = 0; n < q.applies && !q.pending.empty(); ++n) {
            const Queued x = q.pending.front();
            q.pending.pop_front();
            if (drop) {
                results.push_back(Result{x.ticket, KILN_ITEMS_GEAR_DROPPED, 0});
                continue;
            }
            const auto it = w.items.find(x.r.entity);
            if (it == w.items.end() || it->second.stamp != x.r.stamp || (x.r.item && it->second.item != x.r.item)) {
                results.push_back(Result{x.ticket, KILN_ITEMS_GEAR_STALE, 0});
                continue;
            }
            FakeItem& f = it->second;
            ++executed[x.r.entity];
            const gear::Plan p = gear::plan(x.r, state_of(f), kInit, kEquipped);
            plans.emplace_back(x.r, p);
            if (p.status != KILN_ITEMS_GEAR_DONE) {
                results.push_back(Result{x.ticket, p.status, 0});
                continue;
            }
            if (p.write_durability) f.cur = p.after.durability;
            if (p.write_durability_max) f.max = p.after.durability_max;
            if (p.clear_init) f.init = false, ++cleared[x.r.entity];
            results.push_back(Result{x.ticket, KILN_ITEMS_GEAR_DONE, p.changed});
        }
    }
    void tick() {
        ++step;
        for (const Result& r : results) sweep.done(r.ticket, r.status, r.changed);
        results.clear();
        if (!world) {
            sweep.idle();
            return;
        }
        Env env{w, q};
        last = StepReport{};
        if (sweep.busy(step)) last = sweep.step(step, env);
        else steps_skipped += sweep.active();
        reports.push_back(last);
        total_reads += env.reads;
        di_model();
        if (program) run_program();
    }
    void ticks(int n) {
        for (int i = 0; i < n; ++i) tick();
    }
    uint32_t reads_total() const { return total_reads; }
    int queued_for(KilnEntity e) const {
        return static_cast<int>(std::count_if(q.all.begin(), q.all.end(), [e](const KilnItemsGearRequest& r) { return r.entity == e; }));
    }
    std::vector<StepReport> finished() const {
        std::vector<StepReport> out;
        for (const auto& r : reports)
            if (r.finished) out.push_back(r);
        return out;
    }
};

FakeItem item(int32_t cur, int32_t max, const char* where = "backpack", int32_t game_max = 150) {
    FakeItem f;
    f.cur = cur, f.max = max, f.where = where, f.game_max = game_max;
    return f;
}

// ---- the refresh request and the plan it gets: damaged, full, broken, zero max; nothing but the bit ----
void refresh_plan_cases() {
    Sim s;
    s.w.items[10] = item(37, 120, "worn");
    s.w.items[10].other_bits = kEquipped | 0x0100;  // worn, plus a bit Kiln does not know
    s.w.items[11] = item(120, 120, "backpack");
    s.w.items[12] = item(0, 120, "storage");       // broken
    s.w.items[13] = item(0, 0, "dropped");         // zero max
    s.w.items[14] = item(1, 1000, "storage", 100); // a tiny share
    s.sweep.notify();
    s.ticks(5);
    CHECK(s.q.all.size() == 5);
    for (const KilnItemsGearRequest& r : s.q.all) {
        CHECK(gear::request_valid(r));
        CHECK(r.flags == KILN_ITEMS_GEAR_DURABILITY_REFRESH);  // never REPAIR, DURABILITY_MAX or DURABILITY
        CHECK((r.flags & KILN_ITEMS_GEAR_DURABILITY_REPAIR) == 0);
        CHECK(r.durability_max == 0 && r.durability == 0 && r.level == 0 && r.available == 0 && r.unlocked == 0);
        CHECK(r.stamp == 7 && r.item == 0x1001);
    }
    CHECK(s.plans.size() == 5);
    for (const auto& [r, p] : s.plans) {
        CHECK(p.status == KILN_ITEMS_GEAR_DONE);
        CHECK(p.clear_init && !p.write_durability && !p.write_durability_max && !p.write_level && !p.write_perks);
        CHECK(p.changed == KILN_ITEMS_GEAR_CHANGED_STATE);
    }
    // what the plan left for the game: values untouched, only the bit cleared (the worn item keeps IsEquipped and 0x0100)
    CHECK(!s.plans.empty());
    if (!s.plans.empty()) {
        const auto& [r, p] = s.plans[0];
        CHECK(r.entity == 10 && p.after.durability == 37 && p.after.durability_max == 120);
        CHECK(p.after.state == (kEquipped | 0x0100));
    }
    // the game's recompute (the model): damaged keeps its share, full stays full, broken stays broken, zero max becomes full, a
    // tiny share may round to zero
    CHECK(s.w.items[10].cur == 46 && s.w.items[10].max == 150);  // 37/120 of 150 = 46.25
    CHECK(s.w.items[11].cur == 150 && s.w.items[11].max == 150);
    CHECK(s.w.items[12].cur == 0 && s.w.items[12].max == 150);
    CHECK(s.w.items[13].cur == 150 && s.w.items[13].max == 150);
    CHECK(s.w.items[14].cur == 0 && s.w.items[14].max == 100);   // 1/1000 of 100 = 0.1
    for (KilnEntity e : {10u, 11u, 12u, 13u, 14u}) CHECK(s.w.items[e].init && s.cleared[e] == 1);
    const auto done = s.finished();
    CHECK(done.size() == 1 && done[0].first_pass && done[0].pass.queued == 5 && done[0].pass.refreshed == 5);
    CHECK(done.size() == 1 && done[0].pass.stale == 0 && done[0].pass.failed == 0 && done[0].pass.dropped == 0);
}

// ---- which loaded entities are candidates: placement never matters, the components and the bit do ----
void mixed_component_sets() {
    Sim s;
    s.w.items[1] = item(50, 100, "worn");
    s.w.items[1].other_bits = kEquipped;
    s.w.items[2] = item(50, 100, "backpack");
    s.w.items[3] = item(50, 100, "storage");
    s.w.items[4] = item(50, 100, "dropped");
    s.w.items[5] = item(50, 100, "armour without Durability");
    s.w.items[5].durability = false;
    s.w.items[6] = item(50, 100, "no UsedItem");
    s.w.items[6].used = false;
    s.w.items[7] = item(50, 100, "not initialized yet");
    s.w.items[7].init = false;
    s.w.items[8] = item(50, 100, "item not in the registry");
    s.w.items[8].registered = false;
    s.w.items[9] = item(50, 100, "no stamp (instances off)");
    s.w.items[9].stamp = 0;
    s.program = false;  // look at what is queued, before anything runs
    s.sweep.notify();
    s.tick();
    std::set<KilnEntity> got;
    for (const auto& r : s.q.all) got.insert(r.entity);
    CHECK((got == std::set<KilnEntity>{1, 2, 3, 4}));
    CHECK(s.q.all.size() == 4);
    // the pure decision itself
    KilnItemsGearState st{};
    st.flags = KILN_ITEMS_GEAR_HAS_DURABILITY | KILN_ITEMS_GEAR_DURABILITY_INIT;
    CHECK(refresh::is_candidate(true, st, true, 5));
    CHECK(!refresh::is_candidate(false, st, true, 5));
    CHECK(!refresh::is_candidate(true, st, false, 5));
    CHECK(!refresh::is_candidate(true, st, true, 0));
    CHECK(refresh::classify(true, st, true, 5) == refresh::Seen::Candidate);
    st.flags = KILN_ITEMS_GEAR_HAS_DURABILITY;  // the bit is clear: the game computes it anyway
    CHECK(!refresh::is_candidate(true, st, true, 5) && refresh::classify(true, st, true, 5) == refresh::Seen::Computing);
    CHECK(refresh::classify(true, st, false, 5) == refresh::Seen::Other && refresh::classify(true, st, true, 0) == refresh::Seen::Other);
    st.flags = KILN_ITEMS_GEAR_DURABILITY_INIT;
    CHECK(!refresh::is_candidate(true, st, true, 5) && refresh::classify(true, st, true, 5) == refresh::Seen::Other);
    // the request for one
    const KilnItemsGearRequest r = refresh::request(Candidate{42, 9, 0xabc});
    CHECK(r.size == sizeof(KilnItemsGearRequest) && r.entity == 42 && r.stamp == 9 && r.item == 0xabc);
    CHECK(r.flags == KILN_ITEMS_GEAR_DURABILITY_REFRESH && gear::request_valid(r));
    CHECK(refresh::kItemStateHash == 0x3a2fac75u && refresh::kUsedItemHash == 0x0b02361du);
}

// ---- a world bigger than any fixed buffer: find is asked again with the size it says ----
void resize_retry() {
    Sim s;
    for (KilnEntity e = 1; e <= 5000; ++e) s.w.items[e] = item(10, 100);
    s.sweep.notify();
    s.tick();
    CHECK(s.w.finds == 2);  // the first buffer, then one of the size find reported
    CHECK(s.w.capacities.size() == 2 && s.w.capacities[0] < 5000 && s.w.capacities[1] >= 5000);
    CHECK(s.reports[0].enumerated && s.reports[0].found == 5000 && s.reports[0].find == KILN_OK);
    s.ticks(400);
    std::set<KilnEntity> got;
    for (const auto& r : s.q.all) got.insert(r.entity);
    CHECK(got.size() == 5000 && s.q.all.size() == 5000);
    CHECK(s.cleared.size() == 5000);
    // a world that grows between two finds (it does not in Pre; the loop does not rely on it)
    Sim g;
    for (KilnEntity e = 1; e <= 900; ++e) g.w.items[e] = item(10, 100);
    g.w.grow_calls = 3, g.w.grow_by = 700;
    g.sweep.notify();
    g.tick();
    CHECK(g.reports[0].find == KILN_OK && g.reports[0].found == 900 + 3 * 700);
    g.ticks(200);
    CHECK(g.q.all.size() == 900 + 3 * 700);
}

// ---- backpressure: only what the queue admits, the rest waits at the cursor; nothing is lost or doubled ----
void backpressure() {
    Sim s;
    for (KilnEntity e = 1; e <= 100; ++e) s.w.items[e] = item(10, 100);
    s.q.capacity = 10;
    s.program = false;
    s.sweep.notify();
    s.tick();
    CHECK(s.q.all.size() == 10 && s.reports.back().full);
    s.ticks(3);  // the program does not run: the queue stays full, nothing more is queued and nothing is dropped
    CHECK(s.q.all.size() == 10);
    s.program = true;
    s.ticks(30);
    std::map<KilnEntity, int> per;
    for (const auto& r : s.q.all) ++per[r.entity];
    CHECK(per.size() == 100);
    CHECK(std::all_of(per.begin(), per.end(), [](const auto& p) { return p.second == 1; }));
    // its own share: never more than kInFlight of its requests waiting, whatever room the queue has
    Sim big;
    for (KilnEntity e = 1; e <= 500; ++e) big.w.items[e] = item(10, 100);
    big.program = false;
    big.sweep.notify();
    big.tick();
    CHECK(big.q.all.size() == refresh::kInFlight && big.sweep.in_flight() == refresh::kInFlight);
    big.ticks(2);
    CHECK(big.q.all.size() == refresh::kInFlight);
    big.program = true;
    big.ticks(60);
    CHECK(big.q.all.size() == 500);
    // another caller took the room between room() and the submit: that entity is queued later, not skipped
    Sim race;
    for (KilnEntity e = 1; e <= 5; ++e) race.w.items[e] = item(10, 100);
    race.q.full_once = 1;
    race.sweep.notify();
    race.tick();
    CHECK(race.q.all.empty() && race.reports[0].full);
    race.ticks(3);
    CHECK(race.q.all.size() == 5 && race.queued_for(1) == 1);
    // gear writes unavailable for a while: waits, then goes on
    Sim off;
    for (KilnEntity e = 1; e <= 5; ++e) off.w.items[e] = item(10, 100);
    off.q.unavailable = true;
    off.sweep.notify();
    off.ticks(3);
    CHECK(off.q.all.empty() && off.reports.back().unavailable);
    off.q.unavailable = false;
    off.ticks(3);
    CHECK(off.q.all.size() == 5);
    // the reads per Pre are bounded, also over entities that are no candidates
    Sim reads;
    for (KilnEntity e = 1; e <= 2000; ++e) {
        reads.w.items[e] = item(10, 100);
        reads.w.items[e].durability = false;
    }
    reads.sweep.notify();
    reads.tick();
    CHECK(reads.total_reads <= refresh::kReadsPerStep && reads.q.all.empty());
}

// ---- a stale entity or stamp at execution: the existing recheck skips it; a new item entity there is a new candidate ----
void stale_stamp() {
    Sim s;
    for (KilnEntity e = 1; e <= 3; ++e) s.w.items[e] = item(10, 100);
    s.program = false;
    s.sweep.notify();
    s.tick();
    CHECK(s.q.all.size() == 3);
    s.w.items[2].stamp = 8;          // another item entity at that id now
    s.w.items[2].item = 0x2002;
    s.w.items.erase(3);              // gone
    s.program = true;
    s.ticks(3);
    CHECK(s.executed[1] == 1 && s.executed[2] == 0 && s.executed[3] == 0);
    const auto first = s.finished();
    CHECK(first.size() == 1 && first[0].pass.stale == 2 && first[0].pass.refreshed == 1);
    s.ticks(static_cast<int>(refresh::kRecheckSteps) + 2);
    CHECK(s.queued_for(2) == 2 && s.executed[2] == 1);  // its new stamp, once
    CHECK(s.queued_for(3) == 1 && s.queued_for(1) == 1);
}

// ---- a restoration is an effective change too: a new sweep; a newer revision restarts a running one ----
void restore_and_newer_revision() {
    Sim s;
    for (KilnEntity e = 1; e <= 20; ++e) s.w.items[e] = item(10, 100);
    s.sweep.notify();
    s.ticks(200);  // the sweep and two later-load checks: nothing new
    CHECK(s.q.all.size() == 20);
    s.sweep.notify();  // the layer removed: the table is back
    s.ticks(5);
    CHECK(s.q.all.size() == 40);
    for (KilnEntity e = 1; e <= 20; ++e) CHECK(s.queued_for(e) == 2 && s.cleared[e] == 2);
    const auto done = s.finished();
    CHECK(done.size() == 2 && done[1].first_pass && done[1].revision > done[0].revision && done[1].pass.refreshed == 20);

    Sim r;
    for (KilnEntity e = 1; e <= 200; ++e) r.w.items[e] = item(10, 100);
    r.sweep.notify();
    r.tick();
    CHECK(r.q.all.size() == refresh::kInFlight && r.queued_for(1) == 1 && r.queued_for(200) == 0);
    const uint64_t rev1 = r.reports.back().revision;
    r.sweep.notify();
    r.tick();  // restarts from the start, before the first pass reached 200
    CHECK(r.reports.back().started && r.reports.back().enumerated && r.reports.back().revision != rev1);
    // 1..32 ran in step 1 (their bit is clear: the game computes them at the newer table anyway); 33..64 still wait from the
    // first revision and are queued again
    CHECK(r.queued_for(1) == 1 && r.queued_for(32) == 1 && r.queued_for(33) == 2 && r.queued_for(64) == 2);
    r.ticks(100);  // and the later checks do not queue 1..32 either: they were computed at this revision
    for (KilnEntity e = 1; e <= 200; ++e) CHECK(r.queued_for(e) == (e <= 32 ? 1 : e <= 64 ? 2 : 1));
    for (KilnEntity e = 1; e <= 200; ++e) CHECK(r.w.items[e].init && r.w.items[e].max == 150);
    const auto fin = r.finished();
    CHECK(fin.size() == 1 && fin[0].revision != rev1 && fin[0].pass.queued == 168 && fin[0].pass.computing == 32);
    CHECK(fin.size() == 1 && fin[0].pass.refreshed == 168);
    CHECK(r.sweep.in_flight() == 0);
}

// ---- the 64-step check: an entity loaded after the sweep is refreshed once per revision ----
void later_loaded() {
    Sim s;
    for (KilnEntity e = 1; e <= 5; ++e) s.w.items[e] = item(10, 100);
    s.sweep.notify();
    s.ticks(3);
    CHECK(s.q.all.size() == 5);
    uint64_t enumerated_at = 0;
    for (size_t i = 0; i < s.reports.size(); ++i)
        if (s.reports[i].enumerated) enumerated_at = i + 1;
    s.w.items[6] = item(30, 60);  // a chest's item streamed in after the sweep; the game computed it already (its bit is set)
    while (s.step < enumerated_at + refresh::kRecheckSteps - 1) s.tick();
    CHECK(s.queued_for(6) == 0);  // not before the check
    s.w.items[7] = item(0, 0);    // just loaded: the game has still to compute it, at the current table
    s.w.items[7].init = false;
    s.ticks(2);
    CHECK(s.queued_for(6) == 1 && s.queued_for(7) == 0);
    CHECK(s.w.items[7].init && s.w.items[7].max == 150);
    const uint32_t skipped = s.steps_skipped;
    s.ticks(300);  // more checks: never again in this revision, and 7 not at all (the game computed it at this revision)
    CHECK(s.queued_for(6) == 1 && s.queued_for(7) == 0 && s.q.all.size() == 6);
    CHECK(s.steps_skipped - skipped >= 300 - 5 * 2);  // between two checks a Pre does nothing (busy is false)
    s.w.items[6].stamp = 99;  // another item entity at that id
    s.ticks(static_cast<int>(refresh::kRecheckSteps) + 1);
    CHECK(s.queued_for(6) == 2);
    s.sweep.notify();
    s.ticks(3);
    CHECK(s.queued_for(6) == 3 && s.queued_for(7) == 1 && s.q.all.size() == 6 + 1 + 7);
    // the later checks queue nothing they do not have to: their passes end empty
    const auto done = s.finished();
    CHECK(!done.empty() && done.front().first_pass);
}

// ---- no change, no world, world end, find failures, dropped requests ----
void lifecycle() {
    Sim idle;
    for (KilnEntity e = 1; e <= 5; ++e) idle.w.items[e] = item(10, 100);
    idle.ticks(200);
    CHECK(idle.w.finds == 0 && idle.q.all.empty() && !idle.sweep.due());  // no durability change in this session: no work
    CHECK(!idle.sweep.busy(idle.step) && idle.reads_total() == 0);

    Sim s;
    for (KilnEntity e = 1; e <= 5; ++e) s.w.items[e] = item(10, 100);
    s.sweep.notify();
    s.ticks(3);
    CHECK(s.q.all.size() == 5 && s.sweep.active());
    s.program = false;
    s.sweep.notify();
    s.tick();  // queued again, in flight when the world ends
    CHECK(s.q.all.size() == 10 && s.sweep.in_flight() == 5);
    s.sweep.world_end();
    CHECK(!s.sweep.active() && s.sweep.in_flight() == 0 && !s.sweep.due());
    for (const Queued& x : s.q.pending) s.results.push_back(Result{x.ticket, KILN_ITEMS_GEAR_DROPPED, 0});  // the world's drop
    s.q.pending.clear();
    const uint32_t finds = s.w.finds;
    s.ticks(200);  // the next world: no change in this session yet
    CHECK(s.w.finds == finds && s.q.all.size() == 10 && s.sweep.in_flight() == 0);
    s.program = true;
    s.sweep.notify();
    s.ticks(3);
    CHECK(s.q.all.size() == 15);

    // a change while there is no server world (the menu, a joined client): nothing to refresh, nothing kept for later
    Sim menu;
    for (KilnEntity e = 1; e <= 5; ++e) menu.w.items[e] = item(10, 100);
    menu.world = false;
    menu.sweep.notify();
    menu.ticks(3);
    menu.world = true;
    menu.ticks(100);
    CHECK(menu.w.finds == 0 && menu.q.all.empty() && !menu.sweep.active());

    // find fails for a while: retried, nothing lost; no ItemState type at all: an empty pass
    Sim f;
    for (KilnEntity e = 1; e <= 5; ++e) f.w.items[e] = item(10, 100);
    f.w.fail_finds = 3;
    f.sweep.notify();
    f.ticks(3);
    CHECK(f.q.all.empty() && f.reports.back().find == KILN_ERR_UNAVAILABLE);
    f.ticks(3);
    CHECK(f.q.all.size() == 5);
    Sim none;
    none.w.no_type = true;
    none.sweep.notify();
    none.ticks(2);
    const auto empty = none.finished();
    CHECK(empty.size() == 1 && empty[0].pass.queued == 0 && empty[0].find == KILN_OK);

    // dropped (the program did not run for 10 s): queued again at the next check
    Sim d;
    for (KilnEntity e = 1; e <= 3; ++e) d.w.items[e] = item(10, 100);
    d.drop = true;
    d.sweep.notify();
    d.ticks(3);
    CHECK(d.q.all.size() == 3);
    const auto dropped = d.finished();
    CHECK(dropped.size() == 1 && dropped[0].pass.dropped == 3);
    d.drop = false;
    d.ticks(static_cast<int>(refresh::kRecheckSteps) + 2);
    CHECK(d.q.all.size() == 6 && d.cleared.size() == 3);
    // a result of no request of the sweep (or one from before the world ended) changes nothing
    d.sweep.done(987654, KILN_ITEMS_GEAR_DONE, KILN_ITEMS_GEAR_CHANGED_STATE);
    CHECK(d.sweep.in_flight() == 0);
}

// ---- kiln.internal.items: the seven leaves, and the caller's table checks ----
int calls = 0;
KilnItemsInternalApi table = {{sizeof(KilnItemsInternalApi), KILN_ITEMS_INTERNAL_VERSION}, [] { ++calls; }};
const void* service(KilnStr name, uint32_t version) {
    if (std::string(name.ptr, name.len) != KILN_ITEMS_INTERNAL_SERVICE) return nullptr;
    return version == KILN_ITEMS_INTERNAL_VERSION ? &table : nullptr;
}
void internal_table() {
    using kitems::internal::balance_durability_field;
    for (const char* p : {"durabilityStart", "durabilityGrowth", "rarityDurabilityMod.common", "rarityDurabilityMod.uncommon",
                          "rarityDurabilityMod.rare", "rarityDurabilityMod.epic", "rarityDurabilityMod.legendary"})
        CHECK(balance_durability_field(p));
    for (const char* p : {"durabilityLossCap", "rarityDurabilityMod", "rarityDurabilityMod.", "rarityDurabilityMod.mythic",
                          "rarityDurabilityMod.common.x", "playerLevelCap", "gemSlotProbability.common", "durabilityStartX", ""})
        CHECK(!balance_durability_field(p));
    KilnApi api{};
    api.service = &service;
    calls = 0;
    CHECK(kitems::internal::notify_balance_changed(&api) && calls == 1);
    table.header.version++;
    CHECK(!kitems::internal::notify_balance_changed(&api) && calls == 1);
    table.header.version--;
    table.header.size = sizeof(KilnServiceHeader);
    CHECK(!kitems::internal::notify_balance_changed(&api) && calls == 1);
    table.header.size = sizeof(KilnItemsInternalApi);
    CHECK(!kitems::internal::notify_balance_changed(nullptr));
    KilnApi none{};
    CHECK(!kitems::internal::notify_balance_changed(&none));
}
}  // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"refresh_plan_cases", refresh_plan_cases}, {"mixed_component_sets", mixed_component_sets}, {"resize_retry", resize_retry},
        {"backpressure", backpressure},             {"stale_stamp", stale_stamp},                 {"restore_and_newer_revision", restore_and_newer_revision},
        {"later_loaded", later_loaded},             {"lifecycle", lifecycle},                     {"internal_table", internal_table},
    };
    for (const auto& [name, fn] : tests) {
        const int before = fail;
        fn();
        std::printf("%s %s\n", fail == before ? "PASS" : "FAIL", name);
    }
    std::printf("durability_refresh_test: %d checks passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
