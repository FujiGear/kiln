// SPDX-License-Identifier: MIT
// kiln.knowledge's shared progression core (share_core.h, 0.2.0-dev.32.13): the step budget, one id's plan, a
// catch-up over a fake player map (budget split over steps, flags, skips, values gained meanwhile, faults, the player
// leaving, the record arriving), and the book (request shapes, limits, cancel, retire, status).
#include <cstddef>
#include <cstdio>
#include <map>
#include <string>

#include "share_core.h"

using namespace kiln::knowledge::share;

static int g_fail = 0, g_pass = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (c) ++g_pass;                                                      \
        else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

// A fake player: the static objects (type, expected flags) and the player's values; apply() does what the game's
// grant does (Bool set, Counter add, Flags set the bit), counted.
struct Fake {
    struct Obj {
        uint8_t type;
        uint32_t expected;
    };
    std::map<uint32_t, Obj> objects;
    std::map<uint32_t, uint32_t> values;
    uint32_t calls = 0, xp = 0;
    bool fault_on_call = false, gone = false, unreadable = false, stuck = false;
    uint32_t fault_after = ~0u;

    Look look(uint32_t id) const {
        Look l;
        l.ok = !unreadable;
        auto o = objects.find(id);
        if (o == objects.end()) return l;
        l.type = o->second.type;
        l.expected = o->second.expected;
        auto v = values.find(id);
        l.current = v == values.end() ? 0 : v->second;
        return l;
    }
    Grant apply(uint32_t id, uint8_t type, uint32_t value, bool no_xp) {
        Grant g;
        if (gone) {
            g.outcome = Outcome::Gone;
            std::snprintf(g.why, sizeof g.why, "player left");
            return g;
        }
        uint32_t& v = values[id];
        if (type == KILN_KNOW_FLAGS && (v >> value) & 1) {
            g.outcome = Outcome::Already;
            return g;
        }
        if (calls++ >= fault_after || fault_on_call) {
            g.outcome = Outcome::Fault;
            return g;
        }
        if (stuck) {
            g.outcome = Outcome::Failed;
            std::snprintf(g.why, sizeof g.why, "no change");
            return g;
        }
        switch (type) {
        case KILN_KNOW_BOOL: v = 1; break;
        case KILN_KNOW_COUNTER: v += value; break;
        default: v |= 1u << value; break;
        }
        if (no_xp) g.dropped = 1;
        else ++xp;
        return g;
    }
};

static KilnKnowledgeCatchUpRequest request(const std::vector<KilnKnowledgeEntry>& e, uint32_t flags = 0, uint32_t per_step = 0) {
    KilnKnowledgeCatchUpRequest r{};
    r.size = sizeof r;
    r.target = 3;
    r.entries = e.data();
    r.count = static_cast<uint32_t>(e.size());
    r.flags = flags;
    r.per_step = per_step;
    return r;
}

// One step for one catch-up with fresh budgets.
static bool step(CatchUp& c, Fake& f, uint32_t grants, uint32_t checks = kChecksPerStep, uint64_t at = 100) {
    return run(c, grants, checks, at, [&](uint32_t id) { return f.look(id); },
               [&](uint32_t id, uint8_t t, uint32_t v, bool nx) { return f.apply(id, t, v, nx); });
}

static void budget() {
    CHECK(queue_limit(2048) == 2016);
    CHECK(queue_limit(64) == 63);
    CHECK(queue_limit(0) == 0);
    CHECK(step_budget(2016, 0, 0) == 2016);
    CHECK(step_budget(2016, 2000, 10) == 6);
    CHECK(step_budget(2016, 2000, 16) == 0);
    CHECK(step_budget(2016, 4000, 0) == 0);
    CHECK(step_budget(2016, 0xffffffffu, 0xffffffffu) == 0);
}

static void plans() {
    Plan p = plan(KILN_KNOW_BOOL, 0, 0, 1);
    CHECK(p.need == Need::Grant && p.count == 1 && p.value[0] == 1);
    p = plan(KILN_KNOW_BOOL, 0, 1, 1);
    CHECK(p.need == Need::Reached && p.count == 0);
    p = plan(KILN_KNOW_BOOL, 0, 0, 0);
    CHECK(p.need == Need::Reached);
    p = plan(KILN_KNOW_COUNTER, 0, 3, 10);
    CHECK(p.need == Need::Grant && p.count == 1 && p.value[0] == 7);
    p = plan(KILN_KNOW_COUNTER, 0, 12, 10);  // above the target stays
    CHECK(p.need == Need::Reached);
    p = plan(KILN_KNOW_FLAGS, 0x0f, 0x05, 0xff);  // wanted 0x0f, has 0x05: bits 1 and 3
    CHECK(p.need == Need::Grant && p.count == 2 && p.value[0] == 1 && p.value[1] == 3);
    p = plan(KILN_KNOW_FLAGS, 0x0f, 0x0f, 0x0f);
    CHECK(p.need == Need::Reached);
    p = plan(KILN_KNOW_FLAGS, 0x0f, 0, 0xf0);  // none of its flags
    CHECK(p.need == Need::Skip);
    p = plan(KILN_KNOW_FLAGS, 0xffffffffu, 0, 0xffffffffu);
    CHECK(p.need == Need::Grant && p.count == 32 && p.value[31] == 31);
    p = plan(KILN_KNOW_NONE, 0, 0, 1);
    CHECK(p.need == Need::Skip);
    p = plan(7, 0, 0, 1);
    CHECK(p.need == Need::Skip);
}

static void catch_up() {
    Fake f;
    f.objects = {{10, {KILN_KNOW_BOOL, 0}}, {11, {KILN_KNOW_COUNTER, 0}}, {12, {KILN_KNOW_FLAGS, 0x0f}}, {13, {KILN_KNOW_BOOL, 0}}};
    f.values = {{13, 1}};
    // 14: no player object; 12 wants bits 0..3 of which it has bit 2
    f.values[12] = 0x4;
    std::vector<KilnKnowledgeEntry> e = {{10, 1}, {11, 5}, {12, 0xff}, {13, 1}, {14, 1}};
    Book b;
    KilnKnowledgeCatchUpRequest r = request(e, 0, 2);
    uint64_t id = 0;
    CHECK(b.add(7, &r, 50, &id) == KILN_OK && id == 1);
    e.clear();  // the book copied the entries
    CatchUp* c = b.live()[0];
    CHECK(c->st.state == KILN_KNOW_CATCHUP_WAITING && c->st.entries == 5 && c->per_step == 2);
    CHECK(!step(*c, f, 100));  // waiting: nothing runs
    wake(*c, false, true, 1, 60);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_WAITING && std::string(c->st.reason).find("loading") != std::string::npos);
    wake(*c, true, false, 0, 60);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_WAITING && std::string(c->st.reason).find("record") != std::string::npos);
    wake(*c, true, true, 1, 61);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_RUNNING && c->st.reason[0] == 0 && c->record_gen == 1);

    // per_step 2: step 1 grants 10 and 11; step 2 the flags 0, 1; step 3 flag 3, then 13 reached, 14 skipped -> DONE
    CHECK(step(*c, f, 100));
    CHECK(f.values[10] == 1 && f.values[11] == 5 && c->st.applied == 2 && c->st.reached == 2 && c->st.raised == 2);
    CHECK(step(*c, f, 100));
    CHECK(f.values[12] == 0x7 && c->st.applied == 4 && c->st.reached == 2);
    CHECK(step(*c, f, 100, kChecksPerStep, 120));
    CHECK(f.values[12] == 0xf && c->st.applied == 5);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_DONE && c->st.reached == 5 && c->st.raised == 3 && c->st.skipped == 1);
    CHECK(c->st.steps == 3 && c->st.failed == 0 && c->st.finished_step == 120 && f.xp == 5);
    CHECK(b.live_count() == 0 && b.retire() == 1 && b.live().empty());
    KilnKnowledgeCatchUpStatus s{};
    s.size = sizeof s;
    CHECK(b.status(id, &s) == KILN_OK && s.state == KILN_KNOW_CATCHUP_DONE && s.applied == 5 && s.size == sizeof s);
    CHECK(b.cancel(id, 130) == KILN_ERR_NOT_FOUND);  // final
}

static void budgets_and_checks() {
    Fake f;
    std::vector<KilnKnowledgeEntry> e;
    for (uint32_t i = 1; i <= 100; ++i) {
        f.objects[i] = {KILN_KNOW_BOOL, 0};
        if (i % 2) f.values[i] = 1;  // half already there: no grant, no budget
        e.push_back({i, 1});
    }
    Book b;
    KilnKnowledgeCatchUpRequest r = request(e, KILN_KNOW_CATCHUP_NO_EXPERIENCE);
    b.add(1, &r, 0, nullptr);
    CatchUp* c = b.live()[0];
    wake(*c, true, true, 1, 1);
    uint32_t grants = 10, checks = kChecksPerStep;
    run(*c, grants, checks, 2, [&](uint32_t id) { return f.look(id); },
        [&](uint32_t id, uint8_t t, uint32_t v, bool nx) { return f.apply(id, t, v, nx); });
    CHECK(grants == 0 && c->st.applied == 10 && c->st.experience_dropped == 10 && f.xp == 0);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_RUNNING);
    // the check budget bounds the reads of one step
    grants = 1000, checks = 7;
    run(*c, grants, checks, 3, [&](uint32_t id) { return f.look(id); },
        [&](uint32_t id, uint8_t t, uint32_t v, bool nx) { return f.apply(id, t, v, nx); });
    CHECK(checks == 0 && c->st.reached == 28 && c->st.applied == 14 && c->st.state == KILN_KNOW_CATCHUP_RUNNING);
    // the per-step default (256) and the whole set
    while (c->st.state == KILN_KNOW_CATCHUP_RUNNING) step(*c, f, 1000);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_DONE && c->st.applied == 50 && c->st.reached == 100);
    for (uint32_t i = 1; i <= 100; ++i) CHECK(f.values[i] == 1);

    // two catch-ups share one step's budget; rotation changes who goes first
    Book two;
    std::vector<KilnKnowledgeEntry> a = {{1, 1}, {2, 1}, {3, 1}}, z = {{4, 1}, {5, 1}, {6, 1}};
    Fake g;
    for (uint32_t i = 1; i <= 6; ++i) g.objects[i] = {KILN_KNOW_BOOL, 0};
    KilnKnowledgeCatchUpRequest ra = request(a), rz = request(z);
    two.add(1, &ra, 0, nullptr);
    two.add(1, &rz, 0, nullptr);
    for (CatchUp* x : two.live()) wake(*x, true, true, 1, 1);
    CHECK(two.live(1)[0]->id == 2 && two.live(2)[0]->id == 1);
    grants = 4, checks = kChecksPerStep;
    for (CatchUp* x : two.live())
        run(*x, grants, checks, 2, [&](uint32_t id) { return g.look(id); },
            [&](uint32_t id, uint8_t t, uint32_t v, bool nx) { return g.apply(id, t, v, nx); });
    CHECK(grants == 0 && two.live()[0]->st.applied == 3 && two.live()[1]->st.applied == 1);
}

static void meanwhile_and_failures() {
    // a flag the player gained between steps costs nothing
    Fake f;
    f.objects[20] = {KILN_KNOW_FLAGS, 0x7};
    std::vector<KilnKnowledgeEntry> e = {{20, 0x7}};
    Book b;
    KilnKnowledgeCatchUpRequest r = request(e, 0, 1);
    b.add(1, &r, 0, nullptr);
    CatchUp* c = b.live()[0];
    wake(*c, true, true, 1, 1);
    step(*c, f, 10);
    CHECK(f.values[20] == 0x1);
    f.values[20] |= 0x2;  // gained meanwhile
    step(*c, f, 10);
    CHECK(f.values[20] == 0x7 && c->st.applied == 2 && c->st.state == KILN_KNOW_CATCHUP_DONE);

    // A Counter whose turn was reached with no grant budget must re-read before applying next step.
    Fake counter;
    counter.objects = {{1, {KILN_KNOW_BOOL, 0}}, {2, {KILN_KNOW_COUNTER, 0}}};
    std::vector<KilnKnowledgeEntry> ce = {{1, 1}, {2, 10}};
    Book counters;
    auto cr = request(ce, 0, 1);
    counters.add(1, &cr, 0, nullptr);
    auto* cc = counters.live()[0];
    wake(*cc, true, true, 1, 1);
    step(*cc, counter, 10);
    counter.values[2] = 7;  // earned while the catch-up waited for the next step
    step(*cc, counter, 10);
    CHECK(counter.values[2] == 10 && cc->st.applied == 2 && cc->st.raised == 2);

    // a grant that does not raise the value: counted, reason kept, the catch-up goes on and ends DONE
    Fake s;
    s.objects = {{1, {KILN_KNOW_BOOL, 0}}, {2, {KILN_KNOW_BOOL, 0}}};
    s.stuck = true;
    std::vector<KilnKnowledgeEntry> e2 = {{1, 1}, {2, 1}};
    KilnKnowledgeCatchUpRequest r2 = request(e2);
    b.add(1, &r2, 0, nullptr);
    c = b.live()[1];
    wake(*c, true, true, 1, 1);
    step(*c, s, 10);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_DONE && c->st.failed == 2 && c->st.applied == 0 &&
          std::string(c->st.reason) == "no change");

    // a fault: FAILED
    Fake x;
    x.objects = {{1, {KILN_KNOW_BOOL, 0}}, {2, {KILN_KNOW_BOOL, 0}}};
    x.fault_after = 1;
    KilnKnowledgeCatchUpRequest r3 = request(e2);
    b.add(1, &r3, 0, nullptr);
    c = b.live()[2];
    wake(*c, true, true, 1, 1);
    step(*c, x, 10, kChecksPerStep, 9);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_FAILED && c->st.applied == 1 && c->st.failed == 1 && c->st.finished_step == 9);

    // the map does not read: FAILED
    Fake u;
    u.unreadable = true;
    KilnKnowledgeCatchUpRequest r4 = request(e2);
    b.add(1, &r4, 0, nullptr);
    c = b.live()[3];
    wake(*c, true, true, 1, 1);
    step(*c, u, 10);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_FAILED && std::string(c->st.reason).find("did not read") != std::string::npos);

    // the apply finds the player gone: PLAYER_LEFT
    Fake g;
    g.objects = {{1, {KILN_KNOW_BOOL, 0}}};
    g.gone = true;
    KilnKnowledgeCatchUpRequest r5 = request(e2);
    b.add(1, &r5, 0, nullptr);
    c = b.live()[4];
    wake(*c, true, true, 1, 1);
    step(*c, g, 10);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_PLAYER_LEFT && c->st.failed == 0);
    CHECK(b.retire() == 5 && b.live_count() == 0);
}

static void waiting_and_records() {
    Book b;
    std::vector<KilnKnowledgeEntry> e = {{1, 1}};
    KilnKnowledgeCatchUpRequest r = request(e);
    b.add(1, &r, 1000, nullptr);
    CatchUp* c = b.live()[0];
    wake(*c, true, false, 0, 1000 + kRecordWait - 1);
    CHECK(c->st.state == KILN_KNOW_CATCHUP_WAITING);
    wake(*c, true, false, 0, 1000 + kRecordWait);  // not seen in time: starts, says so
    CHECK(c->st.state == KILN_KNOW_CATCHUP_RUNNING && std::string(c->st.reason).find("without") != std::string::npos);
    // NOW starts at once once the update runs
    KilnKnowledgeCatchUpRequest rn = request(e, KILN_KNOW_CATCHUP_NOW);
    b.add(1, &rn, 5, nullptr);
    CatchUp* n = b.live()[1];
    wake(*n, true, false, 0, 6);
    CHECK(n->st.state == KILN_KNOW_CATCHUP_RUNNING && n->st.reason[0] == 0);
    // the record arrives while it runs: every id again
    Fake f;
    f.objects = {{1, {KILN_KNOW_BOOL, 0}}, {2, {KILN_KNOW_BOOL, 0}}};
    std::vector<KilnKnowledgeEntry> e2 = {{1, 1}, {2, 1}};
    KilnKnowledgeCatchUpRequest r2 = request(e2, KILN_KNOW_CATCHUP_NOW, 1);
    b.add(1, &r2, 5, nullptr);
    CatchUp* m = b.live()[2];
    wake(*m, true, false, 0, 6);
    step(*m, f, 10);
    CHECK(m->st.applied == 1 && m->cursor == 1);
    f.values.clear();  // the record replaced the map
    record_again(*m, 1);
    CHECK(m->cursor == 0 && m->st.reached == 0 && m->record_gen == 1);
    record_again(*m, 1);  // the same record: nothing
    step(*m, f, 10);
    step(*m, f, 10);
    CHECK(m->st.state == KILN_KNOW_CATCHUP_DONE && f.values[1] == 1 && f.values[2] == 1 && m->st.applied == 3);
}

static void book() {
    Book b;
    std::vector<KilnKnowledgeEntry> e = {{1, 1}};
    CHECK(Book::check(nullptr) == KILN_ERR_INVALID_ARGUMENT);
    KilnKnowledgeCatchUpRequest r = request(e);
    CHECK(Book::check(&r) == KILN_OK);
    r.size = 16;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e);
    r.target = 0;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e);
    r.count = 0;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e);
    r.count = kMaxEntries + 1;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e);
    r.entries = nullptr;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e, 0x4);
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e);
    r.target = 1024;
    CHECK(Book::check(&r) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(b.add(1, &r, 0, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    r = request(e, 0, 5);
    r.queue_below = 100;
    uint64_t qb = 0;
    CHECK(b.add(1, &r, 0, &qb) == KILN_OK && b.live()[0]->queue_below == 100 && b.live()[0]->per_step == 5);
    CHECK(b.cancel(qb, 1) == KILN_OK && b.retire() == 1);

    r = request(e);
    uint64_t ids[kMaxLive] = {};
    for (uint32_t i = 0; i < kMaxLive; ++i) CHECK(b.add(1, &r, 0, &ids[i]) == KILN_OK);
    uint64_t more = 0;
    CHECK(b.add(1, &r, 0, &more) == KILN_ERR_BUFFER_TOO_SMALL && more == 0);
    CHECK(b.cancel(ids[3], 77) == KILN_OK && b.cancel(ids[3], 78) == KILN_ERR_NOT_FOUND);
    CHECK(b.live_count() == kMaxLive - 1);
    CHECK(b.add(1, &r, 0, &more) == KILN_ERR_BUFFER_TOO_SMALL);  // a final one still counts until it retires
    CHECK(b.retire() == 1 && b.add(1, &r, 0, &more) == KILN_OK && more == kMaxLive + 2);  // ids: the queue_below one, 64, this
    KilnKnowledgeCatchUpStatus s{};
    CHECK(b.status(ids[3], &s) == KILN_OK && s.state == KILN_KNOW_CATCHUP_CANCELLED && s.finished_step == 77 &&
          s.size == sizeof s && std::string(s.reason) == "cancelled");
    KilnKnowledgeCatchUpStatus small{};
    small.size = 16;
    CHECK(b.status(ids[4], &small) == KILN_OK && small.size == 16 && small.state == KILN_KNOW_CATCHUP_WAITING);
    CHECK(b.status(9999, &s) == KILN_ERR_NOT_FOUND && b.status(ids[0], nullptr) == KILN_ERR_INVALID_ARGUMENT);

    // the player leaves: that target's live ones end; another target's stay
    KilnKnowledgeCatchUpRequest other = request(e);
    other.target = 9;
    Book c;
    uint64_t a = 0, z = 0;
    c.add(1, &r, 0, &a);
    c.add(1, &other, 0, &z);
    c.left(3, 40);
    KilnKnowledgeCatchUpStatus sa{}, sz{};
    c.status(a, &sa);
    c.status(z, &sz);
    CHECK(sa.state == KILN_KNOW_CATCHUP_PLAYER_LEFT && sa.finished_step == 40 && sz.state == KILN_KNOW_CATCHUP_WAITING);
    c.stop_all(41, "the world stopped");
    c.status(z, &sz);
    CHECK(sz.state == KILN_KNOW_CATCHUP_FAILED && std::string(sz.reason) == "the world stopped");
    c.status(a, &sa);
    CHECK(sa.state == KILN_KNOW_CATCHUP_PLAYER_LEFT);  // a final state stays
    // the last kKeepFinal final ones are kept
    std::vector<KilnKnowledgeCatchUpStatus> gone;
    CHECK(c.retire(&gone) == 2 && gone.size() == 2 && gone[0].id == a && gone[1].id == z);
    for (uint32_t i = 0; i < kKeepFinal; ++i) {
        uint64_t x = 0;
        c.add(1, &r, 0, &x);
        c.cancel(x, 50);
        c.retire();
    }
    CHECK(c.status(a, &sa) == KILN_ERR_NOT_FOUND);
}

int main() {
    static_assert(sizeof(KilnKnowledgeCatchUpRequest) == 32 && sizeof(KilnKnowledgeCatchUpStatus) == 200 &&
                  sizeof(KilnKnowledgeShareStatus) == 232 && sizeof(KilnKnowledgeResult) == 184);
    // kf-quest-xp: the managed mirror (Kiln.Quests KnowledgeNative.ShareStatus) pins the same offsets
    static_assert(offsetof(KilnKnowledgeShareStatus, quest_guard) == 28 &&
                  offsetof(KilnKnowledgeShareStatus, experience_dropped) == 32 &&
                  offsetof(KilnKnowledgeShareStatus, quest_experience_withheld) == 216 &&
                  offsetof(KilnKnowledgeShareStatus, guard_ready) == 224);  // kf-api-fixes (0.2.0-dev.32.14)
    budget();
    plans();
    catch_up();
    budgets_and_checks();
    meanwhile_and_failures();
    waiting_and_records();
    book();
    std::printf("share_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
