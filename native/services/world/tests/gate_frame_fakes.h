// SPDX-License-Identifier: MIT
// Fakes of the Gate's per-frame binder tests (gate_frame_test.cpp, gate_frame_perf_test.cpp): a fake kiln.world (entities
// with a CurrentTransform, a tracked-write queue that runs in "the step" after "the game's programs", writes inside the
// write program, teleport) and a fixture over the real Gate core and actions store.
#pragma once
#include <map>
#include <array>
#include <vector>

#include "../../../core/tests/gate_test_support.h"
#include "../../../core/src/services/gate_actions_store.h"
#include "../gate_frame.h"
#include "../gate_ai_target.h"
#include "ai_target_builds.h"

using namespace gt;
using kiln::gate::Gate;
namespace GF = kw::gateframe;
namespace GT = kw::gatetarget;
namespace AT = kw::aitarget;

namespace gfx {

Gate* g_gate = nullptr;  // the test's Gate (kiln.internal.gate below, and the fake world's notes of Kiln's own writers)
// The build the fake world's creatures are (their DynamicAggro / SelectedTargets sizes and where the fields lie): server
// 26430253's unless a test picks another before its Fixture
const AT::Layout* g_build = &aibuilds::kOld;

struct FakeWorld : kw::WriteStore {
    struct Ent {
        uint32_t gen = 1;
        uint64_t stamp = 0;  // the Kiln identity stamp it carries (Kiln.Api's EntityRef.Serial; 0: none)
        uint8_t t[GF::kTransformSize] = {};
        std::vector<uint8_t> selected = std::vector<uint8_t>(g_build->selected_size);
        std::vector<uint8_t> aggro = std::vector<uint8_t>(g_build->aggro_size);
        bool has_selected = true, has_aggro = true;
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
        std::shared_ptr<kw::WriteJob> pair{};
    };
    std::vector<Job> queued;         // submitted, run in the next step
    std::vector<std::pair<Job, KilnWorldWriteResult>> results;  // delivered in the next Pre
    std::vector<std::vector<uint8_t>> keep;  // before/after bytes of delivered results
    bool writable = true;
    KilnResult target_declaration = KILN_OK;
    uint32_t target_state_a = KILN_WORLD_WRITES_READY, target_state_b = KILN_WORLD_WRITES_READY;
    uint32_t target_fail_mark = 0;
    unsigned target_reads = 0, target_life_reads = 0, target_marks = 0, target_pair_submitted = 0, target_now_writes = 0;
    uint64_t session = 1, pair_ticket = 0;
    uint32_t game_target_entity = 0, game_target_value = 0;
    bool worker_holds = false;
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
        if (game_target_entity && ents.count(game_target_entity)) game_select(game_target_entity, game_target_value);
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
            if (j.pair) {
                auto a = target_type(GT::kSelected), b = target_type(GT::kAggro);
                kw::write_run_pair(*j.pair, &a, target_state_a, &b, target_state_b, *this);
                r.status = j.pair->status;
                r.component = GT::kSelected;
                r.length = j.pair->length;
                results.push_back({j, r});
                continue;
            }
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
        if (binder) {
            if (worker_holds) { std::thread worker([&] { binder->after_programs(++step_no); }); worker.join(); }
            else binder->after_programs(++step_no);
        }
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
            if (j.pair) {
                r.before = j.pair->read ? j.pair->before.data() : nullptr;
                r.after = j.pair->read ? j.pair->after.data() : nullptr;
                r.reason = KilnStr{j.pair->reason.data(), j.pair->reason.size()};
            } else if (r.status != KILN_WORLD_WRITE_NO_COMPONENT && r.status != KILN_WORLD_WRITE_DROPPED && at + 1 < bytes.size() + 1) {
                r.before = bytes[at].data();
                r.after = bytes[at + 1].data();
                at += 2;
            }
            j.done(&r, j.ctx);
        }
    }
    kw::WriteType target_type(uint32_t hash) const {
        kw::WriteType t;
        t.hash = hash;
        t.name = hash == GT::kSelected ? "SelectedTargets" : "DynamicAggro";
        t.state = hash == GT::kSelected ? target_state_a : target_state_b;
        return t;
    }
    bool read(uint32_t entity, const kw::WriteType& type, const uint8_t** data, uint32_t* size) override {
        ++target_reads;
        *data = nullptr; *size = 0;
        auto i = ents.find(entity);
        if (i == ents.end()) return true;
        if (type.hash == GT::kSelected && i->second.has_selected) {
            *data = i->second.selected.data(); *size = static_cast<uint32_t>(i->second.selected.size());
        } else if (type.hash == GT::kAggro && i->second.has_aggro) {
            *data = i->second.aggro.data(); *size = static_cast<uint32_t>(i->second.aggro.size());
        }
        return true;
    }
    bool mark(uint32_t entity, const kw::WriteType& type, uint8_t** data, uint32_t* size) override {
        ++target_marks;
        if (type.hash == target_fail_mark) return false;
        const uint8_t* p = nullptr;
        const bool ok = read(entity, type, &p, size);
        *data = const_cast<uint8_t*>(p);
        return ok;
    }
    bool formulas(uint8_t*, const kw::WriteType&) override { return true; }
    bool change(KilnWorldChangeFn, uint32_t, uint8_t*, uint32_t, void*, bool*) override { return false; }
    bool generation(uint32_t entity, uint64_t* out) override {
        auto i = ents.find(entity);
        *out = i == ents.end() ? 0 : i->second.gen;
        return *out != 0;
    }
    uint32_t target(uint32_t e) const {
        const auto& b = ents.at(e).selected;
        return AT::selected(*g_build, b.data(), b.size());
    }
    int64_t timer(uint32_t e) const {
        const auto& b = ents.at(e).aggro;
        return AT::switch_timer(*g_build, b.data(), b.size());
    }
    uint16_t target_counter(uint32_t e) const {
        uint16_t n = 0; std::memcpy(&n, ents.at(e).selected.data() + AT::info_counter(*g_build), sizeof n); return n;
    }
    void game_select(uint32_t e, uint32_t value) {
        auto& b = ents.at(e).selected;
        if (target(e) != value) AT::select(*g_build, b.data(), b.size(), value);
    }
    void game_timer(uint32_t e, int64_t value) {
        std::memcpy(ents.at(e).aggro.data() + g_build->switch_timer, &value, sizeof value);
    }
    GT::Host target_host() {
        GT::Host h; h.user = this;
        h.component = [](void* u, uint32_t e, uint32_t hash, uint32_t* n) {
            auto& f = *static_cast<FakeWorld*>(u); const uint8_t* p = nullptr;
            const auto t = f.target_type(hash); f.read(e, t, &p, n); return p;
        };
        h.lifetime = [](void* u, uint32_t e) {
            auto& f = *static_cast<FakeWorld*>(u); ++f.target_life_reads; auto i = f.ents.find(e);
            return i == f.ents.end() ? GT::Lifetime{true, 0, f.session, 0}
                                    : GT::Lifetime{true, i->second.gen, f.session, i->second.stamp};
        };
        h.declaration = [](void* u, std::string* why) {
            auto& f = *static_cast<FakeWorld*>(u);
            if (why) *why = f.target_declaration == KILN_OK ? std::string() : GF::AiTargetDeclaration::refusal(f.target_declaration);
            return f.target_declaration;
        };
        h.state = [](void* u, uint32_t hash) {
            auto& f = *static_cast<FakeWorld*>(u); return hash == GT::kSelected ? f.target_state_a : f.target_state_b;
        };
        h.submit = [](void* u, uint32_t e, uint32_t a, uint32_t b, kw::WritePairChangeFn c, KilnWorldWriteFn done,
                       void* ctx, uint64_t* ticket) -> KilnResult {
            auto& f = *static_cast<FakeWorld*>(u);
            if (f.max_open && f.open >= f.max_open) return KILN_ERR_BUFFER_TOO_SMALL;
            auto pair = std::make_shared<kw::WriteJob>(kw::write_pair_job(91, e, a, b, c, done, ctx));
            pair->has_generation = true;
            pair->generation = f.ents.count(e) ? f.ents.at(e).gen : 0;
            pair->epoch = f.session;
            pair->ticket = ++f.pair_ticket;
            if (ticket) *ticket = pair->ticket;
            ++f.open; ++f.target_pair_submitted;
            f.submitted_entities.push_back(e);
            f.queued.push_back({e, nullptr, done, ctx, pair});
            return KILN_OK;
        };
        // Kiln's own writers' notes go through the binder to the real Gate (KEEP through api().keep)
        h.note = [](void* u, KilnOwner owner, uint32_t e, uint32_t before, uint32_t after, const std::string& source) {
            auto& f = *static_cast<FakeWorld*>(u);
            if (!f.binder) return;
            KilnContentValue b{}, a{};
            b.type = a.type = KILN_CV_INT;
            b.i = before, a.i = after;
            f.binder->note_owned(GF::kAiTarget, owner, e, b, a, source);
        };
        h.mod_of = [](void*, KilnOwner owner) {
            KilnGateOwnerInfo info{};
            info.size = sizeof info;
            if (!g_gate || g_gate->owner_info(owner, &info) == KILN_ERR_INVALID_ARGUMENT) return std::to_string(owner);
            return info.mod[0] ? std::string(info.mod) : std::string(info.label);
        };
        h.write_now = [](void* u, uint32_t e, uint32_t a, uint32_t b, kw::WritePairChangeFn c, void* ctx, uint32_t* status) {
            auto& f = *static_cast<FakeWorld*>(u); if (!f.in_writes) return false;
            kw::WritePairJob pair; pair.entity = e; pair.component_a = a; pair.component_b = b; pair.change = c; pair.user = ctx;
            auto ta = f.target_type(a), tb = f.target_type(b);
            kw::write_run_pair(pair, &ta, f.target_state_a, &tb, f.target_state_b, f);
            *status = pair.status;
            if (pair.status == KILN_WORLD_WRITE_DONE) ++f.target_now_writes;
            return true;
        };
        return h;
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
        w.keep = [](void*, KilnOwner owner, uint32_t field, const KilnGateKey* key) {
            return g_gate ? g_gate->set_removal(owner, field, key, KILN_GATE_REMOVAL_KEEP) : KILN_ERR_UNAVAILABLE;
        };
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
    static constexpr uint32_t kField = GF::kFieldCount;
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
    std::unique_ptr<GT::Backend> target_backend;
    std::unique_ptr<GF::Binder> b;
    KilnGateInternalApi gi{};
    KilnOwner svc = 0;
    uint64_t steps = 0;
    // target_layout / target_layout_why: what the ai.target backend is given (default: the fake world's build, as
    // production reads it from the game's reflection)
    explicit Fixture(kiln::gate::Config cfg = kiln::gate::Config(), FakeExtraField* extra = nullptr,
                     KilnResult target_declaration = KILN_OK, const AT::Layout* target_layout = nullptr,
                     const std::string& target_layout_why = {}) {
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
        world.target_declaration = target_declaration;
        target_backend = std::make_unique<GT::Backend>(world.target_host(), target_layout ? *target_layout : *g_build,
                                                       target_layout_why);
        auto api = world.api();
        api.value_fields.push_back(target_backend->ops());
        if (extra) {
            extra->world = &world;
            extra->values[11] = 1;
            api.value_fields.push_back(extra->ops());
        }
        // the field's mapping as gate_frame.cpp composes it: the declaration's, then the layout's
        std::string target_why;
        const KilnResult target_rc = GT::mapping(
            world.target_declaration,
            world.target_declaration == KILN_OK ? std::string() : GF::AiTargetDeclaration::refusal(world.target_declaration),
            *target_backend, &target_why);
        b = std::make_unique<GF::Binder>(api, target_rc, target_why);
        world.binder = b.get();
        std::string why;
        check(b->attach(&gi, &kActionsInternal, svc, &why), "the frame binder attaches (kind, frame back-end, actions) " + why);
        world.spawn(11, 1.0);
        world.spawn(12, 2.0, 5);
        g->world_started(KILN_WORLD_SERVER, world.session);
    }
    uint64_t put_target(KilnOwner owner, uint32_t entity, KilnContentValue value, uint32_t removal = 0,
                        uint32_t op = KILN_GATE_OP_SET, uint64_t generation = 0, uint64_t txn = 0) {
        const std::string ref = "frame[" + GF::key_text(KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, entity, generation}) + "].ai.target";
        auto w = wr(0, {}, value, op); w.ref = ks(ref); w.removal = removal; w.txn = txn;
        w.source = ks("integration target");
        uint64_t ticket = 0; g->write(owner, &w, &ticket); return ticket;
    }
    KilnHandle pin_target(KilnOwner owner, uint32_t entity, KilnContentValue value, uint64_t* ticket = nullptr,
                          uint32_t removal = 0, uint32_t kind = KILN_GATE_PIN, uint32_t cadence = 0) {
        const std::string ref = "frame[e:" + std::to_string(entity) + "].ai.target";
        auto h = hd(0, {}, kind, value, value); h.ref = ks(ref); h.removal = removal; h.cadence = cadence;
        h.source = ks("integration pin");
        KilnHandle handle = 0; g->hold(owner, &h, &handle, ticket); return handle;
    }
    ~Fixture() { g_gate = g.get(); g_store = store.get(); world.stop(); }  // the world's last answers reach the binder while it lives
    KilnOwner mod(const std::string& id) { return core.make("mod:" + id); }
    // one server step as kiln.world runs it: Pre (results, then run_holds), the Gate turn, the step
    void tick() {
        g_gate = g.get(); g_store = store.get();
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
