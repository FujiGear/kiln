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
    unsigned transform_reads = 0, writable_checks = 0;
    std::vector<uint32_t> submitted_entities;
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
            ++f->transform_reads;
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
            ++static_cast<FakeWorld*>(u)->writable_checks;
            if (static_cast<FakeWorld*>(u)->writable) return true;
            *why = "no loaded mod lists CurrentTransform in its kiln.mod.json \"writes\"";
            return false;
        };
        w.submit = [](void* u, uint32_t e, KilnWorldChangeFn c, KilnWorldWriteFn d, void* ctx) -> KilnResult {
            auto* f = static_cast<FakeWorld*>(u);
            if (f->max_open && f->open >= f->max_open) return KILN_ERR_BUFFER_TOO_SMALL;  // kWriteMaxPending
            ++f->open;
            f->submitted_entities.push_back(e);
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

// A synthetic integer field, not ai.target. Its queued work shares the fake world's actual tracked queue.
struct FakeExtraField {
    static constexpr uint32_t kField = 9;
    FakeWorld* world = nullptr;
    std::map<uint32_t, int64_t> values;
    std::atomic<uint64_t> epoch{1};
    unsigned reads = 0, prepared = 0, destroyed = 0, applied = 0;
    std::atomic<unsigned> invalidations{0};
    bool immediate = false, refuse_prepare = false, submit_inline = false;
    KilnResult submit_result = KILN_OK;
    struct Seen {
        uint32_t event;
        uint64_t session;
        std::string mod, source;
        std::vector<std::string> mods;
    };
    std::vector<Seen> seen;
    struct Work {
        FakeExtraField* self;
        KilnGateKey key;
        KilnContentValue value, before{}, after{};
        uint64_t epoch;
        bool scalar;
        std::string source, mod;
        std::vector<std::string> mods;
        GF::FrameFieldDoneFn done = nullptr;
        void* ctx = nullptr;
    };
    KilnGateFieldDesc descriptor() const {
        return Creatures::fd("test.integer", KILN_REGISTRY_TYPE_INT, 1u << KILN_GATE_PIN,
                             KILN_GATE_CADENCE_STEP, 0);
    }
    static bool change(KilnEntity, void*, uint32_t, void* u) {
        auto& w = *static_cast<Work*>(u);
        if (w.epoch != w.self->epoch.load()) return false;
        w.before = vi(w.self->values[static_cast<uint32_t>(w.key.a)]);
        if (w.scalar) w.self->values[static_cast<uint32_t>(w.key.a)] = w.value.i;
        w.after = vi(w.self->values[static_cast<uint32_t>(w.key.a)]);
        ++w.self->applied;
        return true;
    }
    static void KILN_CALL done(const KilnWorldWriteResult* r, void* u) {
        auto& w = *static_cast<Work*>(u);
        KilnGateResult out{};
        out.size = sizeof out;
        out.before = w.before, out.after = w.after;
        out.outcome = r && r->status == KILN_WORLD_WRITE_DONE && w.epoch == w.self->epoch.load()
                          ? KILN_GATE_APPLIED : KILN_GATE_DROPPED;
        w.done(&out, w.ctx);
    }
    GF::FrameFieldOps ops() {
        GF::FrameFieldOps o{};
        o.field = kField, o.user = this;
        o.read = [](void* u, const KilnGateKey* k, KilnContentValue* out) -> KilnResult {
            auto& f = *static_cast<FakeExtraField*>(u);
            ++f.reads;
            auto it = f.values.find(static_cast<uint32_t>(k->a));
            if (it == f.values.end()) return KILN_ERR_NOT_FOUND;
            *out = vi(it->second);
            return KILN_OK;
        };
        o.prepare = [](void* u, const KilnGateKey* k, const KilnGateBindWrite* w, const KilnGateBindEffect* e,
                       void** work, KilnGateResult* out) -> KilnResult {
            auto& f = *static_cast<FakeExtraField*>(u);
            Seen seen{e ? e->event : 0, e ? e->session : 0,
                      e ? std::string(e->mod.ptr, e->mod.len) : std::string(),
                      std::string(w->source.ptr ? w->source.ptr : "", w->source.len), {}};
            if (e) for (uint32_t i = 0; i < e->hold_count; ++i)
                seen.mods.emplace_back(e->holds[i].mod.ptr, e->holds[i].mod.len);
            f.seen.push_back(seen);
            *work = nullptr;
            if (f.refuse_prepare) {
                out->outcome = KILN_GATE_REFUSED;
                std::snprintf(out->reason, sizeof out->reason, "gate:refused: synthetic prepare");
                return KILN_OK;
            }
            if (e && (e->flags & KILN_GATE_EFFECT_F_NO_MEMORY)) return KILN_OK;
            auto* p = new Work{&f, *k, w->value, {}, {}, f.epoch.load(),
                               !e || (e->flags & KILN_GATE_EFFECT_F_WRITE_SCALAR) != 0,
                               seen.source, seen.mod, seen.mods};
            ++f.prepared;
            *work = p;
            return KILN_OK;
        };
        o.submit = [](void* u, void* work, GF::FrameFieldDoneFn cb, void* ctx) -> KilnResult {
            auto& f = *static_cast<FakeExtraField*>(u);
            if (f.submit_result != KILN_OK) return f.submit_result;
            auto& w = *static_cast<Work*>(work);
            w.done = cb, w.ctx = ctx;
            if (f.submit_inline) {
                change(static_cast<uint32_t>(w.key.a), nullptr, 0, work);
                KilnWorldWriteResult r{};
                r.size = sizeof r, r.status = KILN_WORLD_WRITE_DONE;
                done(&r, work);
                return KILN_OK;
            }
            auto api = f.world->api();
            return api.submit(api.user, static_cast<uint32_t>(w.key.a), &change, &done, work);
        };
        o.write_now = [](void* u, void* work, KilnGateResult* out) {
            auto& f = *static_cast<FakeExtraField*>(u);
            if (!f.immediate) return false;
            auto& w = *static_cast<Work*>(work);
            const bool ok = change(static_cast<uint32_t>(w.key.a), nullptr, 0, work);
            out->before = w.before, out->after = w.after;
            out->outcome = ok ? KILN_GATE_APPLIED : KILN_GATE_DROPPED;
            return true;
        };
        o.destroy = [](void* u, void* work) {
            ++static_cast<FakeExtraField*>(u)->destroyed;
            delete static_cast<Work*>(work);
        };
        o.world_changing = [](void* u) {
            auto& f = *static_cast<FakeExtraField*>(u);
            ++f.epoch;
            ++f.invalidations;
        };
        o.journal_json = [](void*, const KilnGateKey*, char* buf, size_t cap, size_t* len) -> KilnResult {
            const std::string j = R"({"synthetic":true})";
            *len = j.size();
            if (cap) std::snprintf(buf, cap, "%s", j.c_str());
            return cap > j.size() ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
        };
        return o;
    }
};

// Only host fixtures append the synthetic descriptor. Production still registers the original nine frame fields.
FakeExtraField* g_extra_field = nullptr;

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
    t.register_kind = [](KilnOwner s, const KilnGateKindDesc* d, uint32_t* k, uint32_t* f) {
        if (!g_extra_field) return g_gate->register_kind(s, d, k, f);
        std::vector<KilnGateFieldDesc> fields(d->fields, d->fields + d->field_count);
        fields.push_back(g_extra_field->descriptor());
        auto copy = *d;
        copy.fields = fields.data(), copy.field_count = static_cast<uint32_t>(fields.size());
        return g_gate->register_kind(s, &copy, k, f);
    };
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
    explicit Fixture(kiln::gate::Config cfg = kiln::gate::Config(), FakeExtraField* extra = nullptr) {
        g_extra_field = extra;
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
        auto api = world.api();
        if (extra) {
            extra->world = &world;
            extra->values[11] = 1;
            api.value_fields.push_back(extra->ops());
        }
        b = std::make_unique<GF::Binder>(api);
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
