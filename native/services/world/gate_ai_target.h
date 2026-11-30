// SPDX-License-Identifier: MIT
// gate: binder ai.target (owned scalar and coordinated pair work; no public field registration).
#pragma once
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>
#include "ai_target_codec.h"
#include "gate_frame.h"
#include "write_queue.h"
#include "world_internal.h"

namespace kw::gatetarget {
inline const uint32_t kSelected = write_hash("SelectedTargets"), kAggro = write_hash("DynamicAggro");
struct Lifetime {
    bool known = false;
    uint32_t generation = 0;
    uint64_t session = 0, serial = 0;
    bool operator==(const Lifetime &) const = default;
};
// The only game-facing operations. Tests supply the real pair executor over a byte store; production uses the
// existing component lookup and tracked pair APIs. A lifetime that cannot be established is explicitly unknown.
struct Host {
    void *user = nullptr;
    const uint8_t *(*component)(void *, uint32_t, uint32_t, uint32_t *) = nullptr;
    Lifetime (*lifetime)(void *, uint32_t) = nullptr;
    KilnResult (*declaration)(void *, std::string *) = nullptr;
    uint32_t (*state)(void *, uint32_t) = nullptr;
    KilnResult (*submit)(void *, uint32_t, uint32_t, uint32_t, WritePairChangeFn, KilnWorldWriteFn, void *,
                         uint64_t *) = nullptr;
    bool (*write_now)(void *, uint32_t, uint32_t, uint32_t, WritePairChangeFn, void *, uint32_t *) = nullptr;
    static Lifetime observed(const KilnObjectRef &ref, uint64_t serial) {
        return Lifetime{true, ref.generation, ref.session, serial};
    }
    static Host production() {
        Host h;
        h.component = [](void *, uint32_t e, uint32_t hash, uint32_t *n) {
            return static_cast<const uint8_t *>(kw::component(e, hash, n));
        };
        h.lifetime = [](void *, uint32_t e) {
            KilnObjectRef ref{};
            ref.size = sizeof ref;
            if (t_entity_open(g_owner, 0, KILN_WORLD_SERVER, 0, e, &ref) != KILN_OK)
                return Lifetime{};
            uint64_t serial = 0;
            if (e <= kiln::entitystamp::kMaxPlayerId) {
                kiln::entitystamp::Source stamps;
                stamps.init(g_api);
                stamps.now(e, kiln::entitystamp::kPlayers, &serial);
            }
            return observed(ref, serial);
        };
        h.declaration = [](void *, std::string *why) { return gate_frame_ai_target_declaration(why); };
        h.state = [](void *, uint32_t hash) {
            KilnWorldWriteInfo info{};
            info.size = sizeof info;
            return write_info(KilnStr{nullptr, 0}, hash, &info) == KILN_OK ? info.state
                                                                           : uint32_t{KILN_WORLD_WRITES_OFF};
        };
        h.submit = [](void *, uint32_t e, uint32_t a, uint32_t b, WritePairChangeFn change, KilnWorldWriteFn done,
                      void *u, uint64_t *t) { return gate_write_submit_pair(e, a, b, change, done, u, t); };
        h.write_now = [](void *, uint32_t e, uint32_t a, uint32_t b, WritePairChangeFn change, void *u,
                         uint32_t *status) { return writes_now_pair(e, a, b, change, u, status); };
        return h;
    }
};
class Backend {
    struct Claim {
        KilnHandle handle = 0;
        KilnOwner owner = 0;
        uint32_t generation = 0, removal = 0;
        KilnContentValue lo{}, hi{};
        std::string mod, source;
        Lifetime target_life{};
        bool operator==(const Claim &b) const {
            return handle == b.handle && owner == b.owner && generation == b.generation && removal == b.removal &&
                   lo.type == b.lo.type && lo.i == b.lo.i && hi.type == b.hi.type && hi.i == b.hi.i && mod == b.mod &&
                   source == b.source && target_life == b.target_life;
        }
    };
    struct Span {
        uint32_t component = 0;
        size_t offset = 0;
        std::vector<uint8_t> before, after;
    };
    struct Guard {
        uint32_t component = 0;
        size_t offset = 0;
        std::vector<uint8_t> bytes;
    };
    struct Record {
        uint64_t epoch = 0, session = 0, revision = 0, writes = 1;
        KilnGateKey key{};
        Lifetime source_life{}, before_life{}, after_life{}, guard_life{};
        uint32_t before_id = 0, after_id = 0, guard_id = 0, actual_before_id = 0;
        KilnHandle claim = 0, cause_claim = 0;
        KilnOwner owner = 0;
        uint32_t generation = 0, cause_event = 0;
        std::string mod, source, terminal, cause_mod, cause_source;
        bool active = true, selection = false;
        std::vector<Span> spans, actual;
        std::vector<Guard> guards;
    };
    struct Cell {
        uint64_t epoch = 0, session = 0, hold_revision = 0, committed = 0;
        KilnGateKey key{};
        Lifetime source_life{};
        bool valid = true, busy = false, timer_owned = false;
        uint32_t timer_target = 0;
        Lifetime timer_life{};
        std::vector<Claim> desired;
        std::map<std::string, uint64_t> once_revision;
        std::vector<Record> records;
        std::vector<Guard> timer_guards;
    };

  public:
    struct Work {
        Backend *self = nullptr;
        KilnGateKey key{};
        KilnContentValue value{}, expected{};
        uint64_t epoch = 0, session = 0, revision = 0, holds_revision = 0, once_revision = 0;
        uint32_t event = 0, flags = 0, removal = 0, generation = 0, bind = 0;
        KilnOwner owner = 0;
        KilnHandle claim = 0;
        std::string mod, source, reason;
        std::vector<Claim> holds, applied_holds;
        std::shared_ptr<Cell> cell;
        Lifetime source_life{}, target_life{}, before_life{}, after_life{};
        uint32_t before_id = 0, after_id = 0;
        std::vector<uint8_t> before_a, after_a, before_b, after_b;
        std::vector<Guard> decision_guards;
        bool prepared = false, reserved = false;
        uint32_t failure = KILN_GATE_REFUSED;
        gateframe::FrameFieldDoneFn done = nullptr;
        void *ctx = nullptr;
        using EditFn = void (*)(uint8_t *, uint32_t, uint8_t *, uint32_t, void *);
        // Internal codec-only edits use the same span recorder (the host test supplies a synthetic forgotten slot).
        EditFn extra_edit = nullptr;
        void *extra_user = nullptr;
    };
    explicit Backend(Host host) : h_(host) {}
    gateframe::FrameFieldOps ops() {
        gateframe::FrameFieldOps o{};
        o.field = gateframe::kAiTarget, o.user = this;
        o.read = [](void *u, const KilnGateKey *k, KilnContentValue *out) { return me(u)->read(k, out); };
        o.prepare = [](void *u, const KilnGateKey *k, const KilnGateBindWrite *w, const KilnGateBindEffect *e,
                       void **work, KilnGateResult *out) { return me(u)->prepare(k, w, e, work, out); };
        o.submit = [](void *u, void *p, gateframe::FrameFieldDoneFn done, void *ctx) {
            return me(u)->submit(*static_cast<Work *>(p), done, ctx);
        };
        o.write_now = [](void *u, void *p, KilnGateResult *out) {
            return me(u)->write_now(*static_cast<Work *>(p), out);
        };
        o.destroy = [](void *, void *p) { delete static_cast<Work *>(p); };
        o.world_changing = [](void *u) { me(u)->epoch_.fetch_add(1, std::memory_order_acq_rel); };
        o.journal_json = [](void *u, const KilnGateKey *k, char *buf, size_t cap, size_t *n) -> KilnResult {
            const std::string text = me(u)->journal(*k);
            if (n)
                *n = text.size();
            if (cap && buf)
                std::snprintf(buf, cap, "%s", text.c_str());
            return cap > text.size() && buf ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
        };
        return o;
    }
    size_t record_count(const KilnGateKey &key) const {
        std::lock_guard l(mu_);
        size_t n = 0;
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (current(*c, key))
                for (const auto &r : c->records)
                    n += r.active;
        }
        return n;
    }

  private:
    using Id = std::tuple<uint64_t, uint64_t, uint64_t, uint64_t>;
    Host h_;
    std::atomic<uint64_t> epoch_{1};
    mutable std::mutex mu_;
    uint64_t revision_ = 0;
    std::map<Id, std::shared_ptr<Cell>> cells_;
    static Backend *me(void *p) { return static_cast<Backend *>(p); }
    static KilnContentValue value(uint32_t id) {
        KilnContentValue v{};
        v.type = KILN_CV_INT, v.i = id;
        return v;
    }
    static std::string text(KilnStr s) { return s.len && s.ptr ? std::string(s.ptr, s.len) : std::string(); }
    static void refuse(KilnGateResult *out, uint32_t outcome, const std::string &reason) {
        out->outcome = outcome;
        std::snprintf(out->reason, sizeof out->reason, "%s", reason.c_str());
    }
    Lifetime life(uint32_t id) const { return id && h_.lifetime ? h_.lifetime(h_.user, id) : Lifetime{}; }
    bool alive(const Lifetime &saved, uint32_t id) const {
        return !saved.known || (saved.generation != 0 && saved == life(id));
    }
    bool current(const Cell &c, const KilnGateKey &k) const {
        return c.valid && c.epoch == epoch_.load(std::memory_order_acquire) && c.key.a == k.a && c.key.b == k.b;
    }
    bool ready(std::string *why) const {
        if (!h_.declaration || h_.declaration(h_.user, why) != KILN_OK) {
            if (why->empty())
                *why = gateframe::AiTargetDeclaration::refusal(KILN_ERR_UNAVAILABLE);
            return false;
        }
        if (!h_.state || h_.state(h_.user, kSelected) != KILN_WORLD_WRITES_READY ||
            h_.state(h_.user, kAggro) != KILN_WORLD_WRITES_READY) {
            *why = "gate:unmapped: ai.target: both SelectedTargets and DynamicAggro must be READY for tracked writes";
            return false;
        }
        return true;
    }
    KilnResult read(const KilnGateKey *k, KilnContentValue *out) {
        if (!k || !out || k->kind != KILN_GATE_KEY_ENTITY || !k->a || k->a > UINT32_MAX)
            return KILN_ERR_INVALID_ARGUMENT;
        const auto stamp = life(static_cast<uint32_t>(k->a));
        if (stamp.known && (!stamp.generation || (k->b && k->b <= UINT32_MAX && k->b != stamp.generation)))
            return KILN_ERR_NOT_FOUND;
        uint32_t n = 0;
        const uint8_t *p = h_.component ? h_.component(h_.user, static_cast<uint32_t>(k->a), kSelected, &n) : nullptr;
        if (!p || n != aitarget::kSelectedTargetsSize)
            return KILN_ERR_NOT_FOUND;
        *out = value(aitarget::selected(p, n));
        return KILN_OK;
    }
    KilnResult prepare(const KilnGateKey *k, const KilnGateBindWrite *write, const KilnGateBindEffect *effect,
                       void **work, KilnGateResult *out) {
        if (!k || !write || !work || !out || !effect || effect->size < sizeof *effect ||
            (effect->hold_count && !effect->holds))
            return KILN_ERR_INVALID_ARGUMENT;
        *work = nullptr;
        const uint64_t epoch = epoch_.load(std::memory_order_acquire);
        // These events are legal at a world boundary: do not query components, availability or lifetimes.
        if ((effect->flags & KILN_GATE_EFFECT_F_NO_MEMORY) || effect->event == KILN_GATE_EFFECT_KEY_GONE ||
            effect->event == KILN_GATE_EFFECT_WORLD_END) {
            std::lock_guard l(mu_);
            for (auto &[id, c] : cells_) {
                (void)id;
                if (c->key.a == k->a && c->key.b == k->b && c->session == effect->session) {
                    c->valid = false;
                    c->records.clear();
                    c->timer_guards.clear();
                    c->timer_owned = false;
                    c->desired.clear();
                }
            }
            out->outcome = KILN_GATE_APPLIED;
            return KILN_OK;
        }
        if (k->kind != KILN_GATE_KEY_ENTITY || !k->a || k->a > UINT32_MAX || write->value.type != KILN_CV_INT ||
            write->value.i < 0 || static_cast<uint64_t>(write->value.i) > UINT32_MAX) {
            refuse(out, KILN_GATE_REFUSED, "gate:not_exact: ai.target takes an integer entity id in 0..4294967295");
            return KILN_OK;
        }
        std::string why;
        if (!ready(&why)) {
            refuse(out, KILN_GATE_REFUSED, why);
            return KILN_OK;
        }
        auto w = std::make_unique<Work>();
        w->self = this;
        w->key = *k;
        w->value = write->value;
        w->expected = effect->expected;
        w->epoch = epoch;
        w->session = effect->session;
        w->event = effect->event;
        w->flags = effect->flags;
        w->claim = effect->claim;
        w->bind = write->bind;
        w->removal = write->removal;
        w->owner = write->owner;
        w->generation = write->generation;
        w->mod = text(effect->mod);
        w->source = text(write->source);
        w->source_life = life(static_cast<uint32_t>(k->a));
        w->target_life = life(static_cast<uint32_t>(write->value.i));
        if (w->source_life.known &&
            (!w->source_life.generation || (k->b && k->b <= UINT32_MAX && k->b != w->source_life.generation))) {
            refuse(out, KILN_GATE_DROPPED, "gate:stale_key: ai.target source lifetime changed");
            return KILN_OK;
        }
        if ((w->event == KILN_GATE_EFFECT_END_HOLD || w->event == KILN_GATE_EFFECT_END_ONCE) &&
            (w->flags & KILN_GATE_EFFECT_F_WRITE_SCALAR)) {
            uint32_t n = 0;
            const uint8_t *p = h_.component ? h_.component(h_.user, static_cast<uint32_t>(k->a), kSelected, &n) : nullptr;
            if (!p || n != aitarget::kSelectedTargetsSize) {
                refuse(out, KILN_GATE_DROPPED, "gate:stale_key: ai.target removal selection is unavailable");
                return KILN_OK;
            }
            selection_guards(w->decision_guards, std::vector<uint8_t>(p, p + n));
        }
        for (uint32_t i = 0; i < effect->hold_count; ++i) {
            const auto &h = effect->holds[i];
            w->holds.push_back({h.handle, h.owner, h.generation, h.removal, h.lo, h.hi, text(h.mod), text(h.source),
                                life(static_cast<uint32_t>(h.lo.i))});
        }
        {
            std::lock_guard l(mu_);
            std::erase_if(cells_, [epoch](const auto &x) { return x.second->epoch != epoch; });
            auto &c = cells_[Id{epoch, effect->session, k->a, k->b}];
            if (c && c->source_life.known && c->source_life != w->source_life)
                c->valid = false;
            if (!c || !c->valid) {
                c = std::make_shared<Cell>();
                c->epoch = epoch;
                c->session = effect->session;
                c->key = *k;
                c->source_life = w->source_life;
            }
            w->cell = c;
            w->revision = ++revision_;
            // A pin names the destination it acquired, not whichever entity later inherits that numeric id.
            // Same-mod replacement/reload transfers this dependency together with the physical preference claim.
            for (auto &h : w->holds)
                for (const auto &old : c->desired)
                    if (old.mod == h.mod && old.lo.i == h.lo.i && old.target_life.known)
                        h.target_life = old.target_life;
            if (!w->holds.empty() && w->value.i == w->holds.back().lo.i)
                w->target_life = w->holds.back().target_life;
            if (c->desired != w->holds) {
                c->desired = w->holds;
                ++c->hold_revision;
            }
            w->holds_revision = c->hold_revision;
            if (w->event == KILN_GATE_EFFECT_END_ONCE)
                ++c->once_revision[w->mod];
            w->once_revision = c->once_revision[w->mod];
            if (w->event == KILN_GATE_EFFECT_REPLACE_HOLD) {
                for (auto &r : c->records)
                    if (r.active && r.claim == w->claim && r.mod == w->mod)
                        for (const auto &h : w->holds)
                            if (h.mod == w->mod)
                                r.claim = h.handle, r.owner = h.owner, r.generation = h.generation;
                out->outcome = KILN_GATE_APPLIED;
                return KILN_OK;
            }
        }
        *work = w.release();
        return KILN_OK;
    }
    bool reserve(Work &w) {
        std::lock_guard l(mu_);
        if (w.cell->busy)
            return false;
        w.cell->busy = true;
        w.reserved = true;
        return true;
    }
    void unreserve(Work &w) {
        std::lock_guard l(mu_);
        if (w.reserved)
            w.cell->busy = false, w.reserved = false;
    }
    KilnResult submit(Work &w, gateframe::FrameFieldDoneFn done, void *ctx) {
        if (!h_.submit)
            return KILN_ERR_UNAVAILABLE;
        // Receipt ordering, not a second queue or a new quota: the shared frame backlog retries this after Pre.
        if (!reserve(w))
            return KILN_ERR_BUFFER_TOO_SMALL;
        w.done = done;
        w.ctx = ctx;
        uint64_t ticket = 0;
        const auto rc =
            h_.submit(h_.user, static_cast<uint32_t>(w.key.a), kSelected, kAggro, &change, &completed, &w, &ticket);
        if (rc != KILN_OK)
            unreserve(w);
        return rc;
    }
    bool write_now(Work &w, KilnGateResult *out) {
        if (!h_.write_now || !reserve(w))
            return false;
        uint32_t status = KILN_WORLD_WRITE_DROPPED;
        if (!h_.write_now(h_.user, static_cast<uint32_t>(w.key.a), kSelected, kAggro, &change, &w, &status)) {
            unreserve(w);
            return false;
        }
        finish(w, status, out);
        unreserve(w);
        return true;
    }
    static const std::vector<uint8_t> &bytes(uint32_t component, const std::vector<uint8_t> &a,
                                             const std::vector<uint8_t> &b) {
        return component == kSelected ? a : b;
    }
    static std::vector<Span> differences(uint32_t component, const std::vector<uint8_t> &before,
                                         const std::vector<uint8_t> &after) {
        std::vector<Span> out;
        for (size_t i = 0; i < before.size();) {
            if (before[i] == after[i]) {
                ++i;
                continue;
            }
            const size_t start = i++;
            while (i < before.size() && before[i] != after[i])
                ++i;
            out.push_back({component,
                           start,
                           {before.begin() + start, before.begin() + i},
                           {after.begin() + start, after.begin() + i}});
        }
        return out;
    }
    static void add_guard(std::vector<Guard> &guards, uint32_t comp, size_t offset, size_t n,
                          const std::vector<uint8_t> &data) {
        if (std::any_of(guards.begin(), guards.end(), [&](const Guard &g) {
                return g.component == comp && g.offset == offset && g.bytes.size() == n;
            }))
            return;
        guards.push_back({comp, offset, {data.begin() + offset, data.begin() + offset + n}});
    }
    static void selection_guards(std::vector<Guard> &g, const std::vector<uint8_t> &a) {
        add_guard(g, kSelected, aitarget::kTargetInfoEntityIdOffset, 4, a);
        add_guard(g, kSelected, aitarget::kTargetInfoChangeCounterOffset, 2, a);
        add_guard(g, kSelected, aitarget::kTargetInfoFlagsOffset, 1, a);
    }
    static bool guards_match(const std::vector<Guard> &guards, const std::vector<uint8_t> &a,
                             const std::vector<uint8_t> &b) {
        for (const auto &g : guards) {
            const auto &data = bytes(g.component, a, b);
            if (g.offset + g.bytes.size() > data.size() ||
                !std::equal(g.bytes.begin(), g.bytes.end(), data.begin() + g.offset))
                return false;
        }
        return true;
    }
    static void rebase(std::vector<Guard> &guards, const std::vector<uint8_t> &a, const std::vector<uint8_t> &b) {
        for (auto &g : guards) {
            const auto &data = bytes(g.component, a, b);
            std::copy_n(data.begin() + g.offset, g.bytes.size(), g.bytes.begin());
        }
    }
    static bool selection_span(const Span &s) {
        if (s.component != kSelected)
            return false;
        const auto overlaps = [&](size_t at, size_t n) { return s.offset < at + n && at < s.offset + s.before.size(); };
        return overlaps(aitarget::kTargetInfoEntityIdOffset, 4) ||
               overlaps(aitarget::kTargetInfoChangeCounterOffset, 2) || overlaps(aitarget::kTargetInfoFlagsOffset, 1);
    }
    static bool timer_span(const Span &s) {
        return s.component == kAggro && s.offset < aitarget::kSwitchTimerOffset + 8 &&
               aitarget::kSwitchTimerOffset < s.offset + s.before.size();
    }
    static bool ending(const Work &w, const Record &r) {
        return r.active && ((w.event == KILN_GATE_EFFECT_END_HOLD && r.claim == w.claim) ||
                            (w.event == KILN_GATE_EFFECT_END_ONCE && !r.claim && r.mod == w.mod));
    }
    bool fail(Work &w, uint32_t outcome, const char *why) {
        w.failure = outcome;
        w.reason = why;
        return false;
    }
    bool mutate(Work &w, uint8_t *a, uint32_t an, uint8_t *b, uint32_t bn) {
        std::lock_guard l(mu_);
        if (!current(*w.cell, w.key) || w.epoch != epoch_.load() ||
            !alive(w.source_life, static_cast<uint32_t>(w.key.a)))
            return fail(w, KILN_GATE_DROPPED, "gate:stale_key: ai.target source/world lifetime changed");
        if (w.event == KILN_GATE_EFFECT_APPLY && ((!w.holds.empty() && w.holds_revision != w.cell->hold_revision) ||
                                                  w.once_revision != w.cell->once_revision[w.mod]))
            return fail(w, KILN_GATE_DROPPED, "gate:stale_key: superseded ai.target application");
        std::string why;
        if (!ready(&why)) {
            w.reason = why;
            w.failure = KILN_GATE_REFUSED;
            return false;
        }
        if (an != aitarget::kSelectedTargetsSize || bn != aitarget::kDynamicAggroSize)
            return fail(w, KILN_GATE_REFUSED, "gate:unmapped: ai.target component sizes do not match this build");
        w.before_a.assign(a, a + an);
        w.before_b.assign(b, b + bn);
        w.before_id = aitarget::selected(a, an);
        w.before_life = life(w.before_id);
        w.applied_holds = w.holds_revision == w.cell->hold_revision ? w.holds : w.cell->desired;
        const bool cleanup = w.event == KILN_GATE_EFFECT_END_HOLD || w.event == KILN_GATE_EFFECT_END_ONCE;
        const bool keep = w.removal == KILN_GATE_REMOVAL_KEEP;
        // Record guards follow legitimate Gate transitions. A queued removal decision does not: preserve its own
        // selection dependencies, including the counter, so a later owner's transition back to the same id is not ABA.
        if (cleanup && (w.flags & KILN_GATE_EFFECT_F_WRITE_SCALAR) &&
            (w.expected.type != KILN_CV_INT || w.expected.i != w.before_id ||
             !guards_match(w.decision_guards, w.before_a, w.before_b)))
            return fail(w, KILN_GATE_REFUSED, "gate:drifted: ai.target scalar removal decision was superseded");
        bool owned_selection = false;
        if (cleanup) {
            for (const auto &r : w.cell->records)
                if (ending(w, r) && !keep) {
                    if (!guards_match(r.guards, w.before_a, w.before_b) ||
                        (r.guard_life.known && r.guard_life != w.before_life))
                        return fail(w, KILN_GATE_REFUSED, "gate:drifted: ai.target owned span or dependency changed");
                    owned_selection |= r.selection;
                }
            if (w.cell->timer_owned && (w.applied_holds.empty() || (w.flags & KILN_GATE_EFFECT_F_WRITE_SCALAR))) {
                if (!guards_match(w.cell->timer_guards, w.before_a, w.before_b) ||
                    (w.cell->timer_life.known && w.cell->timer_life != w.before_life))
                    return fail(w, KILN_GATE_REFUSED, "gate:drifted: ai.target preference timer or dependency changed");
                owned_selection = true;
            }
        }
        uint32_t target = static_cast<uint32_t>(w.value.i);
        bool scalar = (w.flags & KILN_GATE_EFFECT_F_WRITE_SCALAR) != 0;
        if (w.event == KILN_GATE_EFFECT_APPLY && !w.holds.empty())
            target = static_cast<uint32_t>(w.holds.back().lo.i), scalar = true;
        if (cleanup && w.holds_revision != w.cell->hold_revision)
            scalar = false;
        if (cleanup && !owned_selection)
            scalar = false;
        Lifetime expected_life = w.target_life;
        if (cleanup && scalar) {
            // Prefer the departing owner's original dependency; an id reopened at removal is not the old destination.
            bool found = false;
            for (auto it = w.cell->records.rbegin(); it != w.cell->records.rend(); ++it)
                if (it->mod == w.mod && it->before_id == target && it->before_life.known) {
                    expected_life = it->before_life;
                    found = true;
                    break;
                }
            if (!found)
                for (auto it = w.cell->records.rbegin(); it != w.cell->records.rend(); ++it) {
                    if (it->before_id == target && it->before_life.known) {
                        expected_life = it->before_life;
                        break;
                    }
                    if (it->after_id == target && it->after_life.known) {
                        expected_life = it->after_life;
                        break;
                    }
                }
        }
        if (scalar && !alive(expected_life, target))
            return fail(w, KILN_GATE_DROPPED, "gate:stale_key: ai.target destination lifetime changed");
        if (cleanup && !keep)
            for (auto it = w.cell->records.rbegin(); it != w.cell->records.rend(); ++it)
                if (ending(w, *it))
                    for (const auto &s : it->spans) {
                        if (selection_span(s) || timer_span(s))
                            continue;
                        uint8_t *dst = s.component == kSelected ? a : b;
                        for (size_t byte = 0; byte < s.before.size(); ++byte) {
                            const size_t offset = s.offset + byte;
                            const bool covered =
                                std::any_of(w.cell->records.begin(), w.cell->records.end(), [&](const Record &later) {
                                    return later.active && !ending(w, later) && later.revision > it->revision &&
                                           std::any_of(later.spans.begin(), later.spans.end(), [&](const Span &layer) {
                                               return layer.component == s.component && layer.offset <= offset &&
                                                      offset < layer.offset + layer.before.size();
                                           });
                                });
                            if (!covered)
                                dst[offset] = s.before[byte];
                        }
                    }
        if (scalar && target != w.before_id)
            aitarget::select(a, an, target);
        if (!w.applied_holds.empty())
            aitarget::prefer_arm(b, bn);
        else if (cleanup && w.cell->timer_owned)
            aitarget::prefer_disarm(b, bn);
        if (w.extra_edit)
            w.extra_edit(a, an, b, bn, w.extra_user);
        w.after_a.assign(a, a + an);
        w.after_b.assign(b, b + bn);
        w.after_id = aitarget::selected(a, an);
        w.after_life = life(w.after_id);
        w.prepared = true;
        return true;
    }
    static bool change(uint8_t *a, uint32_t an, uint8_t *b, uint32_t bn, void *u) {
        auto &w = *static_cast<Work *>(u);
        return w.self->mutate(w, a, an, b, bn);
    }
    static std::vector<Span> merged(const std::vector<Span> &old, const std::vector<Span> &next,
                                    const std::vector<uint8_t> &a, const std::vector<uint8_t> &b) {
        std::map<std::pair<uint32_t, size_t>, uint8_t> basis;
        for (const auto *spans : {&next, &old})
            for (const auto &s : *spans)
                for (size_t i = 0; i < s.before.size(); ++i)
                    basis[{s.component, s.offset + i}] = s.before[i];
        std::vector<Span> out;
        for (const auto &[at, byte] : basis) {
            if (out.empty() || out.back().component != at.first ||
                out.back().offset + out.back().before.size() != at.second)
                out.push_back({at.first, at.second, {}, {}});
            out.back().before.push_back(byte);
            out.back().after.push_back(bytes(at.first, a, b)[at.second]);
        }
        return out;
    }
    void promote(Work &w) {
        std::lock_guard l(mu_);
        auto &c = *w.cell;
        if (!current(c, w.key) || w.revision < c.committed || !alive(w.source_life, static_cast<uint32_t>(w.key.a)))
            return;
        c.committed = w.revision;
        for (auto &r : c.records)
            if (r.active) {
                if (guards_match(r.guards, w.before_a, w.before_b) &&
                    (!r.guard_life.known || r.guard_life == w.before_life)) {
                    rebase(r.guards, w.after_a, w.after_b);
                    r.guard_id = w.after_id;
                    r.guard_life = w.after_life;
                } else
                    r.active = false, r.terminal = "drifted";
            }
        if (c.timer_owned && !guards_match(c.timer_guards, w.before_a, w.before_b))
            c.timer_owned = false;
        if (c.timer_owned)
            rebase(c.timer_guards, w.after_a, w.after_b), c.timer_target = w.after_id, c.timer_life = w.after_life;
        const bool cleanup = w.event == KILN_GATE_EFFECT_END_HOLD || w.event == KILN_GATE_EFFECT_END_ONCE;
        if (cleanup && w.removal != KILN_GATE_REMOVAL_KEEP) {
            // A nonwinning span layer can leave without overwriting a later owner. That owner inherits its basis,
            // so its eventual removal unwinds to the data beneath the departed layer, not the departed result.
            for (const auto &removed : c.records)
                if (ending(w, removed))
                    for (auto &later : c.records)
                        if (later.active && !ending(w, later) && later.revision > removed.revision)
                            for (auto &span : later.spans) {
                                if (selection_span(span) || timer_span(span))
                                    continue;
                                for (const auto &base : removed.spans) {
                                    if (base.component != span.component)
                                        continue;
                                    const size_t lo = std::max(base.offset, span.offset);
                                    const size_t hi =
                                        std::min(base.offset + base.before.size(), span.offset + span.before.size());
                                    for (size_t byte = lo; byte < hi; ++byte)
                                        span.before[byte - span.offset] = base.before[byte - base.offset];
                                }
                            }
        }
        if (cleanup)
            for (auto &r : c.records)
                if (ending(w, r))
                    r.active = false, r.terminal = w.removal == KILN_GATE_REMOVAL_KEEP ? "kept" : "released";
        auto spans = differences(kSelected, w.before_a, w.after_a);
        auto aggro = differences(kAggro, w.before_b, w.after_b);
        spans.insert(spans.end(), aggro.begin(), aggro.end());
        std::string mod = w.mod, source = w.source;
        KilnHandle claim = 0;
        KilnOwner owner = w.owner;
        uint32_t generation = w.generation;
        if (!w.applied_holds.empty()) {
            const auto &h = w.applied_holds.back();
            mod = h.mod;
            source = h.source;
            claim = h.handle;
            owner = h.owner;
            generation = h.generation;
            for (const auto &desired : c.desired)
                if (desired.mod == mod)
                    claim = desired.handle, owner = desired.owner, generation = desired.generation;
        }
        // Cleanup edits have evidence too, but are terminal, not another live layer of the departing owner.
        if (!spans.empty()) {
            auto prior = std::find_if(c.records.begin(), c.records.end(), [&](const Record &r) {
                return !cleanup && (r.active || r.terminal == "drifted") && r.mod == mod && r.claim == claim;
            });
            Record r;
            if (prior != c.records.end() && prior->active)
                r = *prior;
            else {
                r.epoch = w.epoch;
                r.session = w.session;
                r.key = w.key;
                r.source_life = w.source_life;
                r.before_id = w.before_id;
                r.before_life = w.before_life;
                if (prior != c.records.end()) {
                    r.writes = prior->writes;
                    // Core ONCE rows retain their original scalar base. Holds instead rebase over each game change.
                    if (!claim)
                        r.before_id = prior->before_id, r.before_life = prior->before_life;
                }
            }
            r.revision = w.revision;
            r.mod = mod;
            r.source = source;
            r.claim = claim;
            r.owner = owner;
            r.generation = generation;
            // Physical ownership may belong to a remaining winner; the causal request is still the departing mod.
            r.cause_mod = w.mod;
            r.cause_source = w.source;
            r.cause_event = w.event;
            r.cause_claim = w.claim                                             ? w.claim
                            : w.bind == KILN_GATE_BIND_HOLD && !w.holds.empty() ? w.holds.back().handle
                                                                                : 0;
            r.actual_before_id = w.before_id;
            r.after_id = w.after_id;
            r.after_life = w.after_life;
            r.guard_id = w.after_id;
            r.guard_life = w.after_life;
            r.selection |= w.before_id != w.after_id;
            r.spans = merged(r.spans, spans, w.after_a, w.after_b);
            r.actual = spans;
            for (const auto &s : r.spans)
                add_guard(r.guards, s.component, s.offset, s.after.size(), bytes(s.component, w.after_a, w.after_b));
            selection_guards(r.guards, w.after_a);
            // Slot effects depend on slot identity and query time, including bytes which happened not to change.
            for (size_t slot = 0; slot < aitarget::kTargetCount; ++slot)
                for (const auto &s : spans) {
                    const size_t start = aitarget::kTargetsOffset + slot * aitarget::kTargetStride;
                    const size_t query = aitarget::kPathQueriesOffset + slot * aitarget::kPathQueryStride +
                                         aitarget::kPathNextCheckTimeOffset;
                    if (s.component == kAggro &&
                        ((s.offset < start + aitarget::kTargetStride && start < s.offset + s.after.size()) ||
                         (s.offset < query + 8 && query < s.offset + s.after.size()))) {
                        add_guard(r.guards, kAggro, start + aitarget::kTargetEntityIdOffset, 4, w.after_b);
                        add_guard(r.guards, kAggro, query, 8, w.after_b);
                    }
                }
            r.active = !cleanup;
            r.terminal = cleanup ? (w.removal == KILN_GATE_REMOVAL_KEEP ? "kept" : "released") : std::string();
            if (prior != c.records.end()) {
                ++r.writes;
                *prior = std::move(r);
            } else
                c.records.push_back(std::move(r));
        }
        if (!w.applied_holds.empty()) {
            c.timer_owned = true;
            c.timer_guards.clear();
            selection_guards(c.timer_guards, w.after_a);
            add_guard(c.timer_guards, kAggro, aitarget::kSwitchTimerOffset, 8, w.after_b);
            add_guard(c.timer_guards, kAggro, aitarget::kAllowTargetSwitchesOffset, 1, w.after_b);
            c.timer_target = w.after_id;
            c.timer_life = w.after_life;
        } else if (cleanup)
            c.timer_owned = false, c.timer_guards.clear();
    }
    void finish(Work &w, uint32_t status, KilnGateResult *out) {
        out->size = sizeof *out;
        const bool success = w.prepared && (status == KILN_WORLD_WRITE_DONE || status == KILN_WORLD_WRITE_UNCHANGED);
        if (success) {
            promote(w);
            out->outcome = KILN_GATE_APPLIED;
            out->before = value(w.before_id);
            out->after = value(w.after_id);
            out->reason[0] = 0;
        } else {
            const uint32_t outcome = !w.reason.empty() ? w.failure
                                     : status == KILN_WORLD_WRITE_NO_COMPONENT || status == KILN_WORLD_WRITE_DROPPED
                                         ? KILN_GATE_DROPPED
                                         : KILN_GATE_REFUSED;
            refuse(out, outcome,
                   w.reason.empty()
                       ? "gate:refused: ai.target pair did not commit (status " + std::to_string(status) + ")"
                       : w.reason);
        }
    }
    static void KILN_CALL completed(const KilnWorldWriteResult *result, void *u) {
        auto &w = *static_cast<Work *>(u);
        auto *self = w.self;
        KilnGateResult out{};
        self->finish(w, result ? result->status : uint32_t{KILN_WORLD_WRITE_DROPPED}, &out);
        self->unreserve(w);
        const auto done = w.done;
        void *ctx = w.ctx;
        done(&out, ctx); // callback destroys Work
    }
    static std::string quote(const std::string &s) {
        std::string out = "\"";
        for (unsigned char c : s) {
            if (c == '\"' || c == '\\')
                out += '\\';
            if (c >= 0x20)
                out += static_cast<char>(c);
        }
        return out + '\"';
    }
    static std::string hex(const std::vector<uint8_t> &data) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        for (uint8_t b : data) {
            out += digits[b >> 4];
            out += digits[b & 15];
        }
        return out;
    }
    static std::string life_json(const Lifetime &life) {
        return "{\"known\":" + std::string(life.known ? "true" : "false") +
               ",\"generation\":" + std::to_string(life.generation) + ",\"session\":" + std::to_string(life.session) +
               ",\"serial\":" + std::to_string(life.serial) + "}";
    }
    std::string journal(const KilnGateKey &key) const {
        std::lock_guard l(mu_);
        std::string out = "{\"epoch\":" + std::to_string(epoch_.load()) + ",\"records\":[";
        bool first = true;
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (!current(*c, key))
                continue;
            for (const auto &r : c->records) {
                if (!first)
                    out += ',';
                first = false;
                out += "{\"revision\":" + std::to_string(r.revision) + ",\"epoch\":" + std::to_string(r.epoch) +
                       ",\"session\":" + std::to_string(r.session) + ",\"source\":" + std::to_string(r.key.a) +
                       ",\"sourceKey\":" + std::to_string(r.key.b) + ",\"sourceLifetime\":" + life_json(r.source_life) +
                       ",\"mod\":" + quote(r.mod) + ",\"claim\":" + std::to_string(r.claim) +
                       ",\"owner\":" + std::to_string(r.owner) + ",\"generation\":" + std::to_string(r.generation) +
                       ",\"label\":" + quote(r.source) + ",\"causeMod\":" + quote(r.cause_mod) +
                       ",\"causeClaim\":" + std::to_string(r.cause_claim) +
                       ",\"causeEvent\":" + std::to_string(r.cause_event) + ",\"causeLabel\":" + quote(r.cause_source) +
                       ",\"writes\":" + std::to_string(r.writes) + ",\"active\":" + (r.active ? "true" : "false") +
                       ",\"terminal\":" + quote(r.terminal) + ",\"before\":" + std::to_string(r.before_id) +
                       ",\"actualBefore\":" + std::to_string(r.actual_before_id) +
                       ",\"after\":" + std::to_string(r.after_id) +
                       ",\"destinationLifetime\":" + life_json(r.after_life) +
                       ",\"beforeLifetime\":" + life_json(r.before_life) + ",\"spans\":[";
                bool fs = true;
                for (const auto &s : r.actual) {
                    if (!fs)
                        out += ',';
                    fs = false;
                    out += "{\"component\":" + std::to_string(s.component) + ",\"offset\":" + std::to_string(s.offset) +
                           ",\"before\":" + quote(hex(s.before)) + ",\"after\":" + quote(hex(s.after)) + "}";
                }
                out += "],\"dependencies\":[";
                fs = true;
                for (const auto &g : r.guards) {
                    if (!fs)
                        out += ',';
                    fs = false;
                    out += "{\"component\":" + std::to_string(g.component) + ",\"offset\":" + std::to_string(g.offset) +
                           ",\"expected\":" + quote(hex(g.bytes)) + "}";
                }
                out += "]}";
            }
        }
        out += "],\"claims\":[";
        first = true;
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (!current(*c, key))
                continue;
            for (const auto &h : c->desired) {
                if (!first)
                    out += ',';
                first = false;
                out += "{\"claim\":" + std::to_string(h.handle) + ",\"mod\":" + quote(h.mod) +
                       ",\"owner\":" + std::to_string(h.owner) + "}";
            }
        }
        out += "],\"timers\":[";
        first = true;
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (!current(*c, key))
                continue;
            if (!first)
                out += ',';
            first = false;
            out += "{\"epoch\":" + std::to_string(c->epoch) + ",\"session\":" + std::to_string(c->session) +
                   ",\"source\":" + std::to_string(c->key.a) + ",\"sourceLifetime\":" + life_json(c->source_life) +
                   ",\"target\":" + std::to_string(c->timer_target) +
                   ",\"owned\":" + std::string(c->timer_owned ? "true" : "false") +
                   ",\"revision\":" + std::to_string(c->committed) +
                   ",\"destinationLifetime\":" + life_json(c->timer_life) + ",\"dependencies\":[";
            bool fg = true;
            for (const auto &g : c->timer_guards) {
                if (!fg)
                    out += ',';
                fg = false;
                out += "{\"component\":" + std::to_string(g.component) + ",\"offset\":" + std::to_string(g.offset) +
                       ",\"expected\":" + quote(hex(g.bytes)) + "}";
            }
            out += "]}";
        }
        return out + "]}";
    }
};
} // namespace kw::gatetarget
