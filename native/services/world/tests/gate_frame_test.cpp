// SPDX-License-Identifier: MIT
// Host test of the Gate's per-frame binder (gate_frame.h, lane G10) over the real Gate core (core/src/services/
// gate_core.cpp), the real actions store and a fake kiln.world (entities with a CurrentTransform, a tracked-write queue
// that runs in "the step" after "the game's programs", teleport): frame leases with the soft budget (Q4) and the strict
// one, a frame write applied once per step with its owner (PENDING, then APPLIED with before/after), two mods in one
// turn (load order, sameTurn), holds at the after-programs point against the game's own changes, revert on removal,
// stale keys, unproven position fields, the old write paths noted under their owner, the teleport action with its receipt,
// and the program slots' read. Run by test-gate-frame.sh (ASan/UBSan).
#include <map>

#include "../../../core/tests/gate_test_support.h"
#include "../../../core/src/services/gate_actions_store.h"
#include "../gate_frame.h"

using namespace gt;
using kiln::gate::Gate;
namespace GF = kw::gateframe;

namespace {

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
        w.component = [](void* u, uint32_t wk, uint32_t e, uint32_t hash, uint32_t* size) -> const void* {
            auto* f = static_cast<FakeWorld*>(u);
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

void test_reads_and_budget() {
    kiln::gate::Config cfg;
    cfg.frame_reads = 5;
    Fixture f(cfg);
    const KilnOwner m = f.mod("reader");
    KilnGateField fd{};
    fd.size = sizeof fd;
    KilnGateKey key{};
    check(f.g->resolve(ks("frame[e:12.5].transform.scale.y"), &fd, &key) == KILN_OK && fd.space == KILN_GATE_SPACE_FRAME &&
              key.a == 12 && key.b == 5 && fd.id == f.b->field(GF::kScaleY),
          "resolve: frame[e:12.5].transform.scale.y is a frame field with an entity key");
    check(f.g->resolve(ks("frame[e:12.5].transform.position.x"), &fd, &key) == KILN_OK && std::string(fd.reason).find("gate:unproven") == 0,
          "position fields resolve with their reason (unproven: the teleport action moves things)");
    KilnContentValue v{};
    check(f.g->read(m, f.b->field(GF::kScaleY), &key, &v) == KILN_OK && v.f == 2.0, "read on the world thread: live (2.0)");
    // frame leases: a const pointer into the component's memory, counted against the owner's budget
    KilnGateFrame fr{};
    fr.size = sizeof fr;
    check(f.g->frame_open(m, KILN_WORLD_SERVER, &fr) == KILN_OK && fr.reads_left == 5, "frame_open: a lease with the budget's share");
    const void* p = nullptr;
    uint32_t size = 0;
    check(f.g->frame_component(&fr, 11, GF::kCurrentTransform, &p, &size) == KILN_OK && p == f.world.ents[11].t && size == GF::kTransformSize,
          "frame_component: the live component itself (no copy)");
    check(f.g->frame_component(&fr, 99, GF::kCurrentTransform, &p, &size) == KILN_ERR_NOT_FOUND && !p, "an entity without it: NOT_FOUND");
    for (int i = 0; i < 6; ++i) f.g->frame_component(&fr, 11, GF::kCurrentTransform, &p, &size);
    check(p != nullptr, "over the budget (soft, the default Q4): still read, counted");
    f.g->frame_close(&fr);
    check(f.core.logged("read more than 5 components in one step (frame budget, soft: counted)"), "over the budget: a warning once");
    // strict (the operator's switch)
    kiln::gate::Config strict;
    strict.frame_reads = 3;
    strict.frame_hard = true;
    Fixture h(strict);
    const KilnOwner m2 = h.mod("greedy");
    KilnGateFrame f2{};
    f2.size = sizeof f2;
    h.g->frame_open(m2, KILN_WORLD_SERVER, &f2);
    int ok = 0, refused = 0;
    for (int i = 0; i < 6; ++i) (h.g->frame_component(&f2, 11, GF::kCurrentTransform, &p, &size) == KILN_OK ? ok : refused)++;
    h.g->frame_close(&f2);
    check(ok == 3 && refused == 3, "strict budget: reads past it refused (" + std::to_string(ok) + " ok, " + std::to_string(refused) + " refused)");
    // the program slots read through the Gate (Q6: counted, never queued)
    f.world.slots = R"([{"program":"mymod_grow","mod":"mymod","writes":42}])";
    char buf[256];
    size_t len = 0;
    check(f.g->read_json(m, ks("frame[world].programSlots"), buf, sizeof buf, &len) == KILN_OK && has(buf, "\"mymod_grow\""),
          "frame[world].programSlots: the declared programs' write slots, read through the Gate");
}

void test_writes_once_per_step() {
    Fixture f;
    const KilnOwner a = f.mod("grower"), b = f.mod("shrinker");
    f.g->set_mod_order(ks(R"([{"mod":"grower","gate":1},{"mod":"shrinker","gate":1}])"));
    const uint64_t t1 = f.put(a, GF::kScaleX, 11, 1.5);
    check(t1 != 0 && f.world.get(11, GF::kScaleX) == 1.0, "a frame write is queued, not applied at the call");
    f.tick();  // turn: PENDING, the tracked write submitted; the step: applied after the game's programs
    check(res(*f.g, t1).outcome == KILN_GATE_PENDING && f.world.get(11, GF::kScaleX) == 1.5,
          "the turn hands it to the tracked write (PENDING); the step applies it (1.5)");
    f.tick();  // Pre: the tracked write's result -> complete
    const KilnGateResult r1 = res(*f.g, t1);
    check(r1.outcome == KILN_GATE_APPLIED && r1.before.f == 1.0 && r1.after.f == 1.5, "the next Pre: APPLIED, before 1.0 after 1.5");
    check(f.world.queued.empty(), "applied once: no write repeats it");
    // two mods in one turn: one tracked write of the composed value, load order (shrinker last wins), sameTurn
    const uint64_t ta = f.put(a, GF::kScaleY, 11, 3.0), tb = f.put(b, GF::kScaleY, 11, 0.5);
    f.tick();
    check(f.world.get(11, GF::kScaleY) == 0.5, "two owners, one turn: the later in load order wins (0.5)");
    f.tick();
    check(res(*f.g, tb).outcome == KILN_GATE_APPLIED && (res(*f.g, ta).flags & KILN_GATE_RESULT_SAME_TURN), "both APPLIED, flagged sameTurn");
    check(has(report(*f.g), R"("winner":"shrinker","loser":"grower")"), "the report names winner and loser");
    check(has(journal(*f.g, "frame[e:11].transform.scale.y"), "shrinker"), "the field's journal names its writers");
    // relative ops on the value beneath
    const uint64_t tm = f.put(a, GF::kScaleZ, 12, 2.0, 0, KILN_GATE_OP_MUL);
    f.tick();
    f.tick();
    check(f.world.get(12, GF::kScaleZ) == 4.0 && res(*f.g, tm).after.f == 4.0, "mul 2 on 2.0: 4.0");
    // refusals: an unproven position, a stale key, a gone entity, no write list
    const uint64_t tp = f.put(a, GF::kPosX, 11, 5.0);
    const uint64_t ts = f.put(a, GF::kScaleX, 12, 1.0, 4);  // generation 4: entity 12 is generation 5 now
    const uint64_t tr = f.put(a, GF::kScaleX, 11, -1.0);
    f.tick();
    check(res(*f.g, tp).outcome == KILN_GATE_REFUSED && has(res(*f.g, tp).reason, "gate:unproven"), "position: refused gate:unproven");
    check(res(*f.g, ts).outcome == KILN_GATE_DROPPED && has(res(*f.g, ts).reason, "gate:stale_key"), "another generation: DROPPED gate:stale_key");
    check(res(*f.g, tr).outcome == KILN_GATE_REFUSED && has(res(*f.g, tr).reason, "gate:range"), "outside the schema range: gate:range");
    f.world.writable = false;
    const uint64_t tw = f.put(a, GF::kScaleX, 11, 1.25);
    f.tick();
    check(res(*f.g, tw).outcome == KILN_GATE_REFUSED && has(res(*f.g, tw).reason, "gate:unmapped: no loaded mod lists keen::ecs::CurrentTransform"),
          "no write list: refused, saying what to add");
    f.world.writable = true;
    // revert on removal: the mod's frame writes come back (compare-before-write)
    Fixture r;
    const KilnOwner m = r.mod("temp");
    r.put(m, GF::kScaleZ, 12, 3.0);
    r.tick();
    r.tick();
    check(r.world.get(12, GF::kScaleZ) == 3.0, "temp wrote 3.0");
    r.core.revoke(m);
    r.tick();  // the turn reverts (a tracked write of the value before)
    r.tick();
    check(r.world.get(12, GF::kScaleZ) == 2.0, "the mod's removal reverts its frame write (2.0)");
}

void test_holds_after_programs() {
    Fixture f;
    const KilnOwner m = f.mod("pinner");
    f.world.game_scale_x_every_step = 12;  // the game's own program sets entity 12's scale.x to 1 every step
    KilnGateHold h = hd(f.b->field(GF::kScaleX), KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, 12, 0}, KILN_GATE_PIN, vf(2.5));
    KilnHandle hh = 0;
    uint64_t ht = 0;
    check(f.g->hold(m, &h, &hh, &ht) == KILN_OK && hh, "a pin hold of a frame field");
    int held = 0;
    for (int i = 0; i < 6; ++i) {
        f.tick();
        held += f.world.get(12, GF::kScaleX) == 2.5;
    }
    check(held >= 5, "the hold is re-applied after the game's programs every step (" + std::to_string(held) + " of 6 steps end at 2.5)");
    check(f.world.now_writes >= 4 && !f.b->pre_fallback(), "inside the write program, at the after-programs point (" +
          std::to_string(f.world.now_writes) + " writes there)");
    check(has(journal(*f.g, "frame[e:12].transform.scale.x"), "\"game\""), "the game's own changes are coalesced in the journal");
    f.g->release(m, hh, KILN_GATE_REMOVAL_DEFAULT);
    f.world.game_scale_x_every_step = 0;
    f.tick();
    f.tick();
    f.tick();
    check(f.world.get(12, GF::kScaleX) == 1.0, "released: the value beneath the hold comes back (the game's 1.0)");
    const KilnGateStatus st = [&] {
        KilnGateStatus s{};
        s.size = sizeof s;
        f.g->status(&s);
        return s;
    }();
    check(st.holds == 0, "no hold left after the release");
}

void test_old_paths_noted_and_teleport() {
    Fixture f;
    const KilnOwner old = f.mod("oldscaler");
    // World.SetTransformScale of an old mod: its tracked write ran as today; kiln.world tells the Gate what changed
    uint8_t before[GF::kTransformSize], after[GF::kTransformSize];
    std::memcpy(before, f.world.ents[11].t, sizeof before);
    std::memcpy(after, before, sizeof after);
    GF::field_set(after, sizeof after, GF::kScaleX, 1.25);
    GF::field_set(after, sizeof after, GF::kScaleY, 1.25);
    std::memcpy(f.world.ents[11].t, after, sizeof after);
    // SetTransformScale writes Scale3 (12 bytes) at 0x28: before/after are those bytes only
    f.b->note_old_write(old, 11, 0x28, before + 0x28, after + 0x28, 12, "World.SetTransformScale");
    f.b->note_old_write(f.svc, 11, 0, before, after, GF::kTransformSize, "kiln.world itself");  // the service's own: not noted
    f.b->note_old_write(old, 11, 0x2c, before + 0x2c, after + 0x2c, 4, "World.WriteAt");  // scale.y alone: noted again below
    f.tick();
    check(f.b->notes() == 3, "the fields each write named and changed are noted (scale.x, scale.y; then scale.y), none for the service's own");
    const std::string j = journal(*f.g, "frame[e:11].transform.scale.x");
    check(has(j, "oldscaler") && has(j, "World.SetTransformScale"), "the journal names the old mod and its API: " + j.substr(0, 200));
    // its removal reverts it (owner rule: old paths are owned and revertible)
    f.core.revoke(old);
    f.tick();
    f.tick();
    check(f.world.get(11, GF::kScaleX) == 1.0, "the old mod's removal reverts what it wrote (1.0)");
    // teleport: an action, pending, with its receipt
    const KilnOwner m = f.mod("mover");
    KilnGateWrite w = wr(f.b->field(GF::kTeleport), KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, 12, 0}, KilnContentValue{},
                         KILN_GATE_OP_SET, KILN_GATE_ACTION);
    w.json = ks(R"({"to": [10, 20, 30], "yaw": 90})");
    uint64_t t = 0;
    f.g->write(m, &w, &t);
    f.tick();
    check(f.world.teleports.size() == 1 && f.world.teleports[0].r.target.y == 20 && (f.world.teleports[0].r.flags & KILN_TELEPORT_FIND_GROUND) &&
              (f.world.teleports[0].r.flags & KILN_TELEPORT_FACE_YAW) && f.world.teleports[0].r.yaw_deg == 90,
          "the turn runs kiln.world's teleport with the arguments");
    check(res(*f.g, t).outcome == KILN_GATE_PENDING, "PENDING until the game moved it");
    KilnTeleportResult tr{};
    tr.size = sizeof tr;
    tr.entity = 12;
    tr.status = KILN_TELEPORT_MOVED;
    tr.position = KilnVec3{10, 20.5, 30};
    tr.distance = 0.5;
    tr.steps = 3;
    f.world.teleports[0].r.callback(&tr, f.world.teleports[0].r.user);
    f.tick();
    size_t len = 0;
    char buf[256];
    check(res(*f.g, t).outcome == KILN_GATE_APPLIED && f.store->receipt_json(t, buf, sizeof buf, &len) == KILN_OK &&
              has(buf, R"("position":[10.000000,20.500000,30.000000],"distance":0.500)"),
          "moved: APPLIED, the receipt has the position reached");
    // a bad target, refused before kiln.world sees it
    w.json = ks(R"({"to": [99999, 0, 0]})");
    f.g->write(m, &w, &t);
    f.tick();
    check(res(*f.g, t).outcome == KILN_GATE_REFUSED && has(res(*f.g, t).reason, "inside the world") && f.world.teleports.size() == 1,
          "a target outside the world: refused, no teleport");
    // an old API's teleport: noted for its mod
    KilnTeleportRequest old_tp{};
    old_tp.size = sizeof old_tp;
    old_tp.entity = 12;
    old_tp.target = KilnVec3{1, 2, 3};
    const KilnOwner oldm = f.mod("oldmover");
    f.b->note_old_teleport(oldm, old_tp, f.steps, "World.Teleport");
    size_t rl = 0;
    f.store->records_json(nullptr, 0, &rl);
    std::string rec(rl + 1, '\0');
    f.store->records_json(rec.data(), rec.size(), &rl);
    check(has(rec, R"({"action":"frame.teleport","who":"oldmover","calls":1,"noted":1,)") &&
              has(rec, R"({"action":"frame.teleport","who":"mover","calls":2,"noted":0,"refused":1,"pending":0,)"),
          "records: the old teleport noted, the Gate ones counted");
}

}  // namespace

int main() {
    test_reads_and_budget();
    test_writes_once_per_step();
    test_holds_after_programs();
    test_old_paths_noted_and_teleport();
    return finish("gate_frame_test");
}
