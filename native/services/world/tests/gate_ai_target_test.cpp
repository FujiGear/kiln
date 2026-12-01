// SPDX-License-Identifier: MIT
// Owned backend over the real byte codec, WriteQueue and coordinated pair executor. No game/Wine dependency. Every test
// runs on the layout of server 26430253 (= client 26430625) and again on server 27054986's (ai_target_builds.h); the
// binder takes the layout it is given (production: the game's reflection), and refuses everything without one.
#include "../gate_ai_target.h"
#include "../ai_target_layout.h"
#include "ai_target_builds.h"
#include <algorithm>
#include <array>
#include <deque>
#include <cstdio>
#include <limits>
#include <nlohmann/json.hpp>
#include <tuple>
#include <utility>

namespace {
namespace at = kw::aitarget;
namespace target = kw::gatetarget;
int passed = 0, failed = 0;
// the build the suite runs on now (main runs it on both)
const at::Layout *g_layout = &aibuilds::kOld;
const char *g_build = "26430253";
const at::Layout &L() { return *g_layout; }
void check(bool ok, const char *text) {
    std::printf("%s [%s] %s\n", ok ? "PASS" : "FAIL", g_build, text);
    ok ? ++passed : ++failed;
}
void check(bool ok, const std::string &text) { check(ok, text.c_str()); }
KilnStr ks(const char *s) {
    return {s, std::strlen(s)};
}
KilnContentValue vi(int64_t n) {
    KilnContentValue v{};
    v.type = KILN_CV_INT, v.i = n;
    return v;
}
template <class T> void put(std::vector<uint8_t> &b, size_t offset, T value) {
    std::memcpy(b.data() + offset, &value, sizeof value);
}
template <class T> T get(const std::vector<uint8_t> &b, size_t offset) {
    T v;
    std::memcpy(&v, b.data() + offset, sizeof v);
    return v;
}
struct Store : kw::WriteStore {
    std::map<uint32_t, std::vector<uint8_t>> blocks;
    std::map<uint32_t, uint32_t> lives;
    std::map<uint32_t, uint64_t> serials;
    unsigned reads = 0, marks = 0, lifetime_reads = 0;
    uint32_t fail_mark = 0;
    bool read(uint32_t, const kw::WriteType &t, const uint8_t **p, uint32_t *n) override {
        ++reads;
        auto i = blocks.find(t.hash);
        *p = i == blocks.end() ? nullptr : i->second.data();
        *n = i == blocks.end() ? 0 : static_cast<uint32_t>(i->second.size());
        return true;
    }
    bool mark(uint32_t, const kw::WriteType &t, uint8_t **p, uint32_t *n) override {
        ++marks;
        if (t.hash == fail_mark)
            return false;
        auto i = blocks.find(t.hash);
        *p = i == blocks.end() ? nullptr : i->second.data();
        *n = i == blocks.end() ? 0 : static_cast<uint32_t>(i->second.size());
        return true;
    }
    bool formulas(uint8_t *, const kw::WriteType &) override { return true; }
    bool change(KilnWorldChangeFn, uint32_t, uint8_t *, uint32_t, void *, bool *) override { return false; }
    bool generation(uint32_t e, uint64_t *out) override {
        *out = lives[e];
        return *out != 0;
    }
};
struct Fixture {
    Store store;
    kw::WriteQueue queue;
    kw::WriteType a, b;
    bool immediate = false, held = false;
    uint32_t state_a = KILN_WORLD_WRITES_READY, state_b = KILN_WORLD_WRITES_READY;
    KilnResult declaration = KILN_OK;
    at::Layout layout;  // what the backend is given (the build's, unless a test gives another)
    std::unique_ptr<target::Backend> backend;
    kw::gateframe::FrameFieldOps ops{};
    struct Waiting {
        void *work;
    };
    std::deque<Waiting> waiting;
    std::vector<KilnGateResult> results;
    uint64_t step = 0;
    // `given`: the layout the backend gets (default: the suite's build), `why` what read_layout said of it; the
    // components are the suite build's sizes either way
    explicit Fixture(const at::Layout *given = nullptr, const std::string &why = {}) : layout(given ? *given : L()) {
        store.blocks[target::kSelected] = std::vector<uint8_t>(L().selected_size);
        store.blocks[target::kAggro] = std::vector<uint8_t>(L().aggro_size);
        put<uint32_t>(sel(), at::info_entity(L()), 100);
        put<int64_t>(aggro(), L().switch_timer, 17);
        for (uint32_t e : {11, 100, 200, 300})
            store.lives[e] = 1;
        a.name = "SelectedTargets", a.hash = target::kSelected, a.state = state_a;
        b.name = "DynamicAggro", b.hash = target::kAggro, b.state = state_b;
        target::Host h;
        h.user = this;
        h.held = [](void *u) { return static_cast<Fixture *>(u)->held; };
        h.component = [](void *u, uint32_t, uint32_t hash, uint32_t *n) -> const uint8_t * {
            auto &f = *static_cast<Fixture *>(u);
            ++f.store.reads;
            auto i = f.store.blocks.find(hash);
            *n = i == f.store.blocks.end() ? 0 : static_cast<uint32_t>(i->second.size());
            return i == f.store.blocks.end() ? nullptr : i->second.data();
        };
        h.lifetime = [](void *u, uint32_t e) {
            auto &f = *static_cast<Fixture *>(u);
            ++f.store.lifetime_reads;
            KilnObjectRef ref{};
            ref.generation = f.store.lives[e], ref.session = 77;
            return target::Host::observed(ref, f.store.serials[e]);
        };
        h.declaration = [](void *u, std::string *reason) {
            auto &f = *static_cast<Fixture *>(u);
            if (reason)
                *reason = kw::gateframe::AiTargetDeclaration::refusal(f.declaration);
            return f.declaration;
        };
        h.state = [](void *u, uint32_t hash) {
            auto &f = *static_cast<Fixture *>(u);
            return hash == target::kSelected ? f.state_a : f.state_b;
        };
        h.submit = [](void *u, uint32_t e, uint32_t ca, uint32_t cb, kw::WritePairChangeFn change,
                      KilnWorldWriteFn done, void *ctx, uint64_t *ticket) {
            auto &f = *static_cast<Fixture *>(u);
            auto job = kw::write_pair_job(91, e, ca, cb, change, done, ctx);
            job.epoch = 1, job.has_generation = true, job.generation = f.store.lives[e];
            return f.queue.submit(std::move(job), f.step, ticket);
        };
        h.write_now = [](void *u, uint32_t e, uint32_t ca, uint32_t cb, kw::WritePairChangeFn change, void *ctx,
                         uint32_t *status) {
            auto &f = *static_cast<Fixture *>(u);
            if (!f.immediate)
                return false;
            kw::WritePairJob job;
            job.entity = e, job.component_a = ca, job.component_b = cb, job.change = change, job.user = ctx;
            kw::write_run_pair(job, &f.a, f.state_a, &f.b, f.state_b, f.store);
            *status = job.status;
            return true;
        };
        h.note = [](void *u, KilnOwner owner, uint32_t e, uint32_t before, uint32_t after, const std::string &source) {
            static_cast<Fixture *>(u)->notes.push_back({owner, e, before, after, source});
        };
        h.mod_of = [](void *, KilnOwner owner) { return "mod" + std::to_string(owner); };
        backend = std::make_unique<target::Backend>(h, layout, why);
        ops = backend->ops();
    }
    // Kiln's own writers: what the binder told the Gate, and what the caller's forget heard back
    struct Seen {
        KilnOwner owner;
        uint32_t entity, before, after;
        std::string source;
    };
    std::vector<Seen> notes;
    std::vector<KilnAiTargetForgetResult> forgot;
    KilnResult last = KILN_OK;
    static void KILN_CALL heard(const KilnAiTargetForgetResult *r, void *u) {
        static_cast<Fixture *>(u)->forgot.push_back(*r);
    }
    // a forget as kiln.internal.world.aitarget schedules it (Binder::internal: now inside the program, else queued)
    void forget(std::vector<target::Backend::Sheltered> list, KilnOwner service = 5) {
        void *work = nullptr;
        std::string why;
        last = backend->forget(service, 11, std::move(list), "Combat.Shelter", &heard, this, &work, &why);
        if (last != KILN_OK || !work)
            return;
        KilnGateResult out{};
        if (ops.write_now(ops.user, work, &out)) {
            ops.destroy(ops.user, work);
            return;
        }
        const auto accepted = submit(work);
        if (accepted == KILN_ERR_BUFFER_TOO_SMALL)
            waiting.push_back({work});
        else if (accepted != KILN_OK)
            ops.destroy(ops.user, work);
    }
    // kiln.creatures' PreferTarget as kiln.internal.world.aitarget schedules it
    void schedule(void *work) {
        KilnGateResult out{};
        if (ops.write_now(ops.user, work, &out)) {
            ops.destroy(ops.user, work);
            return;
        }
        const auto accepted = submit(work);
        if (accepted == KILN_ERR_BUFFER_TOO_SMALL)
            waiting.push_back({work});
        else if (accepted != KILN_OK)
            ops.destroy(ops.user, work);
    }
    unsigned prefer_works = 0;
    void prefer(KilnOwner owner, uint32_t target) {
        void *work = nullptr;
        std::string why;
        last = backend->prefer(owner, 11, target, "CreatureRef.PreferTarget", &work, &why);
        if (last == KILN_OK && work)
            ++prefer_works, schedule(work);
    }
    void unprefer(KilnOwner owner) {
        void *work = nullptr;
        last = backend->prefer_release(owner, 11, "CreatureRef.PreferTarget", &work);
        if (last == KILN_OK && work)
            schedule(work);
    }
    void release(std::vector<uint64_t> holds, KilnOwner service = 5) {
        backend->forget_release(service, holds.data(), static_cast<uint32_t>(holds.size()));
    }
    void slot(int i, uint32_t entity, uint8_t fill = 0x35) {
        const size_t base = at::slot_start(L(), static_cast<size_t>(i));
        std::fill(aggro().begin() + base, aggro().begin() + base + L().target_stride, fill);
        put<uint32_t>(aggro(), base + L().target_entity, entity);
        put<int64_t>(aggro(), at::slot_next_check(L(), i), 123);
    }
    uint32_t slot_entity(int i) {
        return get<uint32_t>(aggro(), at::slot_entity(L(), i));
    }
    int64_t next_check(int i) {
        return get<int64_t>(aggro(), at::slot_next_check(L(), i));
    }
    size_t internal(bool active_only = true) { return backend->internal_records(11, active_only); }
    std::vector<uint8_t> &sel() { return store.blocks.at(target::kSelected); }
    std::vector<uint8_t> &aggro() { return store.blocks.at(target::kAggro); }
    uint32_t selected() { return at::selected(L(), sel().data(), sel().size()); }
    int64_t timer() { return at::switch_timer(L(), aggro().data(), aggro().size()); }
    uint16_t counter() { return get<uint16_t>(sel(), at::info_counter(L())); }
    static KilnGateKey key() { return {sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, 11, 1}; }
    size_t records() { return backend->record_count(key()); }
    std::string journal() {
        std::vector<char> s(256 * 1024);
        size_t n = 0;
        const auto k = key();
        const auto rc = ops.journal_json(ops.user, &k, s.data(), s.size(), &n);
        return rc == KILN_OK ? std::string(s.data(), n) : std::string();
    }
    static void done(const KilnGateResult *result, void *ctx) {
        auto *pair = static_cast<std::pair<Fixture *, void *> *>(ctx);
        auto *f = pair->first;
        f->results.push_back(*result);
        f->ops.destroy(f->ops.user, pair->second);
        delete pair;
    }
    KilnResult submit(void *work) {
        auto *ctx = new std::pair<Fixture *, void *>{this, work};
        const auto rc = ops.submit(ops.user, work, &done, ctx);
        if (rc != KILN_OK)
            delete ctx;
        return rc;
    }
    void call(uint32_t event, uint32_t value, std::vector<KilnGateEffectHold> holds = {},
              uint32_t flags = KILN_GATE_EFFECT_F_WRITE_SCALAR, const char *mod = "a", KilnHandle claim = 0,
              uint32_t removal = KILN_GATE_REMOVAL_REVERT, target::Backend::Work::EditFn edit = nullptr,
              void *edit_user = nullptr) {
        KilnGateBindWrite w{};
        w.size = sizeof w;
        w.bind = holds.empty() ? KILN_GATE_BIND_ONCE : KILN_GATE_BIND_HOLD;
        if (event == KILN_GATE_EFFECT_END_HOLD || event == KILN_GATE_EFFECT_END_ONCE)
            w.bind = KILN_GATE_BIND_REVERT;
        w.field = kw::gateframe::kAiTarget, w.value = vi(value), w.hi = w.value, w.owner = 101, w.generation = 1,
        w.removal = removal, w.source = ks("test source");
        KilnGateBindEffect e{};
        e.size = sizeof e, e.event = event, e.flags = flags, e.session = 77, e.claim = claim, e.mod = ks(mod);
        e.expected = vi(selected()), e.holds = holds.data(), e.hold_count = static_cast<uint32_t>(holds.size());
        KilnGateResult out{};
        out.size = sizeof out, out.outcome = KILN_GATE_APPLIED, out.before = e.expected, out.after = w.value;
        void *work = nullptr;
        const auto k = key();
        const auto rc = ops.prepare(ops.user, &k, &w, &e, &work, &out);
        if (rc != KILN_OK || !work) {
            results.push_back(out);
            return;
        }
        static_cast<target::Backend::Work *>(work)->extra_edit = edit;
        static_cast<target::Backend::Work *>(work)->extra_user = edit_user;
        if (ops.write_now(ops.user, work, &out)) {
            results.push_back(out);
            ops.destroy(ops.user, work);
            return;
        }
        const auto accepted = submit(work);
        if (accepted == KILN_ERR_BUFFER_TOO_SMALL)
            waiting.push_back({work});
        else if (accepted != KILN_OK) {
            ops.destroy(ops.user, work);
            out.outcome = KILN_GATE_REFUSED;
            results.push_back(out);
        }
    }
    void apply() {
        auto batch = queue.take(512);
        for (auto &job : batch) {
            kw::write_run_pair(job, &a, state_a, &b, state_b, store);
            queue.complete(std::move(job), ++step);
        }
        queue.end_update();
    }
    void deliver() {
        auto jobs = queue.drain();
        kw::write_deliver(
            queue, jobs, [](KilnOwner) { return true; },
            [](kw::WriteJob &job) {
                KilnWorldWriteResult r{};
                r.size = sizeof r, r.status = job.status, r.length = job.length;
                r.before = job.read ? job.before.data() : nullptr, r.after = job.read ? job.after.data() : nullptr;
                r.reason = {job.reason.data(), job.reason.size()};
                job.callback(&r, job.user);
            });
        for (size_t n = waiting.size(); n && !waiting.empty(); --n) {
            auto w = waiting.front();
            waiting.pop_front();
            const auto rc = submit(w.work);
            if (rc == KILN_ERR_BUFFER_TOO_SMALL) {
                waiting.push_front(w);
                break;
            }
            if (rc != KILN_OK)
                ops.destroy(ops.user, w.work);
        }
    }
    void flush() {
        for (int i = 0; i < 12 && (queue.outstanding() || !waiting.empty()); ++i) {
            apply();
            deliver();
        }
    }
    ~Fixture() {
        flush();
        for (auto w : waiting)
            ops.destroy(ops.user, w.work);
    }
};
KilnGateEffectHold hold(KilnHandle id, const char *mod, uint32_t value) {
    KilnGateEffectHold h{};
    h.handle = id, h.owner = id + 100, h.generation = 1, h.removal = KILN_GATE_REMOVAL_REVERT;
    h.lo = vi(value), h.hi = h.lo, h.mod = ks(mod), h.source = ks("pin source");
    return h;
}
void test_target_once_select_and_none() {
    {
        Fixture f;
        const auto key = Fixture::key();
        KilnContentValue read{};
        check(f.ops.read(f.ops.user, &key, &read) == KILN_OK && read.type == KILN_CV_INT && read.i == 100,
              "test_target_once_select_and_none: read uses SelectedTargets and preserves integer identity");
        f.declaration = KILN_ERR_UNAVAILABLE;
        f.call(KILN_GATE_EFFECT_APPLY, 200);
        check(f.results.back().outcome == KILN_GATE_REFUSED && f.queue.outstanding() == 0 &&
                  std::string(f.results.back().reason) ==
                      kw::gateframe::AiTargetDeclaration::refusal(KILN_ERR_UNAVAILABLE),
              "test_target_once_select_and_none: early declaration refusal is retained without raw fallback");
        f.declaration = KILN_OK;
        f.state_b = KILN_WORLD_WRITES_PENDING;
        f.call(KILN_GATE_EFFECT_APPLY, 200);
        check(f.results.back().outcome == KILN_GATE_REFUSED && f.records() == 0 && f.selected() == 100,
              "test_target_once_select_and_none: pending second component is not READY");
    }
    for (bool now : {false, true}) {
        Fixture f;
        f.immediate = now;
        put<uint16_t>(f.sel(), at::info_counter(L()), 65535);
        f.sel()[at::info_flags(L())] = 7;
        auto expected = f.sel();
        auto untouched = f.aggro();
        at::select(L(), expected.data(), expected.size(), 200);
        f.call(KILN_GATE_EFFECT_APPLY, 200);
        if (!now)
            check(f.selected() == 100, "test_target_once_select_and_none: prepare never mutates live bytes");
        f.flush();
        check(f.sel() == expected && f.aggro() == untouched && f.counter() == 0,
              "test_target_once_select_and_none: codec select wraps counter and touches no other bytes");
        check(!f.results.empty() && f.results.back().outcome == KILN_GATE_APPLIED &&
                  f.results.back().before.type == KILN_CV_INT && f.results.back().before.i == 100 &&
                  f.results.back().after.i == 200,
              "test_target_once_select_and_none: actual integer before/after receipt");
        at::select(L(), expected.data(), expected.size(), 0);
        f.call(KILN_GATE_EFFECT_APPLY, 0);
        f.flush();
        check(f.sel() == expected && f.aggro() == untouched,
              "test_target_once_select_and_none: None clears by codec transition without arming preference");
        check(f.records() > 0, "test_target_once_select_and_none: committed selection has owned evidence");
    }
}
void test_target_pin_already_selected() {
    Fixture f;
    auto before = f.sel();
    auto a = hold(1, "a", 100);
    f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
    f.flush();
    check(f.timer() == INT64_MAX && f.sel() == before,
          "test_target_pin_already_selected: equal pin arms without selection transition");
    for (int i = 0; i < 3; ++i) {
        f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
        f.flush();
    }
    check(f.timer() == INT64_MAX && f.sel() == before,
          "test_target_pin_already_selected: equal checks do not fabricate transitions");
    at::select(L(), f.sel().data(), f.sel().size(), 300);
    const auto count = f.counter();
    f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
    f.flush();
    check(f.selected() == 100 && f.counter() == static_cast<uint16_t>(count + 1),
          "test_target_pin_already_selected: application reasserts after game changes since the Gate read");
    for (int i = 0; i < 16; ++i) {
        at::select(L(), f.sel().data(), f.sel().size(), 300);
        f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
        f.flush();
    }
    const auto evidence = nlohmann::json::parse(f.journal());
    check(evidence.at("records").size() <= 2, "test_target_pin_already_selected: repeated game overwrites coalesce one "
                                              "causal claim, not an unbounded history");
}
void test_target_timer_only_release() {
    Fixture f;
    auto before = f.sel();
    auto a = hold(1, "a", 100);
    f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
    f.flush();
    check(f.timer() == INT64_MAX && f.records() > 0,
          "test_target_timer_only_release: timer-only application is recorded");
    f.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, 0, "a", 1);
    f.flush();
    check(f.timer() == 0 && f.sel() == before,
          "test_target_timer_only_release: last claim disarms, never restores captured arbitrary timer");
    check(f.records() == 0, "test_target_timer_only_release: successful cleanup retires owned effects");
    Fixture ended;
    ended.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    ended.flush();
    const auto a_bytes = ended.sel(), b_bytes = ended.aggro();
    const auto reads = ended.store.reads, lives = ended.store.lifetime_reads;
    ended.call(KILN_GATE_EFFECT_WORLD_END, 200, {}, KILN_GATE_EFFECT_F_NO_MEMORY);
    ended.flush();
    check(ended.sel() == a_bytes && ended.aggro() == b_bytes && ended.records() == 0 && ended.store.reads == reads &&
              ended.store.lifetime_reads == lives,
          "test_target_timer_only_release: world end discards session evidence without queued disarm or memory access");
}
void test_target_two_owners() {
    for (bool equal : {false, true})
        for (bool winner : {false, true}) {
            Fixture f;
            auto a = hold(1, "a", 200), b = hold(2, "b", equal ? 200 : 300);
            f.call(KILN_GATE_EFFECT_APPLY, 200, {a}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "a");
            f.flush();
            f.call(KILN_GATE_EFFECT_APPLY, equal ? 200 : 300, {a, b}, equal ? 0 : KILN_GATE_EFFECT_F_WRITE_SCALAR, "b");
            f.flush();
            if (winner)
                f.call(KILN_GATE_EFFECT_END_HOLD, 200, {a}, equal ? 0 : KILN_GATE_EFFECT_F_WRITE_SCALAR, "b", 2);
            else
                f.call(KILN_GATE_EFFECT_END_HOLD, equal ? 200 : 300, {b}, 0, "a", 1);
            f.flush();
            check(f.timer() == INT64_MAX && f.selected() == (winner  ? 200u
                                                             : equal ? 200u
                                                                     : 300u),
                  "test_target_two_owners: winner or nonwinner removal cannot disarm remaining claim");
            if (winner && !equal) {
                const auto evidence = nlohmann::json::parse(f.journal());
                const auto &last = evidence.at("records").back();
                check(last.value("causeMod", std::string()) == "b" && last.value("causeClaim", uint64_t{0}) == 2 &&
                          last.at("mod") == "a" && last.at("claim") == 1,
                      "test_target_two_owners: cleanup evidence distinguishes the departing cause from the remaining "
                      "physical owner");
            }
            f.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, winner ? "a" : "b",
                   winner ? 1 : 2);
            f.flush();
            check(f.selected() == 100 && f.timer() == 0,
                  "test_target_two_owners: final owner unwinds selection and shared timer");
        }
    Fixture keep;
    auto a = hold(1, "a", 200);
    keep.call(KILN_GATE_EFFECT_APPLY, 200, {a});
    keep.flush();
    keep.call(KILN_GATE_EFFECT_END_HOLD, 200, {}, 0, "a", 1, KILN_GATE_REMOVAL_KEEP);
    keep.flush();
    check(keep.selected() == 200 && keep.timer() == 0,
          "test_target_two_owners: KEEP preserves selection but releases preference");
    Fixture reload;
    reload.call(KILN_GATE_EFFECT_APPLY, 200, {a});
    reload.flush();
    auto replacement = hold(3, "a", 200);
    reload.call(KILN_GATE_EFFECT_REPLACE_HOLD, 200, {replacement}, 0, "a", 1);
    reload.flush();
    check(reload.timer() == INT64_MAX && reload.journal().find("\"claim\":3") != std::string::npos,
          "test_target_two_owners: same-mod replacement transfers ownership without disarm");
    reload.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "a", 3);
    reload.flush();
    check(reload.selected() == 100 && reload.timer() == 0,
          "test_target_two_owners: replacement claim owns final cleanup");
    Fixture borrowed;
    std::string mod = "borrowed", source = "borrowed source";
    auto snapshot = hold(9, mod.c_str(), 200);
    snapshot.source = ks(source.c_str());
    borrowed.call(KILN_GATE_EFFECT_APPLY, 200, {snapshot}, KILN_GATE_EFFECT_F_WRITE_SCALAR, mod.c_str());
    mod.assign(128, 'x');
    source.assign(128, 'y');
    snapshot.lo = vi(300);
    borrowed.flush();
    check(borrowed.selected() == 200 && borrowed.journal().find("borrowed source") != std::string::npos,
          "test_target_two_owners: queued work owns borrowed claims, strings and values");
}
void test_target_effect_revert_keep_and_drift() {
    Fixture f;
    f.call(KILN_GATE_EFFECT_APPLY, 200);
    f.flush();
    f.call(KILN_GATE_EFFECT_APPLY, 300, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "b");
    f.flush();
    f.sel()[0x200] = 0x77;
    f.aggro()[0xa10] = 0x66;
    f.call(KILN_GATE_EFFECT_END_ONCE, 200, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "b");
    f.flush();
    f.call(KILN_GATE_EFFECT_END_ONCE, 100);
    f.flush();
    check(f.selected() == 100 && f.counter() == 4 && f.sel()[0x200] == 0x77 && f.aggro()[0xa10] == 0x66,
          "test_target_effect_revert_keep_and_drift: legitimate unwind updates guards, increments counters and "
          "preserves unrelated bytes");
    Fixture keep;
    keep.call(KILN_GATE_EFFECT_APPLY, 200);
    keep.flush();
    auto before = keep.sel();
    keep.call(KILN_GATE_EFFECT_END_ONCE, 200, {}, 0, "a", 0, KILN_GATE_REMOVAL_KEEP);
    keep.flush();
    check(keep.sel() == before && keep.records() == 0,
          "test_target_effect_revert_keep_and_drift: once KEEP retires without rewinding selection");
    Fixture drift;
    drift.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    drift.flush();
    put<int64_t>(drift.aggro(), L().switch_timer, 44);
    auto agg = drift.aggro();
    auto sel = drift.sel();
    drift.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "a", 1);
    drift.flush();
    check(drift.aggro() == agg && drift.sel() == sel && drift.results.back().outcome == KILN_GATE_REFUSED,
          "test_target_effect_revert_keep_and_drift: owned timer drift refuses cleanup without half restoration");
    Fixture dependency;
    dependency.call(KILN_GATE_EFFECT_APPLY, 200);
    dependency.flush();
    put<uint16_t>(dependency.sel(), at::info_counter(L()), 9);
    before = dependency.sel();
    dependency.call(KILN_GATE_EFFECT_END_ONCE, 100);
    dependency.flush();
    check(dependency.sel() == before && std::string(dependency.results.back().reason).find("gate:drifted") == 0,
          "test_target_effect_revert_keep_and_drift: selection dependency drift is preserved");
}
void test_target_slot_only_effect_record() {
    Fixture f;
    const int slot = 2;
    const size_t base = at::slot_start(L(), slot);
    std::fill(f.aggro().begin() + base, f.aggro().begin() + base + L().target_stride, 0x35);
    put<uint32_t>(f.aggro(), base + L().target_entity, 200);
    put<int64_t>(f.aggro(), at::slot_next_check(L(), slot), 123);
    auto before = f.aggro();
    const auto selection = f.sel();
    auto forget = [](uint8_t *, uint32_t, uint8_t *b, uint32_t n, void *) { at::forget_slot(L(), b, n, 2); };
    f.call(KILN_GATE_EFFECT_APPLY, 100, {}, 0, "slot", 0, KILN_GATE_REMOVAL_REVERT, forget);
    f.flush();
    check(f.sel() == selection && at::slot_of(L(), f.aggro().data(), f.aggro().size(), 200) == -1 && f.records() > 0,
          "test_target_slot_only_effect_record: forgotten-slot/query-time edits are recorded with unchanged selection");
    f.aggro()[0xa10] = 0x77;
    before[0xa10] = 0x77;
    f.call(KILN_GATE_EFFECT_END_ONCE, 100, {}, 0, "slot");
    f.flush();
    check(f.aggro() == before && f.sel() == selection,
          "test_target_slot_only_effect_record: only owned spans restored, unrelated bytes and selection survive");
    check(f.journal().find("\"spans\"") != std::string::npos && f.journal().find("\"revision\"") != std::string::npos,
          "test_target_slot_only_effect_record: journal exposes causal span and revision evidence");
    Fixture layered;
    const size_t offset = at::slot_start(L(), 2) + 0x10;
    layered.aggro()[offset] = 0x11;
    auto layer_a = [](uint8_t *, uint32_t, uint8_t *b, uint32_t, void *) {
        b[at::slot_start(L(), 2) + 0x10] = 0x22;
    };
    auto layer_b = [](uint8_t *, uint32_t, uint8_t *b, uint32_t, void *) {
        b[at::slot_start(L(), 2) + 0x10] = 0x33;
    };
    layered.call(KILN_GATE_EFFECT_APPLY, 100, {}, 0, "a", 0, KILN_GATE_REMOVAL_REVERT, layer_a);
    layered.flush();
    layered.call(KILN_GATE_EFFECT_APPLY, 100, {}, 0, "b", 0, KILN_GATE_REMOVAL_REVERT, layer_b);
    layered.flush();
    layered.call(KILN_GATE_EFFECT_END_ONCE, 100, {}, 0, "a");
    layered.flush();
    check(layered.aggro()[offset] == 0x33,
          "test_target_slot_only_effect_record: removing a nonwinning span owner preserves the later owner");
    layered.call(KILN_GATE_EFFECT_END_ONCE, 100, {}, 0, "b");
    layered.flush();
    check(layered.aggro()[offset] == 0x11,
          "test_target_slot_only_effect_record: surviving span inherits the removed layer's basis");
}
void test_target_failed_pair_has_no_effect_record() {
    Fixture control;
    control.call(KILN_GATE_EFFECT_APPLY, 200);
    control.apply();
    check(control.records() == 0,
          "test_target_failed_pair_has_no_effect_record: copies are not promoted before DONE receipt");
    control.deliver();
    check(control.records() > 0,
          "test_target_failed_pair_has_no_effect_record: successful DONE promotes owned evidence");
    Fixture f;
    const auto before_a = f.sel(), before_b = f.aggro();
    f.store.fail_mark = target::kAggro;
    f.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    f.apply();
    check(f.records() == 0 && f.sel() == before_a && f.aggro() == before_b && f.store.marks == 2,
          "test_target_failed_pair_has_no_effect_record: second mark failure commits neither component");
    f.deliver();
    check(f.records() == 0 && f.results.back().outcome != KILN_GATE_APPLIED,
          "test_target_failed_pair_has_no_effect_record: failed pair never creates receipt or owned record");
    Fixture missing;
    missing.store.blocks.erase(target::kAggro);
    missing.call(KILN_GATE_EFFECT_APPLY, 200);
    missing.flush();
    check(missing.selected() == 100 && missing.records() == 0 && missing.results.back().outcome != KILN_GATE_APPLIED,
          "test_target_failed_pair_has_no_effect_record: missing second component is not partial success");
}
void test_target_lifetime_and_revision() {
    Fixture source;
    source.call(KILN_GATE_EFFECT_APPLY, 200);
    source.store.lives[11] = 2;
    source.flush();
    check(source.selected() == 100 && source.records() == 0,
          "test_target_lifetime_and_revision: source reuse never writes the new entity");
    Fixture dest;
    dest.call(KILN_GATE_EFFECT_APPLY, 200);
    dest.store.lives[200] = 2;
    dest.flush();
    check(dest.selected() == 100 && dest.records() == 0,
          "test_target_lifetime_and_revision: destination reuse before application is refused");
    Fixture base;
    base.call(KILN_GATE_EFFECT_APPLY, 200);
    base.flush();
    base.store.lives[100] = 2;
    base.call(KILN_GATE_EFFECT_END_ONCE, 100);
    base.flush();
    check(base.selected() == 200 && base.results.back().outcome != KILN_GATE_APPLIED,
          "test_target_lifetime_and_revision: restoration cannot select a reused prior destination");
    Fixture player;
    player.store.serials[11] = 123;
    player.call(KILN_GATE_EFFECT_APPLY, 200);
    player.store.serials[11] = 456;
    player.flush();
    check(
        player.selected() == 100 && player.records() == 0,
        "test_target_lifetime_and_revision: player session reuse is detected even when entity generation is unchanged");
    Fixture player_dest;
    player_dest.store.serials[200] = 123;
    player_dest.call(KILN_GATE_EFFECT_APPLY, 200);
    player_dest.store.serials[200] = 456;
    player_dest.flush();
    check(player_dest.selected() == 100 && player_dest.records() == 0,
          "test_target_lifetime_and_revision: destination connection identity is not merely its world generation");
    Fixture pinned;
    pinned.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    pinned.flush();
    at::select(L(), pinned.sel().data(), pinned.sel().size(), 100);
    pinned.store.lives[200] = 2;
    pinned.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    pinned.flush();
    check(pinned.selected() == 100 && pinned.results.back().outcome != KILN_GATE_APPLIED,
          "test_target_lifetime_and_revision: persistent pin does not rebind its destination to a reused entity on "
          "later checks");
    Fixture world;
    world.call(KILN_GATE_EFFECT_APPLY, 200);
    const auto reads = world.store.reads, life_reads = world.store.lifetime_reads;
    world.ops.world_changing(world.ops.user);
    check(world.store.reads == reads && world.store.lifetime_reads == life_reads,
          "test_target_lifetime_and_revision: world invalidation only changes metadata epoch");
    world.flush();
    check(world.selected() == 100 && world.records() == 0,
          "test_target_lifetime_and_revision: invalidated queued work cannot commit into next world");
    world.call(KILN_GATE_EFFECT_APPLY, 300);
    world.flush();
    check(world.selected() == 300 && world.records() > 0,
          "test_target_lifetime_and_revision: fresh world is unaffected by old receipts");
    Fixture release;
    release.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    release.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, 0, "a", 1);
    release.flush();
    check(release.selected() == 100 && release.timer() == 17 && release.records() == 0,
          "test_target_lifetime_and_revision: release before application cancels uncommitted hold work");
    Fixture newer;
    newer.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    newer.call(KILN_GATE_EFFECT_APPLY, 300, {hold(1, "a", 300)});
    newer.flush();
    check(newer.selected() == 300 && newer.counter() == 1 && newer.timer() == INT64_MAX,
          "test_target_lifetime_and_revision: superseded queued hold never fabricates an older transition");
    Fixture stale_cleanup;
    stale_cleanup.call(KILN_GATE_EFFECT_APPLY, 200);
    stale_cleanup.flush();
    stale_cleanup.call(KILN_GATE_EFFECT_APPLY, 300, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "b");
    stale_cleanup.call(KILN_GATE_EFFECT_END_ONCE, 100);
    stale_cleanup.flush();
    check(stale_cleanup.selected() == 300 && stale_cleanup.results.back().outcome == KILN_GATE_REFUSED,
          "test_target_lifetime_and_revision: an earlier removal decision cannot overwrite a later committed owner "
          "while awaiting its receipt");
    Fixture aba_cleanup;
    aba_cleanup.call(KILN_GATE_EFFECT_APPLY, 200);
    aba_cleanup.flush();
    aba_cleanup.call(KILN_GATE_EFFECT_APPLY, 300, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "b");
    aba_cleanup.call(KILN_GATE_EFFECT_APPLY, 200, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "c");
    aba_cleanup.call(KILN_GATE_EFFECT_END_ONCE, 100);
    aba_cleanup.flush();
    check(aba_cleanup.selected() == 200 && aba_cleanup.counter() == 3 &&
              aba_cleanup.results.back().outcome == KILN_GATE_REFUSED,
          "review: a removal decision cannot overwrite a later owner after selection returns to the same id");
    const auto memory = newer.store.reads, life = newer.store.lifetime_reads;
    newer.call(KILN_GATE_EFFECT_KEY_GONE, 300, {}, KILN_GATE_EFFECT_F_NO_MEMORY);
    newer.flush();
    check(newer.records() == 0 && newer.store.reads == memory && newer.store.lifetime_reads == life,
          "test_target_lifetime_and_revision: key-gone discards records without memory access");
}
// the newest effect record of a journal (an empty object when there is none)
nlohmann::json newest(const nlohmann::json &j) {
    const auto &r = j.at("records");
    return r.empty() ? nlohmann::json::object() : r.back();
}
target::Backend::Sheltered sheltered(uint32_t entity, std::vector<std::pair<uint64_t, KilnOwner>> claims) {
    target::Backend::Sheltered s;
    s.entity = entity;
    for (auto [hold, owner] : claims) {
        target::Backend::ShelterClaim c;
        c.hold = hold, c.owner = owner;
        s.claims.push_back(c);
    }
    return s;
}
// ai.target step 4: kiln.combat's shelter forgets through the binder (kiln.internal.world.aitarget)
void test_forget_slots_and_unheld_selection() {
    for (bool now : {false, true}) {
        Fixture f;
        f.immediate = now;
        at::select(L(), f.sel().data(), f.sel().size(), 200);  // the enemy targets the sheltered player
        const auto counter = f.counter();
        f.slot(1, 200);
        f.slot(4, 300);
        const auto other = std::vector<uint8_t>(f.aggro().begin() + 4 * L().target_stride,
                                                f.aggro().begin() + 5 * L().target_stride);
        f.forget({sheltered(200, {{1, 501}})});
        if (!now)
            check(f.selected() == 200 && f.slot_entity(1) == 200 && f.notes.empty(),
                  "test_forget_slots_and_unheld_selection: submission never writes and tells nothing");
        f.flush();
        check(f.last == KILN_OK && f.slot_entity(1) == 0 && f.next_check(1) == 0 &&
                  std::all_of(f.aggro().begin() + L().target_stride, f.aggro().begin() + 2 * L().target_stride,
                              [](uint8_t b) { return b == 0; }),
              "test_forget_slots_and_unheld_selection: the sheltered slot is reset as the game resets one");
        check(std::equal(other.begin(), other.end(), f.aggro().begin() + 4 * L().target_stride) && f.next_check(4) == 123,
              "test_forget_slots_and_unheld_selection: another entity's slot is untouched");
        check(f.selected() == 0 && f.counter() == static_cast<uint16_t>(counter + 1) &&
                  f.sel()[at::info_flags(L())] == 0 && f.timer() == 0,
              "test_forget_slots_and_unheld_selection: an unheld sheltered selection is dropped (none, counter + 1, next "
              "change allowed now)");
        check(f.forgot.size() == 1 && f.forgot[0].slots == 1 && f.forgot[0].dropped == 200 && f.forgot[0].kept == 0 &&
                  f.forgot[0].status == KILN_WORLD_WRITE_DONE && f.forgot[0].creature == 11,
              "test_forget_slots_and_unheld_selection: the caller hears what applied");
        check(f.notes.size() == 1 && f.notes[0].owner == 501 && f.notes[0].entity == 11 && f.notes[0].before == 200 &&
                  f.notes[0].after == 0 && f.notes[0].source == "Combat.Shelter",
              "test_forget_slots_and_unheld_selection: the applied change is told once under the claim's owner");
        const auto j = nlohmann::json::parse(f.journal());
        const auto r = newest(j);
        check(f.internal() == 1 && r.value("via", "") == "shelter" && r.value("shares", nlohmann::json::array()).size() == 1 &&
                  r.at("shares")[0].at("owner") == 501 && r.at("entities")[0] == 200 && !r.at("spans").empty(),
              "test_forget_slots_and_unheld_selection: the actual effect is recorded under ai.target with its claim");
    }
}
void test_forget_held_target_kept() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    put<int64_t>(f.aggro(), L().switch_timer, INT64_MAX);  // a preference or a pin holds it
    const auto selection = f.sel();
    f.slot(0, 200);
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.slot_entity(0) == 0 && f.sel() == selection && f.timer() == INT64_MAX,
          "test_forget_held_target_kept: a held target stays selected, its slot is still reset");
    check(f.forgot.size() == 1 && f.forgot[0].kept == 200 && f.forgot[0].dropped == 0 && f.forgot[0].slots == 1,
          "test_forget_held_target_kept: the result says it was kept");
    check(f.notes.size() == 1 && f.notes[0].before == 200 && f.notes[0].after == 200,
          "test_forget_held_target_kept: the slot-only effect is told with the selection unchanged");
}
void test_forget_unrelated_current_target() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 300);
    const auto selection = f.sel();
    f.slot(2, 200);
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.slot_entity(2) == 0 && f.sel() == selection && f.timer() == 17,
          "test_forget_unrelated_current_target: an unrelated current target, counter and timer are untouched");
    check(f.forgot.size() == 1 && f.forgot[0].dropped == 0 && f.forgot[0].kept == 0 && f.forgot[0].slots == 1,
          "test_forget_unrelated_current_target: only the sheltered slot is reset");
    Fixture none;
    at::select(L(), none.sel().data(), none.sel().size(), 300);
    const auto a = none.sel(), b = none.aggro();
    none.forget({sheltered(200, {{1, 501}})});
    none.flush();
    check(none.sel() == a && none.aggro() == b && none.notes.empty() && none.internal() == 0 &&
              none.forgot.size() == 1 && none.forgot[0].status == KILN_WORLD_WRITE_UNCHANGED,
          "test_forget_unrelated_current_target: nothing to forget writes nothing, records and tells nothing");
}
void test_forget_overlapping_owners_share_one_effect() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    f.forget({sheltered(200, {{1, 501}, {2, 502}})});
    f.flush();
    f.slot(3, 200);  // it gathers the player again
    f.forget({sheltered(200, {{1, 501}, {2, 502}})});
    f.flush();
    const auto j = nlohmann::json::parse(f.journal());
    size_t shelter = 0;
    for (const auto &r : j.at("records"))
        shelter += r.at("via") == "shelter";
    const auto r = newest(j);
    check(f.internal() == 1 && shelter == 1 && r.at("shares").size() == 2 && r.at("writes") == 2 &&
              r.at("mod") == "mod5" && r.at("owner") == 5,
          "test_forget_overlapping_owners_share_one_effect: one physical effect, one record with both claims, no first "
          "owner");
    size_t a = 0, b = 0;
    for (const auto &n : f.notes)
        a += n.owner == 501, b += n.owner == 502;
    check(a == 2 && b == 2 && f.notes.size() == 4,
          "test_forget_overlapping_owners_share_one_effect: each owner of the shared effect is told of each application");
}
void test_forget_release_is_not_target_none() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    f.forget({sheltered(200, {{1, 501}, {2, 502}})});
    f.flush();
    at::select(L(), f.sel().data(), f.sel().size(), 200);  // the game picks the player again once sheltering ends
    f.slot(5, 200);
    const auto a = f.sel(), b = f.aggro();
    const auto marks = f.store.marks;
    const auto notes = f.notes.size();
    f.release({1});
    f.flush();
    auto j = nlohmann::json::parse(f.journal());
    check(f.internal() == 1 && newest(j).at("shares").size() == 1 &&
              newest(j).at("shares")[0].at("owner") == 502,
          "test_forget_release_is_not_target_none: one owner's release leaves the shared effect to the other");
    f.release({2});
    f.flush();
    j = nlohmann::json::parse(f.journal());
    check(f.sel() == a && f.aggro() == b && f.store.marks == marks && f.notes.size() == notes && f.queue.outstanding() == 0,
          "test_forget_release_is_not_target_none: releasing writes nothing (no target none, nothing restored)");
    check(f.internal() == 0 && f.internal(false) == 1 && newest(j).at("terminal") == "released" &&
              newest(j).at("active") == false,
          "test_forget_release_is_not_target_none: the last claim's release closes the record");
    for (bool all : {false, true}) {
        Fixture pending;
        pending.slot(0, 200);
        pending.forget({sheltered(200, {{1, 501}, {2, 502}})});
        pending.apply();  // the pair committed, but its receipt has not reached the next Pre yet
        const auto selected = pending.sel(), aggro = pending.aggro();
        pending.release(all ? std::vector<uint64_t>{1, 2} : std::vector<uint64_t>{1});
        pending.deliver();
        const auto receipt = newest(nlohmann::json::parse(pending.journal()));
        check(receipt.at("shares").size() == (all ? 0u : 1u) &&
                  (all || receipt.at("shares")[0].at("owner") == 502) &&
                  receipt.at("active") == !all && (all ? receipt.at("terminal") == "released" : true),
              "test_forget_release_is_not_target_none: a receipt cannot revive claims released after application");
        check(pending.sel() == selected && pending.aggro() == aggro && pending.notes.size() == 2,
              "test_forget_release_is_not_target_none: late release preserves bytes and both actual causal notes");
    }
}
void test_forget_claims_released_before_it_runs() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    f.slot(1, 300);
    const auto a = f.sel(), b = f.aggro();
    f.forget({sheltered(200, {{1, 501}}), sheltered(300, {{2, 502}})});
    f.release({1, 2});  // off the tick thread, enqueued by the shelter and handed over before the step
    f.flush();
    check(f.sel() == a && f.aggro() == b && f.notes.empty() && f.internal(false) == 0 && f.forgot.size() == 1 &&
              f.forgot[0].slots == 0 && f.forgot[0].dropped == 0,
          "test_forget_claims_released_before_it_runs: an entity whose claims ended is not forgotten");
    Fixture partial;
    partial.slot(0, 200);
    partial.slot(1, 300);
    partial.forget({sheltered(200, {{1, 501}}), sheltered(300, {{2, 502}})});
    partial.release({2});
    partial.flush();
    check(partial.slot_entity(0) == 0 && partial.slot_entity(1) == 300 && partial.notes.size() == 1 &&
              partial.notes[0].owner == 501,
          "test_forget_claims_released_before_it_runs: the entity still claimed is forgotten, the other is not");
}
void test_forget_reevaluates_current_bytes() {
    Fixture f;
    f.slot(0, 200);
    f.forget({sheltered(200, {{1, 501}})});
    // between submission and the step: the game moved the player to another slot and selected him
    f.slot(0, 400);
    f.slot(3, 200);
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.flush();
    check(f.slot_entity(0) == 400 && f.slot_entity(3) == 0 && f.selected() == 0 && f.forgot.size() == 1 &&
              f.forgot[0].dropped == 200,
          "test_forget_reevaluates_current_bytes: the bytes of the step decide, never a stale slot mask");
}
void test_forget_failed_or_stale_has_no_effect() {
    Fixture f;
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    const auto a = f.sel(), b = f.aggro();
    f.store.fail_mark = target::kAggro;
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.sel() == a && f.aggro() == b && f.notes.empty() && f.internal(false) == 0 && f.forgot.size() == 1 &&
              f.forgot[0].status != KILN_WORLD_WRITE_DONE && f.forgot[0].slots == 0,
          "test_forget_failed_or_stale_has_no_effect: a failed pair records and tells nothing");
    Fixture world;
    world.slot(0, 200);
    world.forget({sheltered(200, {{1, 501}})});
    world.ops.world_changing(world.ops.user);
    world.flush();
    check(world.slot_entity(0) == 200 && world.notes.empty() && world.internal(false) == 0,
          "test_forget_failed_or_stale_has_no_effect: a forget of the old world never runs in the next");
    Fixture receipt;
    receipt.slot(0, 200);
    receipt.forget({sheltered(200, {{1, 501}})});
    receipt.apply();  // committed in the old world; the receipt waits for Pre
    receipt.ops.world_changing(receipt.ops.user);
    receipt.deliver();
    check(receipt.forgot.empty() && receipt.notes.empty() && receipt.internal(false) == 0,
          "test_forget_failed_or_stale_has_no_effect: no old-world forget callback after a world change before receipt");
    Fixture refused;
    refused.state_b = KILN_WORLD_WRITES_PENDING;
    refused.forget({sheltered(200, {{1, 501}})});
    check(refused.last == KILN_ERR_UNAVAILABLE && refused.queue.outstanding() == 0,
          "test_forget_failed_or_stale_has_no_effect: without both components READY it is refused, no raw fallback");
}
// ai.target step 4: kiln.creatures' PreferTarget through the binder (kiln.internal.world.aitarget)
void test_prefer_selects_and_arms() {
    for (bool now : {false, true}) {
        Fixture f;
        f.immediate = now;
        const auto counter = f.counter();
        f.prefer(601, 200);
        if (!now)
            check(f.selected() == 100 && f.timer() == 17 && f.notes.empty(),
                  "test_prefer_selects_and_arms: submission writes and tells nothing");
        f.flush();
        check(f.last == KILN_OK && f.selected() == 200 && f.counter() == static_cast<uint16_t>(counter + 1) &&
                  f.timer() == INT64_MAX,
              "test_prefer_selects_and_arms: the game's transition and the switch timer at never");
        check(f.notes.size() == 1 && f.notes[0].owner == 601 && f.notes[0].before == 100 && f.notes[0].after == 200 &&
                  f.notes[0].source == "CreatureRef.PreferTarget",
              "test_prefer_selects_and_arms: the applied change is told under the stored calling owner");
        const auto j = nlohmann::json::parse(f.journal());
        check(f.internal() == 1 && newest(j).value("via", "") == "prefer" && newest(j).value("owner", 0) == 601 &&
                  j.at("preferences").size() == 1 && j.at("preferences")[0].at("target") == 200,
              "test_prefer_selects_and_arms: the owner's record and claim are under ai.target");
        const auto works = f.prefer_works;
        f.prefer(601, 200);
        f.flush();
        check(f.prefer_works == works && f.notes.size() == 1,
              "test_prefer_selects_and_arms: a reassertion with nothing to change has no work and tells nothing");
        at::select(L(), f.sel().data(), f.sel().size(), 300);  // the game picked another one
        f.prefer(601, 200);
        f.flush();
        check(f.selected() == 200 && f.notes.size() == 2,
              "test_prefer_selects_and_arms: a reassertion after a game change selects again and tells it");
    }
}
void test_prefer_release_keeps_selection() {
    Fixture f;
    f.prefer(601, 200);
    f.flush();
    const auto selection = f.sel();
    const auto notes = f.notes.size();
    f.unprefer(601);
    check(f.backend->prefers(11) == 0 && f.selected() == 200,
          "test_prefer_release_keeps_selection: the claim goes at once, nothing is written then");
    f.flush();
    check(f.sel() == selection && f.timer() == 0 && f.notes.size() == notes,
          "test_prefer_release_keeps_selection: the timer is let go, the selection stays, nothing is told");
    const auto j = nlohmann::json::parse(f.journal());
    check(f.internal() == 0 && newest(j).value("terminal", "") == "released" && j.at("preferences").empty(),
          "test_prefer_release_keeps_selection: the owner's record closes released");
    const auto reads = f.store.reads;
    f.unprefer(601);
    f.unprefer(602);
    check(f.queue.outstanding() == 0 && f.store.reads == reads,
          "test_prefer_release_keeps_selection: an unknown or ended claim releases nothing");
}
void test_prefer_two_owners_share_the_timer() {
    Fixture f;
    f.prefer(601, 200);
    f.flush();
    f.prefer(602, 300);  // kiln.creatures replaces the preference: the new claim first, then the old one's release
    f.flush();
    f.unprefer(601);
    f.flush();
    check(f.selected() == 300 && f.timer() == INT64_MAX && f.backend->prefers(11) == 1,
          "test_prefer_two_owners_share_the_timer: one owner's release cannot disarm the other's claim");
    f.unprefer(602);
    f.flush();
    check(f.selected() == 300 && f.timer() == 0, "test_prefer_two_owners_share_the_timer: the last claim lets it go");
}
void test_prefer_and_gate_pins() {
    Fixture ordered;
    ordered.prefer(601, 300);  // an internal-cell pair is inflight, not applied yet
    ordered.immediate = true;
    ordered.call(KILN_GATE_EFFECT_APPLY, 200, {hold(1, "a", 200)});
    check(ordered.selected() == 100 && ordered.waiting.size() == 1,
          "test_prefer_and_gate_pins: a Gate cell cannot apply ahead of an inflight internal cell of the same creature");
    ordered.flush();
    Fixture f;
    auto a = hold(1, "a", 200);
    f.call(KILN_GATE_EFFECT_APPLY, 200, {a});
    f.flush();
    f.prefer(601, 300);
    f.flush();
    check(f.selected() == 200 && f.timer() == INT64_MAX,
          "test_prefer_and_gate_pins: a Gate pin composes the selection; the preference only holds the timer");
    f.unprefer(601);
    f.flush();
    check(f.timer() == INT64_MAX && f.selected() == 200,
          "test_prefer_and_gate_pins: a preference's release leaves the pin's timer armed");
    f.prefer(601, 300);
    f.flush();
    f.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "a", 1);
    f.flush();
    check(f.timer() == INT64_MAX, "test_prefer_and_gate_pins: the pin's last release cannot disarm a preference's claim");
    f.prefer(601, 300);
    f.flush();
    check(f.selected() == 300, "test_prefer_and_gate_pins: without a pin the preference selects again");
    f.unprefer(601);
    f.flush();
    check(f.timer() == 0, "test_prefer_and_gate_pins: and its release, the last claim, lets the timer go");
}
void test_prefer_ordering_and_staleness() {
    Fixture before;
    before.prefer(601, 200);
    before.unprefer(601);  // released before its work ran
    before.flush();
    check(before.selected() == 100 && before.timer() == 17 && before.notes.empty() && before.internal(false) == 0,
          "test_prefer_ordering_and_staleness: a work whose claim ended never applies");
    Fixture after;
    after.prefer(601, 200);
    after.apply();  // it ran; its receipt comes in the next Pre
    after.unprefer(601);
    after.deliver();
    after.flush();
    check(after.selected() == 200 && after.timer() == 0,
          "test_prefer_ordering_and_staleness: a release between application and receipt still lets the timer go");
    Fixture dest;
    dest.prefer(601, 200);
    dest.store.lives[200] = 2;  // the target died and its id names another entity now
    dest.flush();
    check(dest.selected() == 100 && dest.timer() == 17 && dest.notes.empty(),
          "test_prefer_ordering_and_staleness: a reused destination id is never selected");
    Fixture drift;
    drift.prefer(601, 200);
    drift.flush();
    put<int64_t>(drift.aggro(), L().switch_timer, 44);  // someone else set the timer
    drift.unprefer(601);
    drift.flush();
    const auto j = nlohmann::json::parse(drift.journal());
    check(drift.timer() == 44 && drift.selected() == 200 && newest(j).value("terminal", "") == "drifted",
          "test_prefer_ordering_and_staleness: a timer that is not the preference's any more is left as it is");
    Fixture world;
    world.prefer(601, 200);
    world.ops.world_changing(world.ops.user);
    world.flush();
    check(world.selected() == 100 && world.timer() == 17 && world.backend->prefers(11) == 0 && world.notes.empty(),
          "test_prefer_ordering_and_staleness: a new world drops the old world's claims and works");
    Fixture refused;
    refused.state_a = KILN_WORLD_WRITES_PENDING;
    refused.prefer(601, 200);
    check(refused.last == KILN_ERR_UNAVAILABLE && refused.queue.outstanding() == 0 && refused.backend->prefers(11) == 0,
          "test_prefer_ordering_and_staleness: without both components READY it is refused, no raw fallback");
}
// ---- the build's layout (game update 27054986) ----
bool has(const char *s, const std::string &part) { return std::string(s).find(part) != std::string::npos; }
bool has(const std::string &s, const std::string &part) { return s.find(part) != std::string::npos; }
std::string hex(size_t n) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%zx", n);
    return buf;
}
// Without a layout of this build (no kiln.types, a field gone or not what the codec writes) the binder refuses every
// operation with the reason, writes nothing, and its ready says so (what PreferTarget, the shelter's aggro row and the
// Gate field's mapping report).
void test_capability_hold() {
    Fixture f;
    std::string why;
    f.held = true;
    check(!f.backend->available(&why) && why.find("ai.target is held") != std::string::npos,
          "test_capability_hold: ready refuses a held ai.target capability with its reason");
    f.prefer(1, 200);
    check(f.last == KILN_ERR_UNAVAILABLE && !f.prefer_works && !f.backend->prefers(11),
          "test_capability_hold: PreferTarget cannot create a claim while held");
    f.forget({sheltered(200, {{1, 501}})});
    check(f.last == KILN_ERR_UNAVAILABLE,
          "test_capability_hold: shelter forget refuses while held");
    f.held = false;
    f.prefer(1, 200);
    const auto before_a = f.sel(), before_b = f.aggro();
    f.held = true;  // a record hold applied after preparation must stop the queued work too
    f.flush();
    check(f.sel() == before_a && f.aggro() == before_b &&
              !f.results.empty() && f.results.back().outcome == KILN_GATE_REFUSED,
          "test_capability_hold: held after preparation, not a byte commits");
    f.held = false;
    check(f.backend->available(&why), "test_capability_hold: ready again once the hold is lifted");
}

void test_layout_unknown_refuses() {
    const at::Layout unknown{};
    Fixture f(&unknown, "DynamicAggro.nextAllowedTargetChangeTime is not reflected on this build");
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    const auto a = f.sel(), b = f.aggro();
    const unsigned marks = f.store.marks;
    std::string why;
    check(!f.backend->available(&why) &&
              has(why, "gate:unmapped: ai.target: no layout for this build: ") &&
              has(why, "nextAllowedTargetChangeTime is not reflected") && f.backend->layout_why() == why,
          "test_layout_unknown_refuses: ready refuses with the reason (" + why + ")");
    f.forget({sheltered(200, {{1, 501}})});
    check(f.last == KILN_ERR_UNAVAILABLE && f.queue.outstanding() == 0 && f.waiting.empty(),
          "test_layout_unknown_refuses: a shelter forget is refused, nothing queued");
    f.prefer(7, 300);
    check(f.last == KILN_ERR_UNAVAILABLE && f.prefer_works == 0 && f.backend->prefers(11) == 0,
          "test_layout_unknown_refuses: PreferTarget is refused and holds no claim");
    f.call(KILN_GATE_EFFECT_APPLY, 300);
    check(f.results.size() == 1 && f.results[0].outcome == KILN_GATE_REFUSED &&
              std::string(f.results[0].reason) ==
                  "gate:unmapped: ai.target: no layout for this build: DynamicAggro.nextAllowedTargetChangeTime is not reflected on "
                  "this build",
          "test_layout_unknown_refuses: a Gate write is refused with the reason");
    KilnContentValue v{};
    const auto k = Fixture::key();
    check(f.ops.read(f.ops.user, &k, &v) == KILN_ERR_UNAVAILABLE, "test_layout_unknown_refuses: the field reads unavailable");
    f.flush();
    check(f.sel() == a && f.aggro() == b && f.store.marks == marks && f.notes.empty() && f.forgot.empty() &&
              f.internal(false) == 0,
          "test_layout_unknown_refuses: not a byte written, nothing told");
    at::Layout broken = L();
    broken.switch_timer = 0x10;  // inside the slots
    Fixture g(&broken);
    check(!g.backend->available(&why) && has(why, "overlap") && g.backend->layout() == at::Layout{},
          "test_layout_unknown_refuses: a layout that breaks the codec's relations is not kept, with its fault (" + why + ")");
    Fixture ok;
    check(ok.backend->available(&why) && ok.backend->layout() == L() && ok.backend->layout_why().empty(),
          "test_layout_unknown_refuses: the build's own layout is ready");
}
// kiln.world's verified reads open a live creature whose game generation is 0 (an id's first, as server 26430253's
// records give a fresh creature): production's lifetime (Host::opened) is alive, so a shelter forget and PreferTarget
// apply; a Gate key names it with generation 1, as the frame binder does.
void test_live_generation_zero() {
    Fixture f;
    f.backend.reset();
    target::Host h;  // over f's store and queue; its lifetime as production's: Host::opened over the game's generation
    h.user = &f;
    h.component = [](void *u, uint32_t, uint32_t hash, uint32_t *n) -> const uint8_t * {
        auto &x = *static_cast<Fixture *>(u);
        auto i = x.store.blocks.find(hash);
        *n = i == x.store.blocks.end() ? 0 : static_cast<uint32_t>(i->second.size());
        return i == x.store.blocks.end() ? nullptr : i->second.data();
    };
    h.lifetime = [](void *u, uint32_t e) {
        auto &x = *static_cast<Fixture *>(u);
        if (!x.store.lives.count(e))
            return target::Lifetime{};  // the open failed: unknown, as production
        KilnObjectRef ref{};
        ref.generation = x.store.lives.at(e) - 1, ref.session = 77;  // store 1 = raw game generation 0
        return target::Host::opened(ref, 0);
    };
    h.declaration = [](void *, std::string *why) {
        why->clear();
        return KilnResult{KILN_OK};
    };
    h.state = [](void *, uint32_t) { return uint32_t{KILN_WORLD_WRITES_READY}; };
    h.submit = [](void *u, uint32_t e, uint32_t ca, uint32_t cb, kw::WritePairChangeFn change, KilnWorldWriteFn done,
                  void *ctx, uint64_t *ticket) {
        auto &x = *static_cast<Fixture *>(u);
        auto job = kw::write_pair_job(91, e, ca, cb, change, done, ctx);
        job.epoch = 1;  // exercise the binder's lifetime guard independently of the queue's generation guard
        return x.queue.submit(std::move(job), x.step, ticket);
    };
    h.mod_of = [](void *, KilnOwner owner) { return "mod" + std::to_string(owner); };
    f.backend = std::make_unique<target::Backend>(h, L());
    f.ops = f.backend->ops();
    f.store.lives[11] = f.store.lives[200] = f.store.lives[300] = 1;  // "opened" (the fixture's store: generation 1)
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.last == KILN_OK && f.slot_entity(0) == 0 && f.selected() == 0,
          "test_live_generation_zero: a creature of game generation 0 forgets its sheltered player (not NOT_FOUND)");
    f.prefer(7, 300);
    f.flush();
    check(f.last == KILN_OK && f.selected() == 300 && f.timer() == std::numeric_limits<int64_t>::max(),
          "test_live_generation_zero: PreferTarget applies to a creature of game generation 0");
    KilnObjectRef ref{};
    ref.generation = 0, ref.session = 5;
    const auto life = target::Host::opened(ref, 9);
    ref.generation = 1;
    check(life.known && life.generation == 1 && life.session == 5 && life.serial == 9 &&
              target::Host::opened(ref, 9).generation == 2,
          "test_live_generation_zero: raw generations 0 and 1 have distinct nonzero frame generations");
    ref.generation = UINT32_MAX;
    check(target::Host::opened(ref, 9).generation == 0,
          "test_live_generation_zero: an unrepresentable frame generation fails closed, never wraps to an old key");
    f.prefer(7, 200);
    const auto before_a = f.sel(), before_b = f.aggro();
    f.store.lives[11] = 2;  // source id reused: raw game generation 0 -> 1
    f.flush();
    check(f.sel() == before_a && f.aggro() == before_b && f.results.back().outcome == KILN_GATE_DROPPED,
          "test_live_generation_zero: queued PreferTarget cannot write a source reused from raw generation 0 to 1");
    const auto old_key = Fixture::key();
    KilnContentValue v{};
    check(f.ops.read(f.ops.user, &old_key, &v) == KILN_ERR_NOT_FOUND,
          "test_live_generation_zero: the old numeric frame key cannot read the reused creature");
    f.prefer(8, 200);
    f.store.lives[200] = 2;  // destination id reused before application
    f.flush();
    check(f.sel() == before_a && f.aggro() == before_b && f.results.back().outcome == KILN_GATE_DROPPED,
          "test_live_generation_zero: queued PreferTarget cannot select a destination reused from raw generation 0 to 1");
}
// The game's components must be the reflected sizes: a binder given the other build's layout refuses at application
// (never a write by another build's offsets) and says why.
void test_other_build_sizes_refused() {
    const at::Layout &other = g_layout == &aibuilds::kOld ? aibuilds::kNew : aibuilds::kOld;
    Fixture f(&other);
    at::select(L(), f.sel().data(), f.sel().size(), 200);
    f.slot(0, 200);
    const auto a = f.sel(), b = f.aggro();
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.last == KILN_OK && f.sel() == a && f.aggro() == b && f.notes.empty() && f.internal(false) == 0 &&
              f.forgot.size() == 1 && f.forgot[0].status != KILN_WORLD_WRITE_DONE && f.forgot[0].slots == 0,
          "test_other_build_sizes_refused: a forget over the other build's DynamicAggro size changes nothing");
    f.call(KILN_GATE_EFFECT_APPLY, 300);
    f.flush();
    check(!f.results.empty() && f.results.back().outcome == KILN_GATE_REFUSED &&
              has(f.results.back().reason, "component sizes do not match this build's reflected layout") && f.sel() == a &&
              f.aggro() == b,
          std::string("test_other_build_sizes_refused: a Gate write is refused (") + f.results.back().reason + ")");
}
// The bytes at the build's own offsets, written out (not derived from the layout under test): the slot the game resets,
// its path query's next check, the dropped selection and the switch timer.
void test_build_offsets_literal() {
    const bool fresh = g_layout == &aibuilds::kNew;
    const size_t aggro_size = fresh ? 0xaf0 : 0xb20, stride = fresh ? 0x1a8 : 0x1b0, queries = fresh ? 0x9f0 : 0xa20,
                 timer = fresh ? 0xae0 : 0xb10, allow = fresh ? 0xae8 : 0xb18;
    Fixture f;
    check(f.aggro().size() == aggro_size && f.sel().size() == 0x888, "test_build_offsets_literal: the component sizes");
    for (size_t i = 0; i < f.aggro().size(); ++i)
        f.aggro()[i] = static_cast<uint8_t>(0x40 + i % 0x31);
    put<uint32_t>(f.aggro(), 2 * stride + 0x34, 200);  // slot 2 names the sheltered player
    put<int64_t>(f.aggro(), timer, 17);
    put<uint32_t>(f.sel(), 0x64, 200);
    put<uint16_t>(f.sel(), 0x80, 41);
    f.sel()[0x82] = 9;
    auto expected = f.aggro();
    std::fill(expected.begin() + 2 * stride, expected.begin() + 3 * stride, 0);
    std::fill(expected.begin() + queries + 2 * 0x28 + 8, expected.begin() + queries + 2 * 0x28 + 16, 0);
    std::fill(expected.begin() + timer, expected.begin() + timer + 8, 0);  // the next change allowed now
    auto expected_sel = f.sel();
    put<uint32_t>(expected_sel, 0x64, 0);
    put<uint16_t>(expected_sel, 0x80, 42);
    expected_sel[0x82] = 0;
    f.forget({sheltered(200, {{1, 501}})});
    f.flush();
    check(f.aggro() == expected && f.sel() == expected_sel && f.aggro()[allow] == expected[allow] && f.forgot.size() == 1 &&
              f.forgot[0].slots == 1 && f.forgot[0].dropped == 200,
          "test_build_offsets_literal: a forget resets slot 2 (" + hex(stride) + " bytes) and its next check at +" +
              hex(queries + 2 * 0x28 + 8) + ", drops the selection and lets the timer at +" + hex(timer) + " go; nothing else");
    Fixture p;
    p.prefer(7, 300);
    p.flush();
    check(get<int64_t>(p.aggro(), timer) == std::numeric_limits<int64_t>::max() && get<uint32_t>(p.sel(), 0x64) == 300,
          "test_build_offsets_literal: PreferTarget selects at +0x64 and arms the timer at +" + hex(timer));
}

void suite() {
    test_target_once_select_and_none();
    test_target_pin_already_selected();
    test_target_timer_only_release();
    test_target_two_owners();
    test_target_effect_revert_keep_and_drift();
    test_target_slot_only_effect_record();
    test_target_failed_pair_has_no_effect_record();
    test_target_lifetime_and_revision();
    test_forget_slots_and_unheld_selection();
    test_forget_held_target_kept();
    test_forget_unrelated_current_target();
    test_forget_overlapping_owners_share_one_effect();
    test_forget_release_is_not_target_none();
    test_forget_claims_released_before_it_runs();
    test_forget_reevaluates_current_bytes();
    test_forget_failed_or_stale_has_no_effect();
    test_prefer_selects_and_arms();
    test_prefer_release_keeps_selection();
    test_prefer_two_owners_share_the_timer();
    test_prefer_and_gate_pins();
    test_prefer_ordering_and_staleness();
    test_capability_hold();
    test_layout_unknown_refuses();
    test_live_generation_zero();
    test_other_build_sizes_refused();
    test_build_offsets_literal();
}
}  // namespace

int main() {
    for (const auto &[layout, build] : {std::pair{&aibuilds::kOld, "26430253"}, std::pair{&aibuilds::kNew, "27054986"}}) {
        g_layout = layout, g_build = build;
        suite();
    }
    // the layouts the suite ran on are what the binder reads from each build's reflection
    for (auto [make, layout, build] : {std::tuple{&aibuilds::old_build, &aibuilds::kOld, "26430253"},
                                       std::tuple{&aibuilds::new_build, &aibuilds::kNew, "27054986"}}) {
        auto b = make();
        at::Layout read;
        std::string why;
        g_build = build;
        check(at::read_layout(aibuilds::serve(b), &read, &why) && read == *layout,
              "the suite's layout is the one read from this build's reflection");
    }
    std::printf("gate_ai_target_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
