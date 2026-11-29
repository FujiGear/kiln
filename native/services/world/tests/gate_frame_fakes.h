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
        uint8_t t[GF::kTransformSize] = {};
    };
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
    uint32_t now_writes = 0;               // hold writes made inside the write program
    const uint8_t* constant = nullptr;     // perf: every component lookup answers this

    // a world that stops: what still waits is answered DROPPED (as kiln.world's drop_waiting)
    ~FakeWorld() {
        pre();
        for (Job& j : queued) {
            KilnWorldWriteResult r{};
            r.size = sizeof r;
            r.status = KILN_WORLD_WRITE_DROPPED;
            j.done(&r, j.ctx);
        }
    }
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
        std::vector<Job> jobs;
        jobs.swap(queued);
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
        for (auto& [j, r] : rs) {
            if (r.status != KILN_WORLD_WRITE_NO_COMPONENT && at + 1 < bytes.size() + 1) {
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
        w.writable = [](void* u, std::string* why) {
            if (static_cast<FakeWorld*>(u)->writable) return true;
            *why = "no loaded mod lists keen::ecs::CurrentTransform in its kiln.mod.json \"writes\"";
            return false;
        };
        w.submit = [](void* u, uint32_t e, KilnWorldChangeFn c, KilnWorldWriteFn d, void* ctx) -> KilnResult {
            static_cast<FakeWorld*>(u)->queued.push_back({e, c, d, ctx});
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
        w.component = [](void* u, uint32_t wk, uint32_t e, uint32_t hash, uint32_t* size) -> const void* {
            auto* f = static_cast<FakeWorld*>(u);
            if (f->constant) {  // the perf bench: a lookup that costs nothing, so the difference is the Gate's
                *size = GF::kTransformSize;
                return f->constant;
            }
            if (wk != KILN_WORLD_SERVER || hash != GF::kCurrentTransform) return nullptr;
            auto it = f->ents.find(e);
            if (it == f->ents.end()) return nullptr;
            *size = GF::kTransformSize;
            return it->second.t;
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
    KilnOwner mod(const std::string& id) { return core.make("mod:" + id); }
    // one server step as kiln.world runs it: Pre (results, then run_holds), the Gate turn, the step
    void tick() {
        ++steps;
        world.pre();
        b->pre_holds(steps);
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
