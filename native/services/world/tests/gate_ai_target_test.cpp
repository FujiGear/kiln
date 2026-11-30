// SPDX-License-Identifier: MIT
// Owned backend over the real byte codec, WriteQueue and coordinated pair executor. No game/Wine dependency.
#include "../gate_ai_target.h"
#include <array>
#include <deque>
#include <cstdio>
#include <limits>
#include <nlohmann/json.hpp>

namespace {
namespace at = kw::aitarget;
namespace target = kw::gatetarget;
int passed = 0, failed = 0;
void check(bool ok, const char *text) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", text);
    ok ? ++passed : ++failed;
}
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
    bool immediate = false;
    uint32_t state_a = KILN_WORLD_WRITES_READY, state_b = KILN_WORLD_WRITES_READY;
    KilnResult declaration = KILN_OK;
    std::unique_ptr<target::Backend> backend;
    kw::gateframe::FrameFieldOps ops{};
    struct Waiting {
        void *work;
    };
    std::deque<Waiting> waiting;
    std::vector<KilnGateResult> results;
    uint64_t step = 0;
    Fixture() {
        store.blocks[target::kSelected] = std::vector<uint8_t>(at::kSelectedTargetsSize);
        store.blocks[target::kAggro] = std::vector<uint8_t>(at::kDynamicAggroSize);
        put<uint32_t>(sel(), at::kTargetInfoEntityIdOffset, 100);
        put<int64_t>(aggro(), at::kSwitchTimerOffset, 17);
        for (uint32_t e : {11, 100, 200, 300})
            store.lives[e] = 1;
        a.name = "SelectedTargets", a.hash = target::kSelected, a.state = state_a;
        b.name = "DynamicAggro", b.hash = target::kAggro, b.state = state_b;
        target::Host h;
        h.user = this;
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
        backend = std::make_unique<target::Backend>(h);
        ops = backend->ops();
    }
    std::vector<uint8_t> &sel() { return store.blocks.at(target::kSelected); }
    std::vector<uint8_t> &aggro() { return store.blocks.at(target::kAggro); }
    uint32_t selected() { return at::selected(sel().data(), sel().size()); }
    int64_t timer() { return at::switch_timer(aggro().data(), aggro().size()); }
    uint16_t counter() { return get<uint16_t>(sel(), at::kTargetInfoChangeCounterOffset); }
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
        put<uint16_t>(f.sel(), at::kTargetInfoChangeCounterOffset, 65535);
        f.sel()[at::kTargetInfoFlagsOffset] = 7;
        auto expected = f.sel();
        auto untouched = f.aggro();
        at::select(expected.data(), expected.size(), 200);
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
        at::select(expected.data(), expected.size(), 0);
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
    at::select(f.sel().data(), f.sel().size(), 300);
    const auto count = f.counter();
    f.call(KILN_GATE_EFFECT_APPLY, 100, {a}, 0);
    f.flush();
    check(f.selected() == 100 && f.counter() == static_cast<uint16_t>(count + 1),
          "test_target_pin_already_selected: application reasserts after game changes since the Gate read");
    for (int i = 0; i < 16; ++i) {
        at::select(f.sel().data(), f.sel().size(), 300);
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
    put<int64_t>(drift.aggro(), at::kSwitchTimerOffset, 44);
    auto agg = drift.aggro();
    auto sel = drift.sel();
    drift.call(KILN_GATE_EFFECT_END_HOLD, 100, {}, KILN_GATE_EFFECT_F_WRITE_SCALAR, "a", 1);
    drift.flush();
    check(drift.aggro() == agg && drift.sel() == sel && drift.results.back().outcome == KILN_GATE_REFUSED,
          "test_target_effect_revert_keep_and_drift: owned timer drift refuses cleanup without half restoration");
    Fixture dependency;
    dependency.call(KILN_GATE_EFFECT_APPLY, 200);
    dependency.flush();
    put<uint16_t>(dependency.sel(), at::kTargetInfoChangeCounterOffset, 9);
    before = dependency.sel();
    dependency.call(KILN_GATE_EFFECT_END_ONCE, 100);
    dependency.flush();
    check(dependency.sel() == before && std::string(dependency.results.back().reason).find("gate:drifted") == 0,
          "test_target_effect_revert_keep_and_drift: selection dependency drift is preserved");
}
void test_target_slot_only_effect_record() {
    Fixture f;
    const int slot = 2;
    const size_t base = at::kTargetsOffset + slot * at::kTargetStride;
    std::fill(f.aggro().begin() + base, f.aggro().begin() + base + at::kTargetStride, 0x35);
    put<uint32_t>(f.aggro(), base + at::kTargetEntityIdOffset, 200);
    put<int64_t>(f.aggro(), at::kPathQueriesOffset + slot * at::kPathQueryStride + at::kPathNextCheckTimeOffset, 123);
    auto before = f.aggro();
    const auto selection = f.sel();
    auto forget = [](uint8_t *, uint32_t, uint8_t *b, uint32_t n, void *) { at::forget_slot(b, n, 2); };
    f.call(KILN_GATE_EFFECT_APPLY, 100, {}, 0, "slot", 0, KILN_GATE_REMOVAL_REVERT, forget);
    f.flush();
    check(f.sel() == selection && at::slot_of(f.aggro().data(), f.aggro().size(), 200) == -1 && f.records() > 0,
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
    const size_t offset = at::kTargetsOffset + 2 * at::kTargetStride + 0x10;
    layered.aggro()[offset] = 0x11;
    auto layer_a = [](uint8_t *, uint32_t, uint8_t *b, uint32_t, void *) {
        b[at::kTargetsOffset + 2 * at::kTargetStride + 0x10] = 0x22;
    };
    auto layer_b = [](uint8_t *, uint32_t, uint8_t *b, uint32_t, void *) {
        b[at::kTargetsOffset + 2 * at::kTargetStride + 0x10] = 0x33;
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
    at::select(pinned.sel().data(), pinned.sel().size(), 100);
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
} // namespace
int main() {
    test_target_once_select_and_none();
    test_target_pin_already_selected();
    test_target_timer_only_release();
    test_target_two_owners();
    test_target_effect_revert_keep_and_drift();
    test_target_slot_only_effect_record();
    test_target_failed_pair_has_no_effect_record();
    test_target_lifetime_and_revision();
    std::printf("gate_ai_target_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
