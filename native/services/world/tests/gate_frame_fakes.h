// SPDX-License-Identifier: MIT
// Fakes of the Gate's per-frame binder tests (gate_frame_test.cpp, gate_frame_perf_test.cpp): a fake kiln.world (entities
// with a CurrentTransform, a tracked-write queue that runs in "the step" after "the game's programs", writes inside the
// write program, teleport) and a fixture over the real Gate core and actions store.
#pragma once
#include <map>

#include "../../../core/tests/gate_test_support.h"
#include "../../../core/src/services/gate_actions_store.h"
#include "../gate_frame.h"

using namespace gt;
using kiln::gate::Gate;
namespace GF = kw::gateframe;

namespace gfx {

struct FakeWorld {
    struct Ent {
        uint32_t gen = 1;
        uint64_t stamp = 0;  // the Kiln identity stamp it carries (Kiln.Api's EntityRef.Serial; 0: none)
        uint8_t t[GF::kTransformSize] = {};
    };
    int stamp_calls = 0;
    std::map<uint32_t, Ent> ents;
    struct Job {
        uint32_t entity;
        KilnWorldChangeFn change;
        KilnWorldWriteFn done;
        void* ctx;
    };
    std::vector<Job> queued;         // submitted, run in the next step
    std::vector<std::pair<Job, KilnWorldWriteResult>> results;  // delivered in the next Pre
    std::vector<std::vector<uint8_t>> keep;  // before/after bytes of delivered results
    bool writable = true;
    std::string slots = "[]";
    struct Tp {
        KilnTeleportRequest r;
    };
    std::vector<Tp> teleports;
    uint32_t game_scale_x_every_step = 0;  // the game's own program sets scale.x of this entity to 1 each step
    // kiln.world's tracked-write bounds (write_queue.h), 0: unbounded. max_open: requests not yet delivered (more are
    // refused KILN_ERR_BUFFER_TOO_SMALL, kWriteMaxPending); per_step: requests one update runs (kWritePerUpdate); a request
    // without an entity generation submitted while per_step or more wait is answered DROPPED at once (write_queue.h submit).
    // Two queues, as writes.cpp keeps them: the old paths' (old_queued) and the Gate's frame writes' (queued); an update
    // runs the old ones first and the Gate's with what is left of per_step (write_queue.h take_update)
    size_t max_open = 0, per_step = 0, open = 0, old_open = 0;
    std::vector<Job> old_queued;
    // an old mod's World.Write of a whole CurrentTransform, without a generation (another mod's request in the same queue)
    std::vector<std::pair<uint64_t, uint32_t>> old_results;  // (ticket, status) delivered to the old path
    uint64_t old_ticket = 0;
    uint64_t old_submit(uint32_t e, double scale_x) {
        if (max_open && old_open >= max_open) return 0;
        ++old_open;
        const uint64_t t = ++old_ticket;
        auto* ctx = new std::pair<FakeWorld*, std::pair<uint64_t, double>>{this, {t, scale_x}};
        Job j{e,
              [](KilnEntity, void* data, uint32_t size, void* u) {
                  auto* c = static_cast<std::pair<FakeWorld*, std::pair<uint64_t, double>>*>(u);
                  return GF::field_set(static_cast<uint8_t*>(data), size, GF::kScaleX, c->second.second);
              },
              [](const KilnWorldWriteResult* r, void* u) {
                  auto* c = static_cast<std::pair<FakeWorld*, std::pair<uint64_t, double>>*>(u);
                  c->first->old_results.push_back({c->second.first, r->status});
                  delete c;
              },
              ctx};
        if (per_step && old_queued.size() >= per_step) {  // behind a full update's share without a generation: DROPPED at once
            KilnWorldWriteResult r{};
            r.size = sizeof r;
            r.status = KILN_WORLD_WRITE_DROPPED;
            old_results_due.push_back({j, r});
            return t;
        }
        old_queued.push_back(j);
        return t;
    }
    std::vector<std::pair<Job, KilnWorldWriteResult>> old_results_due;  // the old queue's answers, delivered in the next Pre
    uint32_t now_writes = 0;               // hold writes made inside the write program
    const uint8_t* constant = nullptr;     // perf: every component lookup answers this

    // a world that stops: what still waits is answered DROPPED (as kiln.world's drop_waiting). The fixture calls it while
    // the binder still lives (its answers go to the binder); the destructor finds nothing left
    void stop() {
        pre();
        std::vector<Job> left;
        left.swap(queued);
        left.insert(left.end(), old_queued.begin(), old_queued.end());
        old_queued.clear();
        for (Job& j : left) {
            KilnWorldWriteResult r{};
            r.size = sizeof r;
            r.status = KILN_WORLD_WRITE_DROPPED;
            j.done(&r, j.ctx);
        }
    }
    ~FakeWorld() { stop(); }
    void spawn(uint32_t e, double scale = 1.0, uint32_t gen = 1) {
        Ent x;
        x.gen = gen;
        GF::field_set(x.t, sizeof x.t, GF::kScaleX, scale);
        GF::field_set(x.t, sizeof x.t, GF::kScaleY, scale);
        GF::field_set(x.t, sizeof x.t, GF::kScaleZ, scale);
        GF::field_set(x.t, sizeof x.t, GF::kPosX, 100.5);
        ents[e] = x;
    }
    double get(uint32_t e, uint32_t f) {
        double v = -1;
        GF::field_get(ents[e].t, GF::kTransformSize, f, &v);
        return v;
    }
    bool in_writes = false;
    GF::Binder* binder = nullptr;  // its after-programs hold point, inside the write program
    uint64_t step_no = 0;
    // the step: the game's programs, then kiln.world's write program (the queued tracked writes, then the holds)
    void step() {
        if (game_scale_x_every_step && ents.count(game_scale_x_every_step))
            GF::field_set(ents[game_scale_x_every_step].t, GF::kTransformSize, GF::kScaleX, 1.0);
        // the old paths' requests first, then the Gate's with what is left of the update's share
        auto take = [](std::vector<Job>& q, size_t max) {
            std::vector<Job> out;
            const size_t n = std::min(max, q.size());
            out.assign(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(n));
            q.erase(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(n));
            return out;
        };
        const size_t share = per_step ? per_step : SIZE_MAX;
        std::vector<Job> old_jobs = take(old_queued, share);
        for (Job& j : old_jobs) {
            KilnWorldWriteResult r{};
            r.size = sizeof r;
            r.entity = j.entity;
            auto it = ents.find(j.entity);
            if (it == ents.end()) {
                r.status = KILN_WORLD_WRITE_NO_COMPONENT;
            } else {
                uint8_t copy[GF::kTransformSize];
                std::memcpy(copy, it->second.t, sizeof copy);
                const bool ok = j.change(j.entity, copy, sizeof copy, j.ctx);
                if (ok) std::memcpy(it->second.t, copy, sizeof copy);
                r.status = ok ? KILN_WORLD_WRITE_DONE : KILN_WORLD_WRITE_REFUSED;
            }
            old_results_due.push_back({j, r});
        }
        std::vector<Job> jobs = take(queued, share - std::min(share, old_jobs.size()));
        for (Job& j : jobs) {
            KilnWorldWriteResult r{};
            r.size = sizeof r;
            r.entity = j.entity;
            r.component = GF::kCurrentTransform;
            auto it = ents.find(j.entity);
            if (it == ents.end()) {
                r.status = KILN_WORLD_WRITE_NO_COMPONENT;
                results.push_back({j, r});
                continue;
            }
            std::vector<uint8_t> before(it->second.t, it->second.t + GF::kTransformSize), copy = before;
            const bool ok = j.change(j.entity, copy.data(), GF::kTransformSize, j.ctx);
            if (ok) std::memcpy(it->second.t, copy.data(), GF::kTransformSize);
            r.status = ok ? KILN_WORLD_WRITE_DONE : KILN_WORLD_WRITE_REFUSED;
            keep.push_back(before);
            keep.emplace_back(it->second.t, it->second.t + GF::kTransformSize);
            r.length = GF::kTransformSize;
            results.push_back({j, r});
        }
        in_writes = true;
        if (binder) binder->after_programs(++step_no);
        in_writes = false;
    }
    // Pre: deliver the results (kiln.world's writes_pre)
    void pre() {
        auto rs = std::move(results);
        results.clear();
        size_t k = keep.size();
        // pair each result with its bytes (in order)
        std::vector<std::vector<uint8_t>> bytes = std::move(keep);
        keep.clear();
        size_t at = 0;
        (void)k;
        auto old_rs = std::move(old_results_due);
        old_results_due.clear();
        for (auto& [j, r] : old_rs) {
            if (old_open) --old_open;
            j.done(&r, j.ctx);
        }
        for (auto& [j, r] : rs) {
            if (open) --open;
            if (r.status != KILN_WORLD_WRITE_NO_COMPONENT && r.status != KILN_WORLD_WRITE_DROPPED && at + 1 < bytes.size() + 1) {
                r.before = bytes[at].data();
                r.after = bytes[at + 1].data();
                at += 2;
            }
            j.done(&r, j.ctx);
        }
    }
    GF::FrameWorld api() {
        GF::FrameWorld w;
        w.user = this;
        w.transform = [](void* u, uint32_t e, uint32_t* size) -> const uint8_t* {
            auto* f = static_cast<FakeWorld*>(u);
            auto it = f->ents.find(e);
            if (it == f->ents.end()) return nullptr;
            *size = GF::kTransformSize;
            return it->second.t;
        };
        w.generation = [](void* u, uint32_t e) -> uint32_t {
            auto* f = static_cast<FakeWorld*>(u);
            auto it = f->ents.find(e);
            return it == f->ents.end() ? 0 : it->second.gen;
        };
        w.exists = [](void* u, uint32_t e) { return static_cast<FakeWorld*>(u)->ents.count(e) != 0; };
        w.stamp = [](void* u, uint32_t e, uint32_t place, uint64_t* out) {
            auto* f = static_cast<FakeWorld*>(u);
            ++f->stamp_calls;
            auto it = f->ents.find(e);
            if (it == f->ents.end() || !it->second.stamp || static_cast<uint32_t>(it->second.stamp >> 60) != place) return false;
            *out = it->second.stamp;
            return true;
        };
        w.generation_known = [](void*) { return true; };
        w.writable = [](void* u, std::string* why) {
            if (static_cast<FakeWorld*>(u)->writable) return true;
            *why = "no loaded mod lists CurrentTransform in its kiln.mod.json \"writes\"";
            return false;
        };
        w.submit = [](void* u, uint32_t e, KilnWorldChangeFn c, KilnWorldWriteFn d, void* ctx) -> KilnResult {
            auto* f = static_cast<FakeWorld*>(u);
            if (f->max_open && f->open >= f->max_open) return KILN_ERR_BUFFER_TOO_SMALL;  // kWriteMaxPending
            ++f->open;
            f->queued.push_back({e, c, d, ctx});
            return KILN_OK;
        };
        w.write_now = [](void* u, uint32_t e, KilnWorldChangeFn c, void* ctx, uint32_t* status) -> bool {
            auto* f = static_cast<FakeWorld*>(u);
            if (!f->in_writes) return false;
            auto it = f->ents.find(e);
            if (it == f->ents.end()) {
                *status = KILN_WORLD_WRITE_NO_COMPONENT;
                return true;
            }
            uint8_t copy[GF::kTransformSize];
            std::memcpy(copy, it->second.t, sizeof copy);
            const bool ok = c(e, copy, sizeof copy, ctx);
            if (ok) std::memcpy(it->second.t, copy, sizeof copy), ++f->now_writes;
            *status = ok ? KILN_WORLD_WRITE_DONE : KILN_WORLD_WRITE_REFUSED;
            return true;
        };
        w.teleport = [](void* u, const KilnTeleportRequest* r, uint64_t* id) -> KilnResult {
            static_cast<FakeWorld*>(u)->teleports.push_back({*r});
            *id = 77;
            return KILN_OK;
        };
        w.slots_json = [](void* u) { return static_cast<FakeWorld*>(u)->slots; };
        w.tracked_json = [](void*) { return std::string(R"([{"who":"oldscaler","component":"027ac564","writes":3}])"); };
        w.component = [](void* u, uint32_t wk, KilnEntity e, uint32_t hash, const void** out, uint32_t* size) -> KilnResult {
            auto* f = static_cast<FakeWorld*>(u);
            *out = nullptr;
            if (size) *size = 0;
            if (f->constant) {  // the perf bench: a lookup that costs nothing, so the difference is the Gate's
                *out = f->constant;
                if (size) *size = GF::kTransformSize;
                return KILN_OK;
            }
            if (wk != KILN_WORLD_SERVER || hash != GF::kCurrentTransform) return KILN_ERR_NOT_FOUND;
            auto it = f->ents.find(e);
            if (it == f->ents.end()) return KILN_ERR_NOT_FOUND;
            *out = it->second.t;
            if (size) *size = GF::kTransformSize;
            return KILN_OK;
        };
        return w;
    }
};

kiln::gate::ActionStore* g_store = nullptr;
const KilnGateActionsInternalApi kActionsInternal = {
    {sizeof(KilnGateActionsInternalApi), KILN_GATE_ACTIONS_INTERNAL_VERSION},
    sizeof(KilnGateActionDesc),
    sizeof(KilnGateActionRecord),
    [](KilnOwner s, const KilnGateKindDesc* k, uint32_t f, const KilnGateActionDesc* a, uint32_t n) -> KilnResult {
        return g_store->register_actions(s, k, f, a, n);
    },
    [](const KilnGateActionRecord* r) -> KilnResult { return g_store->record(r); },
};

// kiln.internal.gate over the test's Gate (the members the binder calls)
Gate* g_gate = nullptr;
KilnGateInternalApi internal_of() {
    KilnGateInternalApi t{};
    t.header = {sizeof t, KILN_GATE_INTERNAL_VERSION};
    t.kind_desc_size = sizeof(KilnGateKindDesc);
    t.bind_write_size = sizeof(KilnGateBindWrite);
    t.register_kind = [](KilnOwner s, const KilnGateKindDesc* d, uint32_t* k, uint32_t* f) { return g_gate->register_kind(s, d, k, f); };
    t.note = [](KilnOwner o, uint32_t f, const KilnGateKey* k, const KilnContentValue* b, const KilnContentValue* a, uint32_t kind, KilnStr s) {
        return g_gate->note(o, f, k, b, a, kind, s);
    };
    t.complete = [](uint64_t t, const KilnGateResult* r) { return g_gate->complete(t, r); };
    t.run_holds = [](uint32_t k, uint64_t s) { return g_gate->run_holds(k, s); };
    t.register_frame = [](KilnOwner s, const KilnGateFrameBackend* b) { return g_gate->register_frame(s, b); };
    return t;
}

struct Fixture {
    Core core;
    std::unique_ptr<Gate> g;
    std::unique_ptr<kiln::gate::ActionStore> store;
    FakeWorld world;
    std::unique_ptr<GF::Binder> b;
    KilnGateInternalApi gi{};
    KilnOwner svc = 0;
    uint64_t steps = 0;
    explicit Fixture(kiln::gate::Config cfg = kiln::gate::Config()) {
        core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
        g = std::make_unique<Gate>(core.env(), cfg);
        core.gate = g.get();
        g_gate = g.get();
        kiln::gate::ActionsEnv env;
        env.user = this;
        env.owner_label = [](void* u, KilnOwner o) {
            KilnGateOwnerInfo i{};
            i.size = sizeof i;
            const KilnResult rc = static_cast<Fixture*>(u)->g->owner_info(o, &i);
            return rc == KILN_OK || rc == KILN_ERR_REVOKED ? std::string(i.label) : std::string();
        };
        env.field_by_name = [](void* u, std::string_view r, std::string_view f) { return static_cast<Fixture*>(u)->g->field_by_name(r, f); };
        store = std::make_unique<kiln::gate::ActionStore>(env);
        g_store = store.get();
        gi = internal_of();
        svc = core.make("service:kiln-world");
        b = std::make_unique<GF::Binder>(world.api());
        world.binder = b.get();
        std::string why;
        check(b->attach(&gi, &kActionsInternal, svc, &why), "the frame binder attaches (kind, frame back-end, actions) " + why);
        world.spawn(11, 1.0);
        world.spawn(12, 2.0, 5);
    }
    ~Fixture() { world.stop(); }  // the world's last answers reach the binder while it lives
    KilnOwner mod(const std::string& id) { return core.make("mod:" + id); }
    // one server step as kiln.world runs it: Pre (results, then run_holds), the Gate turn, the step
    void tick() {
        ++steps;
        world.pre();
        b->pre(steps);
        g->turn(KILN_WORLD_SERVER, steps);
        world.step();
    }
    uint64_t put(KilnOwner o, uint32_t f, uint64_t e, double v, uint64_t gen = 0, uint32_t op = KILN_GATE_OP_SET) {
        KilnGateWrite w = wr(b->field(f), KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, e, gen}, vf(v), op);
        uint64_t t = 0;
        return g->write(o, &w, &t) == KILN_OK ? t : 0;
    }
};

}  // namespace gfx
