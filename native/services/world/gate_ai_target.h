// SPDX-License-Identifier: MIT
// gate: binder ai.target (frame[e:<id>].ai.target, registered by gate_frame.h: owned scalar and coordinated pair work of
// the Gate's writes and holds, and the binder-internal forget and preference operations of kiln.combat's shelter and
// kiln.creatures' PreferTarget through kiln.internal.world.aitarget; mapped from static analysis, unproven in a real game).
// The component layout is the running build's (ai_target_layout.h: the game's reflection by name, every field it writes
// checked); without one every operation is refused with the reason (ready()), never written by a compiled-in offset.
#pragma once
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#include "ai_target_codec.h"
#include "gate_frame.h"
#include "kiln_world_aitarget_internal.h"
#include "services/kiln_caps.h"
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
    bool (*held)(void *) = nullptr;
    const uint8_t *(*component)(void *, uint32_t, uint32_t, uint32_t *) = nullptr;
    Lifetime (*lifetime)(void *, uint32_t) = nullptr;
    KilnResult (*declaration)(void *, std::string *) = nullptr;
    uint32_t (*state)(void *, uint32_t) = nullptr;
    KilnResult (*submit)(void *, uint32_t, uint32_t, uint32_t, WritePairChangeFn, KilnWorldWriteFn, void *,
                         uint64_t *) = nullptr;
    bool (*write_now)(void *, uint32_t, uint32_t, uint32_t, WritePairChangeFn, void *, uint32_t *) = nullptr;
    // Kiln's own writers (kiln.internal.world.aitarget): an internal operation's applied change, told to the Gate as a
    // ONCE note of frame[e:<entity>].ai.target under `owner` (removal KEEP: the writer's service ends its claims itself),
    // and an owner's mod id for the effect journal. Both optional (none: nothing told, the owner's number).
    void (*note)(void *, KilnOwner owner, uint32_t entity, uint32_t before, uint32_t after, const std::string &source) =
        nullptr;
    std::string (*mod_of)(void *, KilnOwner owner) = nullptr;
    static Lifetime observed(const KilnObjectRef &ref, uint64_t serial) {
        return Lifetime{true, ref.generation, ref.session, serial};
    }
    // An entity kiln.world's verified reads opened: alive. The game's record gives an id's first generation as 0 (a fresh
    // creature on server 26430253), while a Lifetime's generation 0 means gone; so 0 is 1 here, as the frame binder's keys
    // name it (gate_frame.cpp f_generation: frame[e:<id>.1]). Without this every forget and preference of such a creature
    // was refused NOT_FOUND wherever the reads are on (server 26430253's lab, 0.2.0-dev.32.4).
    static Lifetime opened(const KilnObjectRef &ref, uint64_t serial) {
        return Lifetime{true, ref.generation ? ref.generation : 1u, ref.session, serial};
    }
    static Host production() {
        Host h;
        h.held = [](void *) {
            const auto *caps = g_api ? static_cast<const KilnCapsApi *>(g_api->service(kstr(KILN_CAPS_SERVICE), KILN_CAPS_VERSION)) : nullptr;
            return kiln_caps_held(caps, kstr("ai.target")) != 0;
        };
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
            return opened(ref, serial);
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
        h.note = [](void *, KilnOwner owner, uint32_t e, uint32_t before, uint32_t after, const std::string &source) {
            gate_frame_note_ai_target(owner, e, before, after, source);
        };
        h.mod_of = [](void *, KilnOwner owner) { return gate_frame_owner_mod(owner); };
        return h;
    }
};
class Backend {
  public:
    // Kiln's own writers (kiln.internal.world.aitarget, ai.target step 4): binder-internal operations. A Gate effect's
    // work has op 0.
    enum : uint32_t { kOpForget = 1, kOpPrefer = 2, kOpRelease = 3 };
    // One claim of a shared forget effect: a shelter hold of the calling service, and its owner.
    struct ShelterClaim {
        KilnOwner service = 0;
        uint64_t hold = 0;
        KilnOwner owner = 0;
        std::string mod;
        uint32_t entity = 0;  // the entity it shelters
        bool same(const ShelterClaim &b) const { return service == b.service && hold == b.hold; }
    };
    struct Sheltered {
        uint32_t entity = 0;
        std::vector<ShelterClaim> claims;
    };

  private:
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
        // internal operations' records: who wrote ("shelter"), the shared claims and the entities it forgot. Never
        // reverted: their claims end them (terminal "released"), forgotten threat is not restored.
        std::string via;
        std::vector<ShelterClaim> shares;
        std::vector<uint32_t> entities;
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
        bool internal = false;  // Kiln's own writers' cell of one entity (internal_), not a Gate cell
        std::atomic<uint32_t> works{0};  // internal operations prepared for it and not destroyed yet
        // kiln.creatures' PreferTarget (internal cells): one claim per calling owner, the claims' revision, and whether
        // the preferences armed the switch timer (shared with the Gate cells' pins of the entity: none disarms while
        // another claim remains)
        struct Prefer {
            KilnOwner owner = 0;
            std::string mod, source;
            uint32_t target = 0;
            Lifetime target_life{};
            uint64_t revision = 0;
        };
        std::vector<Prefer> prefers;
        uint64_t prefer_revision = 0;
        bool prefer_timer = false;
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
        // an internal operation (op != 0): what it was asked, and what it did when it ran
        uint32_t op = 0;
        uint64_t claim_revision = 0;  // kOpPrefer / kOpRelease: the cell's preference revision it was asked under
        bool drifted = false;         // kOpRelease: the timer was not the preference's any more (left as it was)
        KilnOwner service = 0;
        std::vector<Sheltered> sheltered;
        KilnAiTargetForgetFn forget_done = nullptr;
        void *forget_user = nullptr;
        KilnAiTargetForgetResult forgot{};
        std::vector<ShelterClaim> forgotten;  // the live claims of what it forgot (at application)
        struct Note {
            KilnOwner owner = 0;
            uint32_t before = 0, after = 0;
        };
        std::vector<Note> notes;  // told after a successful application, outside the backend's lock
        Work() = default;
        Work(const Work &) = delete;
        Work &operator=(const Work &) = delete;
        ~Work() {
            if (op && cell)
                cell->works.fetch_sub(1, std::memory_order_acq_rel);
        }
    };
    // `layout`: this build's (ai_target_layout.h read_layout); an invalid or unknown one is kept as unknown, and `why`
    // (what read_layout said) is the reason every operation is refused with.
    Backend(Host host, const aitarget::Layout &layout, const std::string &why = {})
        : h_(host), layout_(aitarget::valid(layout) ? layout : aitarget::Layout{}) {
        if (aitarget::valid(layout_))
            return;
        const char *bad = aitarget::invalid(layout);
        // one line under the Gate's 160-byte reasons: every why of read_layout / invalid fits
        layout_why_ = "gate:unmapped: ai.target: no layout for this build: " + (!why.empty() ? why : std::string(bad ? bad : "not read"));
    }
    const aitarget::Layout &layout() const { return layout_; }
    // why every operation is refused for want of a layout ("" when this build's is known)
    const std::string &layout_why() const { return layout_why_; }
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

    // ---- Kiln's own writers (kiln.internal.world.aitarget, ai.target step 4; tick thread, outside an ECS program) ----
    bool available(std::string *why) const { return ready(why); }
    // `creature` forgets `list` (its claims: holds of `service`) when the work runs, re-evaluated against the bytes and the
    // claims live then. KILN_OK and *work: the caller schedules it through the frame binder (Binder::internal); else the
    // refusal (why). Prepares only: never touches live components.
    KilnResult forget(KilnOwner service, uint32_t creature, std::vector<Sheltered> list, const std::string &source,
                      KilnAiTargetForgetFn done, void *user, void **work, std::string *why) {
        *work = nullptr;
        if (!service || !creature)
            return KILN_ERR_INVALID_ARGUMENT;
        if (!ready(why))
            return KILN_ERR_UNAVAILABLE;
        const Lifetime src = life(creature);
        if (src.known && !src.generation)
            return KILN_ERR_NOT_FOUND;
        for (auto &s : list)
            for (auto &c : s.claims) {
                c.service = service, c.entity = s.entity;
                if (c.mod.empty() && h_.mod_of)
                    c.mod = h_.mod_of(h_.user, c.owner);
            }
        auto w = std::make_unique<Work>();
        w->self = this, w->op = kOpForget, w->service = service, w->owner = service;
        w->key = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, creature, 0};
        w->source = source, w->source_life = src, w->forget_done = done, w->forget_user = user;
        w->mod = h_.mod_of ? h_.mod_of(h_.user, service) : std::string();
        w->sheltered = std::move(list);
        std::lock_guard l(mu_);
        w->cell = internal_cell(creature, src);
        w->cell->works.fetch_add(1, std::memory_order_acq_rel);
        w->epoch = w->cell->epoch;
        w->revision = ++revision_;
        // the claims this submission names are live until their release reaches the binder (forget_release)
        for (const auto &s : w->sheltered)
            for (const auto &c : s.claims)
                live_[{c.service, c.hold}] = c;
        *work = w.release();
        return KILN_OK;
    }
    // These claims (holds of `service`) ended: no forget runs for them any more, the records they share drop them and a
    // record without claims closes ("released"). No game write: an ended claim is not "target none", nothing is restored.
    void forget_release(KilnOwner service, const uint64_t *holds, uint32_t n) {
        std::lock_guard l(mu_);
        if (!internal_current())
            return;
        std::vector<uint64_t> gone(holds, holds + n);
        std::sort(gone.begin(), gone.end());
        const auto ended = [&](const ShelterClaim &c) {
            return c.service == service && std::binary_search(gone.begin(), gone.end(), c.hold);
        };
        for (uint64_t h : gone)
            live_.erase({service, h});
        for (auto &[e, c] : internal_) {
            (void)e;
            for (auto &r : c->records) {
                if (!r.active || r.via != "shelter")
                    continue;
                std::erase_if(r.shares, ended);
                if (r.shares.empty())
                    r.active = false, r.terminal = "released";
            }
            bound_records(*c);
        }
    }
    // kiln.creatures' PreferTarget: `owner` prefers `target` for `creature`. The claim (the owner's, one per owner) is
    // the binder's now; the work (when the bytes are not as it asks, or the timer is not the preferences' yet) selects
    // the target when it differs, unless a Gate pin holds the field (the pin composes the selection), and arms the
    // switch timer ("never"), when it runs: the claim it was asked under must still be the owner's then. KILN_OK with no
    // work: nothing to write now.
    KilnResult prefer(KilnOwner owner, uint32_t creature, uint32_t target, const std::string &source, void **work,
                      std::string *why) {
        *work = nullptr;
        if (!owner || !creature || !target)
            return KILN_ERR_INVALID_ARGUMENT;
        if (!ready(why))
            return KILN_ERR_UNAVAILABLE;
        const Lifetime src = life(creature), dst = life(target);
        if ((src.known && !src.generation) || (dst.known && !dst.generation))
            return KILN_ERR_NOT_FOUND;
        const std::string mod = h_.mod_of ? h_.mod_of(h_.user, owner) : std::string();
        uint32_t sn = 0, an = 0;
        const uint8_t *sel = h_.component ? h_.component(h_.user, creature, kSelected, &sn) : nullptr;
        const uint8_t *agg = h_.component ? h_.component(h_.user, creature, kAggro, &an) : nullptr;
        std::lock_guard l(mu_);
        auto c = internal_cell(creature, src);
        auto it = std::find_if(c->prefers.begin(), c->prefers.end(), [&](const Cell::Prefer &x) { return x.owner == owner; });
        if (it == c->prefers.end() || it->target != target || it->target_life != dst) {
            if (it == c->prefers.end())
                it = c->prefers.insert(c->prefers.end(), Cell::Prefer{});
            it->owner = owner, it->mod = mod, it->target = target, it->target_life = dst;
            it->revision = ++c->prefer_revision;
        }
        it->source = source;
        // as asked already (read on the tick thread, outside the step): no work. The work re-reads when it runs.
        if (c->prefer_timer && aitarget::selected_ok(layout_, sel, sn) && aitarget::aggro_ok(layout_, agg, an) &&
            aitarget::switch_timer(layout_, agg, an) == std::numeric_limits<int64_t>::max() &&
            (aitarget::selected(layout_, sel, sn) == target || gate_claims(creature)))
            return KILN_OK;
        auto w = std::make_unique<Work>();
        w->self = this, w->op = kOpPrefer, w->owner = owner, w->service = owner, w->mod = mod, w->source = source;
        w->key = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, creature, 0};
        w->value = value(target), w->source_life = src, w->target_life = dst, w->claim_revision = it->revision;
        w->cell = c;
        c->works.fetch_add(1, std::memory_order_acq_rel);
        w->epoch = c->epoch;
        w->revision = ++revision_;
        *work = w.release();
        return KILN_OK;
    }
    // `owner`'s preference for `creature` ends (its expiry, its release, its owner's removal): the claim goes now; the
    // owner's record closes ("released") with the selection as it is. The switch timer is released ("now") only by the
    // last claim (no other preference, no Gate pin of the entity) and only while it is still the preferences' "never":
    // a work then. Never writes the selection.
    KilnResult prefer_release(KilnOwner owner, uint32_t creature, const std::string &source, void **work) {
        *work = nullptr;
        if (!owner || !creature)
            return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard l(mu_);
        if (!internal_current())
            return KILN_OK;
        auto found = internal_.find(creature);
        if (found == internal_.end() || !found->second->valid)
            return KILN_OK;
        auto c = found->second;
        const auto it = std::find_if(c->prefers.begin(), c->prefers.end(), [&](const Cell::Prefer &x) { return x.owner == owner; });
        if (it == c->prefers.end())
            return KILN_OK;
        const std::string mod = it->mod;
        c->prefers.erase(it);
        ++c->prefer_revision;
        for (auto &r : c->records)
            if (r.active && r.via == "prefer" && r.owner == owner)
                r.active = false, r.terminal = "released";
        bound_records(*c);
        // a preference work on its way may still arm the timer: the release goes behind it (per-cell order)
        if (!c->prefers.empty() || (!c->prefer_timer && !c->works.load(std::memory_order_acquire)))
            return KILN_OK;
        if (gate_claims(creature)) {
            c->prefer_timer = false;  // the Gate's pins hold the timer: theirs to release
            return KILN_OK;
        }
        std::string why;
        if (!ready(&why))
            return KILN_OK;
        auto w = std::make_unique<Work>();
        w->self = this, w->op = kOpRelease, w->owner = owner, w->service = owner, w->mod = mod, w->source = source;
        w->key = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, creature, 0};
        w->source_life = c->source_life, w->claim_revision = c->prefer_revision;
        w->cell = c;
        c->works.fetch_add(1, std::memory_order_acq_rel);
        w->epoch = c->epoch;
        w->revision = ++revision_;
        *work = w.release();
        return KILN_OK;
    }
    // an entity's preference claims now (tests)
    size_t prefers(uint32_t entity) const {
        std::lock_guard l(mu_);
        if (!internal_current())
            return 0;
        auto it = internal_.find(entity);
        return it == internal_.end() || !it->second->valid ? 0 : it->second->prefers.size();
    }
    // an entity's internal records (active ones, or all kept), for the tests
    size_t internal_records(uint32_t entity, bool active_only = true) const {
        std::lock_guard l(mu_);
        if (!internal_current())
            return 0;
        auto it = internal_.find(entity);
        if (it == internal_.end() || !it->second->valid)
            return 0;
        size_t n = 0;
        for (const auto &r : it->second->records)
            n += !active_only || r.active;
        return n;
    }

  private:
    using Id = std::tuple<uint64_t, uint64_t, uint64_t, uint64_t>;
    Host h_;
    // this build's layout (valid, or unknown: then layout_why_ is why every operation is refused); set at construction
    const aitarget::Layout layout_;
    std::string layout_why_;
    std::atomic<uint64_t> epoch_{1};
    mutable std::mutex mu_;
    // Gate keys (including stamped/generation keys) and internal cells name the same physical target components.
    // Serialize their receipts per creature and world, not merely per logical cell; old-world work cannot block a new one.
    std::set<std::pair<uint64_t, uint64_t>> busy_entities_;
    uint64_t revision_ = 0;
    std::map<Id, std::shared_ptr<Cell>> cells_;
    // Kiln's own writers (mu_): one cell per entity of the current epoch (internal_epoch_), and the shelter claims live
    // now ((service, hold) -> claim): an internal operation forgets only for these when it runs
    static constexpr size_t kInternalCells = 4096, kTerminalRecords = 4;
    uint64_t internal_epoch_ = 0;
    size_t prune_at_ = kInternalCells;
    std::map<uint32_t, std::shared_ptr<Cell>> internal_;
    std::map<std::pair<KilnOwner, uint64_t>, ShelterClaim> live_;
    bool internal_current() const { return internal_epoch_ == epoch_.load(std::memory_order_acquire); }
    // mu_ held: the entity's internal cell (a new one for a new world or a reused id)
    std::shared_ptr<Cell> internal_cell(uint32_t e, const Lifetime &src) {
        if (!internal_current())
            internal_.clear(), live_.clear(), internal_epoch_ = epoch_.load(std::memory_order_acquire),
                prune_at_ = kInternalCells;
        if (internal_.size() >= prune_at_) {
            // cells without work on the way that hold nothing live, or whose entity is gone (its id names another now)
            std::erase_if(internal_, [&](const auto &x) {
                const Cell &c = *x.second;
                if (c.busy || c.works.load(std::memory_order_acquire))
                    return false;
                return !c.valid || !alive(c.source_life, x.first) ||
                       (c.prefers.empty() &&
                        std::none_of(c.records.begin(), c.records.end(), [](const Record &r) { return r.active; }));
            });
            prune_at_ = std::max(kInternalCells, internal_.size() * 2);
        }
        auto &c = internal_[e];
        if (c && c->source_life.known && c->source_life != src)
            c->valid = false;
        if (!c || !c->valid) {
            c = std::make_shared<Cell>();
            c->epoch = internal_epoch_, c->internal = true, c->source_life = src;
            c->key = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, e, 0};
        }
        return c;
    }
    // mu_ held: a Gate cell of the entity (this epoch) has pin claims (they compose its selection and hold its timer)
    bool gate_claims(uint64_t entity) const {
        const uint64_t epoch = epoch_.load(std::memory_order_acquire);
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (c->valid && c->epoch == epoch && c->key.a == entity && !c->desired.empty())
                return true;
        }
        return false;
    }
    // mu_ held: kiln.creatures' preferences hold the entity's timer
    bool internal_claims(uint64_t entity) const {
        if (!internal_current() || entity > UINT32_MAX)
            return false;
        auto it = internal_.find(static_cast<uint32_t>(entity));
        return it != internal_.end() && it->second->valid && !it->second->prefers.empty();
    }
    // mu_ held: closed internal records are evidence, a few per cell (the oldest go first)
    static void bound_records(Cell &c) {
        size_t closed = 0;
        for (const auto &r : c.records)
            closed += !r.active;
        for (auto it = c.records.begin(); closed > kTerminalRecords && it != c.records.end();)
            if (!it->active)
                it = c.records.erase(it), --closed;
            else
                ++it;
    }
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
        if (h_.held && h_.held(h_.user)) { *why = "gate:unmapped: ai.target is held by capability policy"; return false; }
        if (!layout_why_.empty()) {
            *why = layout_why_;
            return false;
        }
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
        if (!layout_why_.empty())
            return KILN_ERR_UNAVAILABLE;
        uint32_t n = 0;
        const uint8_t *p = h_.component ? h_.component(h_.user, static_cast<uint32_t>(k->a), kSelected, &n) : nullptr;
        if (!aitarget::selected_ok(layout_, p, n))
            return KILN_ERR_NOT_FOUND;
        *out = value(aitarget::selected(layout_, p, n));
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
            if (!aitarget::selected_ok(layout_, p, n)) {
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
        if (w.cell->busy || !busy_entities_.emplace(w.epoch, w.key.a).second)
            return false;
        w.cell->busy = true;
        w.reserved = true;
        return true;
    }
    void unreserve(Work &w) {
        std::lock_guard l(mu_);
        if (w.reserved) {
            busy_entities_.erase({w.epoch, w.key.a});
            w.cell->busy = false, w.reserved = false;
        }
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
    void selection_guards(std::vector<Guard> &g, const std::vector<uint8_t> &a) const {
        add_guard(g, kSelected, aitarget::info_entity(layout_), 4, a);
        add_guard(g, kSelected, aitarget::info_counter(layout_), 2, a);
        add_guard(g, kSelected, aitarget::info_flags(layout_), 1, a);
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
    bool selection_span(const Span &s) const {
        if (s.component != kSelected)
            return false;
        const auto overlaps = [&](size_t at, size_t n) { return s.offset < at + n && at < s.offset + s.before.size(); };
        return overlaps(aitarget::info_entity(layout_), 4) || overlaps(aitarget::info_counter(layout_), 2) ||
               overlaps(aitarget::info_flags(layout_), 1);
    }
    bool timer_span(const Span &s) const {
        return s.component == kAggro && s.offset < layout_.switch_timer + 8 && layout_.switch_timer < s.offset + s.before.size();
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
        if (!aitarget::selected_ok(layout_, a, an) || !aitarget::aggro_ok(layout_, b, bn))
            return fail(w, KILN_GATE_REFUSED, "gate:unmapped: ai.target component sizes do not match this build's reflected layout");
        w.before_a.assign(a, a + an);
        w.before_b.assign(b, b + bn);
        w.before_id = aitarget::selected(layout_, a, an);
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
            aitarget::select(layout_, a, an, target);
        if (!w.applied_holds.empty())
            aitarget::prefer_arm(layout_, b, bn);
        else if (cleanup && w.cell->timer_owned && !internal_claims(w.key.a))
            aitarget::prefer_disarm(layout_, b, bn);  // the last claim: no pin left, no preference of kiln.creatures either
        if (w.extra_edit)
            w.extra_edit(a, an, b, bn, w.extra_user);
        w.after_a.assign(a, a + an);
        w.after_b.assign(b, b + bn);
        w.after_id = aitarget::selected(layout_, a, an);
        w.after_life = life(w.after_id);
        w.prepared = true;
        return true;
    }
    // An internal operation inside the coordinated write: what it asks, against the bytes and claims of now.
    bool mutate_internal(Work &w, uint8_t *a, uint32_t an, uint8_t *b, uint32_t bn) {
        std::lock_guard l(mu_);
        if (!current(*w.cell, w.key) || w.epoch != epoch_.load() || !internal_current() ||
            !alive(w.source_life, static_cast<uint32_t>(w.key.a)))
            return fail(w, KILN_GATE_DROPPED, "gate:stale_key: ai.target source/world lifetime changed");
        std::string why;
        if (!ready(&why)) {
            w.reason = why;
            w.failure = KILN_GATE_REFUSED;
            return false;
        }
        if (!aitarget::selected_ok(layout_, a, an) || !aitarget::aggro_ok(layout_, b, bn))
            return fail(w, KILN_GATE_REFUSED, "gate:unmapped: ai.target component sizes do not match this build's reflected layout");
        w.before_a.assign(a, a + an);
        w.before_b.assign(b, b + bn);
        w.before_id = aitarget::selected(layout_, a, an);
        w.before_life = life(w.before_id);
        w.forgot = KilnAiTargetForgetResult{};
        w.forgotten.clear();
        if (w.op == kOpPrefer || w.op == kOpRelease)
            return prefer_bytes(w, a, an, b, bn);
        // kOpForget: an entity is forgotten while one of its claims is live now (its release may have come since)
        const auto claims_of = [&](uint32_t id, std::vector<ShelterClaim> *out) {
            bool any = false;
            for (const auto &s : w.sheltered)
                if (s.entity == id)
                    for (const auto &c : s.claims)
                        if (live_.count({c.service, c.hold})) {
                            any = true;
                            if (out && std::none_of(out->begin(), out->end(), [&](const ShelterClaim &x) { return x.same(c); }))
                                out->push_back(c);
                        }
            return any;
        };
        for (size_t slot = 0; slot < layout_.target_count; ++slot) {
            uint32_t id = 0;
            std::memcpy(&id, b + aitarget::slot_entity(layout_, slot), sizeof id);
            if (!id || !claims_of(id, &w.forgotten))
                continue;
            aitarget::forget_slot(layout_, b, bn, static_cast<int>(slot));  // as the game resets a slot
            ++w.forgot.slots;
        }
        if (w.before_id && claims_of(w.before_id, nullptr)) {
            if (aitarget::switch_timer(layout_, b, bn) == std::numeric_limits<int64_t>::max())
                w.forgot.kept = w.before_id;  // a preference or a pin holds it ("never")
            else {
                // as the game drops a target: none, the change counted, flags 0; and the next change allowed now
                aitarget::select(layout_, a, an, 0);
                aitarget::prefer_disarm(layout_, b, bn);
                w.forgot.dropped = w.before_id;
                claims_of(w.before_id, &w.forgotten);
            }
        }
        w.after_a.assign(a, a + an);
        w.after_b.assign(b, b + bn);
        w.after_id = aitarget::selected(layout_, a, an);
        w.after_life = life(w.after_id);
        w.prepared = true;
        return true;
    }
    // mu_ held, inside the coordinated write: a preference's bytes (kOpPrefer: select + arm; kOpRelease: disarm)
    bool prefer_bytes(Work &w, uint8_t *a, uint32_t an, uint8_t *b, uint32_t bn) {
        Cell &c = *w.cell;
        const auto entity = static_cast<uint32_t>(w.key.a);
        if (w.op == kOpPrefer) {
            const auto it =
                std::find_if(c.prefers.begin(), c.prefers.end(), [&](const Cell::Prefer &x) { return x.owner == w.owner; });
            if (it == c.prefers.end() || it->revision != w.claim_revision)
                return fail(w, KILN_GATE_DROPPED, "gate:stale_key: superseded ai.target preference");
            if (!alive(it->target_life, it->target))
                return fail(w, KILN_GATE_DROPPED, "gate:stale_key: ai.target destination lifetime changed");
            if (!gate_claims(entity) && w.before_id != it->target)
                aitarget::select(layout_, a, an, it->target);
            aitarget::prefer_arm(layout_, b, bn);
        } else if (w.claim_revision == c.prefer_revision && c.prefers.empty() && c.prefer_timer && !gate_claims(entity)) {
            // the last claim's release: the timer goes "now" only while it is still the preferences' "never"
            if (aitarget::switch_timer(layout_, b, bn) == std::numeric_limits<int64_t>::max())
                aitarget::prefer_disarm(layout_, b, bn);
            else
                w.drifted = true;
        }
        w.after_a.assign(a, a + an);
        w.after_b.assign(b, b + bn);
        w.after_id = aitarget::selected(layout_, a, an);
        w.after_life = life(w.after_id);
        w.prepared = true;
        return true;
    }
    // After DONE / UNCHANGED: the internal operation's evidence, and the notes it tells (outside the lock, in finish).
    void promote_internal(Work &w) {
        std::lock_guard l(mu_);
        auto &c = *w.cell;
        if (!current(c, w.key) || !internal_current() || w.revision < c.committed ||
            !alive(w.source_life, static_cast<uint32_t>(w.key.a)))
            return;
        c.committed = w.revision;
        auto spans = differences(kSelected, w.before_a, w.after_a);
        auto aggro = differences(kAggro, w.before_b, w.after_b);
        spans.insert(spans.end(), aggro.begin(), aggro.end());
        if (w.op == kOpPrefer || w.op == kOpRelease) {
            promote_prefer(w, c, spans);
            return;
        }
        if (spans.empty())
            return;
        // One physical forget effect per creature: its claims are shared (no first owner, no second rollback record).
        auto it = std::find_if(c.records.begin(), c.records.end(),
                               [](const Record &r) { return r.active && r.via == "shelter"; });
        if (it == c.records.end()) {
            Record r;
            r.epoch = w.epoch, r.key = w.key, r.source_life = w.source_life, r.via = "shelter", r.writes = 0;
            r.before_id = w.before_id, r.before_life = w.before_life, r.mod = w.mod, r.owner = w.service;
            c.records.push_back(std::move(r));
            it = std::prev(c.records.end());
        }
        Record &r = *it;
        ++r.writes;
        r.revision = w.revision, r.source = w.source, r.cause_mod = w.mod, r.cause_source = w.source,
        r.cause_event = w.op;
        r.actual_before_id = w.before_id, r.after_id = w.after_id, r.after_life = w.after_life;
        r.guard_id = w.after_id, r.guard_life = w.after_life;
        r.selection |= w.before_id != w.after_id;
        r.spans = merged(r.spans, spans, w.after_a, w.after_b);
        r.actual = spans;
        for (const auto &claim : w.forgotten) {
            // Receipt delivery can follow a release in the same Pre. Keep the actual cause below, but never
            // revive a claim that ended after the pair applied and before its receipt arrived.
            if (live_.count({claim.service, claim.hold}) &&
                std::none_of(r.shares.begin(), r.shares.end(), [&](const ShelterClaim &x) { return x.same(claim); }))
                r.shares.push_back(claim);
            if (std::find(r.entities.begin(), r.entities.end(), claim.entity) == r.entities.end())
                r.entities.push_back(claim.entity);
            // every owner of the shared effect is told once (each is a cause; none is its only owner)
            if (std::none_of(w.notes.begin(), w.notes.end(), [&](const Work::Note &n) { return n.owner == claim.owner; }))
                w.notes.push_back({claim.owner, w.before_id, w.after_id});
        }
        if (r.shares.empty())
            r.active = false, r.terminal = "released";
        bound_records(c);
    }
    // mu_ held: a preference's evidence (one record per owner while its claim lasts) and its note
    void promote_prefer(Work &w, Cell &c, const std::vector<Span> &spans) {
        if (w.op == kOpRelease) {
            if (w.claim_revision == c.prefer_revision && c.prefers.empty())
                c.prefer_timer = false;  // released, or no longer the preferences' (drift is left as it is)
            if (spans.empty() && !w.drifted)
                return;
            Record r;
            r.epoch = w.epoch, r.key = w.key, r.source_life = w.source_life, r.via = "prefer", r.owner = w.owner;
            r.mod = w.mod, r.source = w.source, r.cause_mod = w.mod, r.cause_source = w.source, r.cause_event = w.op;
            r.revision = w.revision, r.before_id = r.actual_before_id = w.before_id, r.after_id = w.after_id;
            r.before_life = w.before_life, r.after_life = w.after_life, r.spans = spans, r.actual = spans;
            r.active = false, r.terminal = w.drifted ? "drifted" : "released";
            c.records.push_back(std::move(r));
            bound_records(c);
            return;
        }
        // it ran while its claim was current, so the timer is the preferences' "never" now (a release behind it disarms)
        c.prefer_timer = true;
        if (spans.empty())
            return;
        const auto claim =
            std::find_if(c.prefers.begin(), c.prefers.end(), [&](const Cell::Prefer &x) { return x.owner == w.owner; });
        const bool live = claim != c.prefers.end() && claim->revision == w.claim_revision;
        auto it = std::find_if(c.records.begin(), c.records.end(),
                               [&](const Record &r) { return r.active && r.via == "prefer" && r.owner == w.owner; });
        if (!live)
            it = c.records.end();  // released or retargeted since it ran: its evidence is a closed record of its own
        if (it == c.records.end()) {
            Record r;
            r.epoch = w.epoch, r.key = w.key, r.source_life = w.source_life, r.via = "prefer", r.writes = 0;
            r.before_id = w.before_id, r.before_life = w.before_life, r.owner = w.owner, r.mod = w.mod;
            c.records.push_back(std::move(r));
            it = std::prev(c.records.end());
        }
        Record &r = *it;
        ++r.writes;
        r.revision = w.revision, r.source = w.source, r.cause_mod = w.mod, r.cause_source = w.source, r.cause_event = w.op;
        r.actual_before_id = w.before_id, r.after_id = w.after_id, r.after_life = w.after_life;
        r.guard_id = w.after_id, r.guard_life = w.after_life;
        r.selection |= w.before_id != w.after_id;
        r.spans = merged(r.spans, spans, w.after_a, w.after_b);
        r.actual = spans;
        if (!live)
            r.active = false, r.terminal = "released";
        w.notes.push_back({w.owner, w.before_id, w.after_id});
        bound_records(c);
    }
    // After the coordinated write: the notes of what applied, and the caller's result (outside the lock).
    void told(Work &w, uint32_t status, bool success) {
        // A pair can have committed before the world's end while its receipt is still waiting for Pre. Its
        // callback belongs to that world, just like its claims and notes; never deliver it into the next one.
        if (w.epoch != epoch_.load(std::memory_order_acquire))
            return;
        const auto entity = static_cast<uint32_t>(w.key.a);
        if (success && h_.note)
            for (const auto &n : w.notes)
                h_.note(h_.user, n.owner, entity, n.before, n.after, w.source);
        if (w.op == kOpForget && w.forget_done) {
            KilnAiTargetForgetResult r = success ? w.forgot : KilnAiTargetForgetResult{};
            r.size = sizeof r, r.status = status, r.creature = entity;
            w.forget_done(&r, w.forget_user);
        }
    }
    static bool change(uint8_t *a, uint32_t an, uint8_t *b, uint32_t bn, void *u) {
        auto &w = *static_cast<Work *>(u);
        return w.op ? w.self->mutate_internal(w, a, an, b, bn) : w.self->mutate(w, a, an, b, bn);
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
            for (size_t slot = 0; slot < layout_.target_count; ++slot)
                for (const auto &s : spans) {
                    const size_t start = aitarget::slot_start(layout_, slot);
                    const size_t query = aitarget::slot_next_check(layout_, slot);
                    if (s.component == kAggro &&
                        ((s.offset < start + layout_.target_stride && start < s.offset + s.after.size()) ||
                         (s.offset < query + 8 && query < s.offset + s.after.size()))) {
                        add_guard(r.guards, kAggro, aitarget::slot_entity(layout_, slot), 4, w.after_b);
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
            add_guard(c.timer_guards, kAggro, layout_.switch_timer, 8, w.after_b);
            add_guard(c.timer_guards, kAggro, layout_.allow_switches, 1, w.after_b);
            c.timer_target = w.after_id;
            c.timer_life = w.after_life;
        } else if (cleanup)
            c.timer_owned = false, c.timer_guards.clear();
    }
    void finish(Work &w, uint32_t status, KilnGateResult *out) {
        out->size = sizeof *out;
        const bool success = w.prepared && (status == KILN_WORLD_WRITE_DONE || status == KILN_WORLD_WRITE_UNCHANGED);
        if (success) {
            if (w.op)
                promote_internal(w);
            else
                promote(w);
            out->outcome = KILN_GATE_APPLIED;
            out->before = value(w.before_id);
            out->after = value(w.after_id);
            out->reason[0] = 0;
        } else {
            // one integer type on both sides (g++ -Wextra rejects an enumerator beside a uint32_t in a conditional)
            const uint32_t outcome = !w.reason.empty() ? w.failure
                                     : status == KILN_WORLD_WRITE_NO_COMPONENT || status == KILN_WORLD_WRITE_DROPPED
                                         ? uint32_t{KILN_GATE_DROPPED}
                                         : uint32_t{KILN_GATE_REFUSED};
            refuse(out, outcome,
                   w.reason.empty()
                       ? "gate:refused: ai.target pair did not commit (status " + std::to_string(status) + ")"
                       : w.reason);
        }
        if (w.op)
            told(w, status, success);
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
        // the key's Gate cells, then Kiln's own writers' cell of its entity (the entity under the id now)
        std::vector<const Cell *> cells;
        for (const auto &[id, c] : cells_) {
            (void)id;
            if (current(*c, key))
                cells.push_back(c.get());
        }
        if (internal_current() && key.kind == KILN_GATE_KEY_ENTITY && key.a <= UINT32_MAX)
            if (auto it = internal_.find(static_cast<uint32_t>(key.a)); it != internal_.end() && it->second->valid) {
                const Lifetime &src = it->second->source_life;
                if (key.b == 0 || key.b > UINT32_MAX || !src.known || key.b == src.generation)
                    cells.push_back(it->second.get());
            }
        std::string out = "{\"epoch\":" + std::to_string(epoch_.load()) + ",\"records\":[";
        bool first = true;
        for (const Cell *c : cells) {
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
                       ",\"beforeLifetime\":" + life_json(r.before_life) +
                       ",\"via\":" + quote(r.via.empty() ? std::string("gate") : r.via) + ",\"shares\":[";
                bool fs = true;
                for (const auto &x : r.shares) {
                    if (!fs)
                        out += ',';
                    fs = false;
                    out += "{\"hold\":" + std::to_string(x.hold) + ",\"owner\":" + std::to_string(x.owner) +
                           ",\"mod\":" + quote(x.mod) + ",\"entity\":" + std::to_string(x.entity) + "}";
                }
                out += "],\"entities\":[";
                fs = true;
                for (uint32_t x : r.entities) {
                    if (!fs)
                        out += ',';
                    fs = false;
                    out += std::to_string(x);
                }
                out += "],\"spans\":[";
                fs = true;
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
        for (const Cell *c : cells) {
            for (const auto &h : c->desired) {
                if (!first)
                    out += ',';
                first = false;
                out += "{\"claim\":" + std::to_string(h.handle) + ",\"mod\":" + quote(h.mod) +
                       ",\"owner\":" + std::to_string(h.owner) + "}";
            }
        }
        out += "],\"preferences\":[";
        first = true;
        for (const Cell *c : cells)
            for (const auto &p : c->prefers) {
                if (!first)
                    out += ',';
                first = false;
                out += "{\"owner\":" + std::to_string(p.owner) + ",\"mod\":" + quote(p.mod) +
                       ",\"target\":" + std::to_string(p.target) + ",\"label\":" + quote(p.source) +
                       ",\"timer\":" + std::string(c->prefer_timer ? "true" : "false") + "}";
            }
        out += "],\"timers\":[";
        first = true;
        for (const Cell *c : cells) {
            if (c->internal)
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
// What frame[e:<id>].ai.target's descriptor says (gate_frame.cpp hands it to the Binder): the declaration's refusal, else
// the layout's (unknown on this build: gate:unmapped with the reason), else mapped (KILN_OK, why empty).
inline KilnResult mapping(KilnResult declaration, const std::string &declaration_why, const Backend &backend, std::string *why) {
    if (declaration != KILN_OK) {
        *why = declaration_why;
        return declaration;
    }
    if (!backend.layout_why().empty()) {
        *why = backend.layout_why();
        return KILN_ERR_UNAVAILABLE;
    }
    why->clear();
    return KILN_OK;
}
} // namespace kw::gatetarget
