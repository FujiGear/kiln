// SPDX-License-Identifier: MIT
// kiln.client.skill_input's rules (client_skill_input.h says what and why). No game memory here: the service gives the
// producer guarded copies (Game).
#include "client_skill_input.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <string_view>

#include "kiln_game_enum.hpp"

namespace kiln::skill_input {
namespace {

struct Request {
    uint32_t id = 0, state = KILN_SKILL_INPUT_UNKNOWN, op = 0, node = 0, session = 0, flags = 0;
    KilnOwner owner = 0;
    uint64_t queued_at = 0;
    // the producer's view
    KilnEntity player = 0;
    uintptr_t record = 0;      // the ClientPlayerInput it watches (and, once sent, wrote into)
    uint32_t last_step = 0;    // the step of its last visit (a step visited twice counts once)
    bool seen = false;         // a visit has read the record's action
    uint32_t seen_version = 0; // the record's version at the last visit
    uint32_t stable = 0;       // visits that version stood unchanged
    uint32_t version = 0;      // what Kiln wrote (SENT and after)
    uint32_t steps = 0;        // visits since it was written
    uint32_t replaced_by = 0;  // a host's sent request whose version the player's action replaced: that version
    bool skills_known = false;
    uint8_t skills[kMaxSkills] = {};
};

uint64_t steady_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

const char* const kUnbound =
    "no proven skill request path on this game build: sigdb has no client.skill_input_sites (the game's own stores of a "
    "skill action into the local player's input) or no client.input_observation for it";
const char* const kInstallFailed = "hooking the local input observation point failed (kiln.log says why)";
const char* const kInstallThrew = "hooking the local input observation point failed at the first request: it threw";

std::atomic<uint64_t (*)()> g_clock{&steady_ms};
std::mutex g_mu;  // the slot; never held across a call out of this file but the Game's copies
Request g_req;
uint32_t g_next_id = 0, g_ended = 0;
Layout g_layout{};
std::atomic<bool> g_bound{false};
std::atomic<const char*> g_why{kUnbound};
std::atomic<uint64_t> g_skipped{0}, g_faults{0}, g_installs{0}, g_written{0}, g_generation{1};
std::mutex g_install_mu;
std::atomic<Installer> g_installer{nullptr};
std::atomic<bool> g_install_failed{false}, g_remote{false};
constexpr const char* kRemote = "joined skill requests are unavailable: no per-action acknowledgement path is proven; "
                                "only hosted worlds can safely replace pending skill input";

// The hosted server world's consumed version (publish_consumed, its thread) and the sent version it watches for.
std::atomic<KilnEntity> g_watch_entity{0};  // the local player's entity while a request is open, else 0
std::atomic<uint32_t> g_watch_session{0}, g_consumed_session{0};  // client session of the watch / consumed sample
std::atomic<uint32_t> g_watch_version{0};   // a sent request's version, else 0
std::atomic<uint32_t> g_watch_hit{0};       // set to g_watch_version when a published consumed version equalled it
std::atomic<uint64_t> g_consumed{0};        // entity << 32 | version, the newest published
std::atomic<uint64_t> g_consumed_ms{0};     // when (0: none since consumed_gone)

void changed() { g_generation.fetch_add(1, std::memory_order_acq_rel); }
uint64_t now_ms() { return g_clock.load(std::memory_order_relaxed)(); }
bool open(const Request& r) { return r.state == KILN_SKILL_INPUT_QUEUED || r.state == KILN_SKILL_INPUT_SENT; }

void finish(Request& r, uint32_t state) {
    r.state = state;
    g_watch_entity.store(0, std::memory_order_release);
    g_watch_version.store(0, std::memory_order_release);
}

void expire(Request& r, uint64_t now) {
    if (r.state == KILN_SKILL_INPUT_QUEUED && now > r.queued_at && now - r.queued_at > kQueueMs) finish(r, KILN_SKILL_INPUT_TIMEOUT);
}

// The hosted world's newest consumed version of `entity`, when fresh.
bool hosted_consumed(KilnEntity entity, uint32_t session, uint64_t now, uint32_t* version) {
    const uint64_t at = g_consumed_ms.load(std::memory_order_acquire);
    if (g_consumed_session.load(std::memory_order_acquire) != session) return false;
    const uint64_t word = g_consumed.load(std::memory_order_acquire);
    if (!at || now < at || now - at > kConsumedFreshMs || static_cast<KilnEntity>(word >> 32) != entity) return false;
    *version = static_cast<uint32_t>(word);
    return true;
}

bool read_action(const Game& g, const Layout& l, uintptr_t record, uint32_t* version) {
    return g.read(g.ctx, version, record + l.version, sizeof *version);
}

bool read_skills(const Game& g, const Layout& l, const Observation& o, uint8_t* out) {
    return l.skills_size && l.skills_size <= kMaxSkills && g.skills && g.skills(g.ctx, o.world, o.entity, out, l.skills_size);
}

// The record's action is settled: unchanged since the last visit, and it reached the server (or there is none).
bool settled(uint32_t current, bool confirmed, uint32_t consumed) {
    // Observation visits are not acknowledgements. A stalled server can skip every message carrying the previous
    // action. PlayerSkillsUi changes are not correlated to a request either. Never replace an unacknowledged action.
    return current == 0 || (confirmed && consumed == current);
}

// One visit to the request's player's input. g_mu is held.
void visit(const Observation& o, const Game& g, const Layout& l, Request& r, uint64_t now) {
    uint32_t current = 0;
    if (!read_action(g, l, o.record, &current)) {
        g_faults.fetch_add(1, std::memory_order_relaxed);
        return finish(r, KILN_SKILL_INPUT_CANCELLED);
    }
    uint32_t consumed = 0;
    const bool confirmed = o.hosted && l.consumed_hash && hosted_consumed(o.entity, o.session, now, &consumed);
    const bool host = o.hosted;
    if (confirmed) r.flags |= KILN_SKILL_INPUT_HOST;
    if (r.state == KILN_SKILL_INPUT_SENT) {
        if (o.record != r.record || o.entity != r.player) return finish(r, KILN_SKILL_INPUT_SUPERSEDED);  // a respawn
        ++r.steps;
        const uint32_t hit = g_watch_hit.load(std::memory_order_acquire);
        if (hit && hit == r.version) return finish(r, KILN_SKILL_INPUT_CONSUMED);
        if (current != r.version || r.replaced_by) {
            // The player's own skill action replaced it. On a host the server runs its queued inputs in step order: once
            // its consumed version is the replacing one, Kiln's can never run; until then a message with it may still.
            if (!host) return finish(r, KILN_SKILL_INPUT_SUPERSEDED);
            if (!r.replaced_by) r.replaced_by = current;
            if ((confirmed && consumed == r.replaced_by) || r.steps >= kHostMaxSteps)
                return finish(r, KILN_SKILL_INPUT_SUPERSEDED);
            return;
        }
        // A host has the exact answer (CONSUMED above); the replicated skill data is a joined client's only sign.
        if (r.skills_known && !host) {
            uint8_t now_skills[kMaxSkills];
            if (read_skills(g, l, o, now_skills) && std::memcmp(now_skills, r.skills, l.skills_size) != 0)
                return finish(r, KILN_SKILL_INPUT_APPLIED);
        }
        if (!host && r.steps >= kHoldSteps) {
            r.flags |= KILN_SKILL_INPUT_UNCONFIRMED;
            return finish(r, KILN_SKILL_INPUT_DELIVERED);
        }
        if (host && r.steps >= kHostMaxSteps) {
            r.flags |= KILN_SKILL_INPUT_UNCONFIRMED;
            return finish(r, KILN_SKILL_INPUT_DELIVERED);
        }
        return;
    }
    // QUEUED: wait until the record's action is settled, seen unchanged since the previous visit of this record.
    if (!r.seen || o.record != r.record || current != r.seen_version) {
        r.seen = true;
        r.record = o.record;
        r.seen_version = current;
        r.stable = 0;
        return;
    }
    ++r.stable;
    if (!host || !confirmed || !settled(current, confirmed, consumed)) return;
    // The game's action writer of the frame before stamped nothing (the record did not change), and every stamp it gives
    // from now on is this step or later: the step before is a version no player action can ever carry, above every one
    // the record held.
    const uint32_t version = o.step - 1;
    if (o.step < 2 || version <= current || (confirmed && version <= consumed)) return;  // never reuse a consumed version
    r.skills_known = read_skills(g, l, o, r.skills);
    const uint32_t skill = r.op == KILN_SKILL_INPUT_RESET ? 0 : r.node;
    const uint8_t unlearn = r.op == KILN_SKILL_INPUT_UNLEARN, reset = r.op == KILN_SKILL_INPUT_RESET;
    g_watch_hit.store(0, std::memory_order_release);
    g_watch_version.store(version, std::memory_order_release);
    // The action first, the version last: the server takes the action by its version.
    if (!g.write(g.ctx, o.record + l.skill, &skill, sizeof skill) || !g.write(g.ctx, o.record + l.unlearn, &unlearn, 1) ||
        !g.write(g.ctx, o.record + l.reset, &reset, 1) || !g.write(g.ctx, o.record + l.version, &version, sizeof version)) {
        g_faults.fetch_add(1, std::memory_order_relaxed);
        return finish(r, KILN_SKILL_INPUT_CANCELLED);
    }
    g_written.fetch_add(1, std::memory_order_relaxed);
    r.state = KILN_SKILL_INPUT_SENT;
    r.version = version;
    r.player = o.entity;
    r.steps = 0;
}

KilnResult caller_ok(const Env& env, KilnOwner owner) {
    if (owner == 0) return KILN_ERR_INVALID_ARGUMENT;
    if (!env.owner_alive) return KILN_ERR_REVOKED;
    if (!env.client_side || !env.hooks) return KILN_ERR_UNAVAILABLE;
    return KILN_OK;
}

bool install_once() {
    const uint64_t seen = g_installs.load(std::memory_order_acquire);
    std::lock_guard install(g_install_mu);
    if (g_bound.load(std::memory_order_acquire)) return true;
    const Installer install_fn = g_installer.load(std::memory_order_acquire);
    if (!install_fn) return false;
    if (g_installs.load(std::memory_order_relaxed) != seen) return false;  // refused while this one waited
    const uint64_t attempt = seen + 1;
    Layout layout{};
    const char* why = nullptr;
    Install result = Install::Failed;
    try {
        result = install_fn(&layout, &why);
    } catch (...) {
        why = kInstallThrew;
    }
    g_installs.store(attempt, std::memory_order_release);
    if (result == Install::Bound) {
        bind(&layout);
        return true;
    }
    if (result == Install::Again && attempt < kInstallAttempts) return false;
    g_install_failed.store(true, std::memory_order_release);
    g_why.store(why ? why : kInstallFailed, std::memory_order_release);
    g_installer.store(nullptr, std::memory_order_release);
    changed();
    return false;
}

// ---- the layout from kiln.types ----
// An own field of the struct `type` (typedefs off): its offset, size and its type's qualified name.
bool field_of(const KilnTypesApi* t, std::string_view type, std::string_view name, uint64_t* at, uint32_t* size,
              std::string* field_type) {
    auto strip = [&](const KilnType* ty, KilnTypeInfo* info) -> const KilnType* {
        for (int i = 0; ty && i < 8; ++i) {
            *info = KilnTypeInfo{};
            info->size = sizeof *info;
            if (t->type_info(ty, info) != KILN_OK) return nullptr;
            if (info->kind != KILN_TYPE_TYPEDEF) return ty;
            ty = info->inner;
        }
        return nullptr;
    };
    KilnTypeInfo ti{};
    const KilnType* st = strip(t->type_by_name(KilnStr{type.data(), type.size()}), &ti);
    if (!st || ti.kind != KILN_TYPE_STRUCT) return false;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnTypeField f{};
        if (t->type_field(st, i, &f) != KILN_OK || !f.name.ptr || std::string_view(f.name.ptr, f.name.len) != name) continue;
        KilnTypeInfo fi{};
        if (!strip(f.type, &fi)) return false;
        *at = f.offset;
        *size = fi.type_size;
        if (field_type) field_type->assign(fi.qualified_name.ptr ? fi.qualified_name.ptr : "", fi.qualified_name.len);
        return true;
    }
    return false;
}
// A struct's size and type hash (the key of the game's GetComponent); false when kiln.types does not have it.
bool struct_of(const KilnTypesApi* t, std::string_view type, uint32_t* size, uint32_t* hash) {
    const KilnType* ty = t->type_by_name(KilnStr{type.data(), type.size()});
    KilnTypeInfo ti{};
    ti.size = sizeof ti;
    if (!ty || t->type_info(ty, &ti) != KILN_OK || ti.kind != KILN_TYPE_STRUCT || !ti.type_size) return false;
    *size = ti.type_size;
    if (hash) *hash = ti.hash;
    return true;
}

}  // namespace

const char* resolve(const KilnTypesApi* t, const Sites& s, Layout* out, std::string* consumed_why, std::string* skills_why) {
    if (!t || !t->type_by_name || !t->type_info || !t->type_field || !t->type_enum)
        return "kiln.types is not loaded: this build's reflection (where the skill action lies in the local player's input) "
               "cannot be read";
    if (!s.step_of || !s.stamp) return "the observation's version getter (client/WorldStepOf) or the skill action's stamp is not resolved";
    if (s.stamp != s.step_of)
        return "the game stamps its skill action with another getter than the client world step kiln.client's observation "
               "reads (client/SkillActionStamp is not client/WorldStepOf): Kiln's version could collide with the game's";
    Layout l;
    uint32_t hash = 0;
    if (!struct_of(t, "keen::ecs::ClientPlayerInput", &l.record, &hash)) return "this build's reflection has no keen::ecs::ClientPlayerInput";
    uint64_t data = 0, action = 0, at = 0;
    uint32_t n = 0;
    std::string data_type, action_type, version_type;
    if (!field_of(t, "keen::ecs::ClientPlayerInput", "data", &data, &n, &data_type) || data + n > l.record)
        return "this build's keen::ecs::ClientPlayerInput has no data field inside it";
    if (!field_of(t, data_type, "unlockSkillAction", &action, &n, &action_type) || data + action + n > l.record)
        return "this build's keen::ecs::ClientPlayerInputData has no unlockSkillAction inside ClientPlayerInput";
    const uint64_t base = data + action;
    struct Want {
        const char* name;
        uint32_t size;
        uint32_t* out;
        std::string* type;
    } want[] = {{"skillId", 4, &l.skill, nullptr}, {"unlearnSkill", 1, &l.unlearn, nullptr}, {"resetAllSkills", 1, &l.reset, nullptr},
                {"versionData", 0, &l.version, &version_type}};
    for (Want& w : want) {
        if (!field_of(t, action_type, w.name, &at, &n, w.type) || (w.size && n != w.size) || base + at + (w.size ? w.size : n) > l.record)
            return "this build's keen::ecs::UnlockSkillAction lacks skillId (4 B), unlearnSkill (1 B), resetAllSkills (1 B) or "
                   "versionData inside the record";
        *w.out = static_cast<uint32_t>(base + at);
    }
    if (!field_of(t, version_type, "version", &at, &n, nullptr) || n != 4 || l.version + at + 4 > l.record)
        return "this build's keen::VersionedData has no 4-byte version";
    l.version += static_cast<uint32_t>(at);
    // The game's own stores (sigdb's captures from the input action writer) must be these fields.
    if (s.skill != l.skill || s.unlearn != l.unlearn || s.reset != l.reset || s.version != l.version)
        return "the game's skill action stores (sigdb client.skill_input_sites: skillId, unlearnSkill, resetAllSkills, "
               "version) are not where this build's reflection puts ClientPlayerInput.data.unlockSkillAction";
    if (l.reset != l.unlearn + 1)
        return "resetAllSkills is not the byte after unlearnSkill (the game's unlearn writes both in one 16-bit store)";
    // The write gate also comes from this build, never assumed enum bits or component offsets.
    uint32_t teleport_size = 0;
    if (!struct_of(t, "keen::ecs::NetworkActor", &l.actor_size, &l.actor_hash) || !l.actor_hash ||
        !field_of(t, "keen::ecs::NetworkActor", "currentState", &at, &n, nullptr) || n != sizeof(uint64_t) ||
        at + n > l.actor_size || !struct_of(t, "keen::ecs::Teleport", &teleport_size, &l.teleport_hash) || !l.teleport_hash)
        return "this build lacks NetworkActor.currentState or the Teleport component needed to gate skill writes";
    l.actor_state = static_cast<uint32_t>(at);
    const int64_t dead = game_enum::value(t, "keen::actor::StateFlag", "Dead");
    const int64_t spawning = game_enum::value(t, "keen::actor::StateFlag", "Spawning");
    const int64_t ready = game_enum::value(t, "keen::actor::StateFlag", "IsReadyForGameplay");
    const int64_t hud = game_enum::value(t, "keen::HudScreenType", "InGame");
    if (dead < 0 || dead >= 64 || spawning < 0 || spawning >= 64 || ready < 0 || ready >= 64 || hud < 0 || hud > 255)
        return "this build lacks the named Dead/Spawning/IsReadyForGameplay states or InGame HUD needed to gate skill writes";
    l.blocked_states = (uint64_t{1} << dead) | (uint64_t{1} << spawning);
    l.ready_state = uint64_t{1} << ready;
    l.hud_in_game = static_cast<uint8_t>(hud);
    // Optional: the hosted world's consumed version, and the replicated skill data.
    consumed_why->clear();
    skills_why->clear();
    uint32_t csize = 0, chash = 0;
    std::string cver;
    if (!struct_of(t, "keen::ecs::ServerConsumedPlayerInput", &csize, &chash) || !chash) {
        *consumed_why = "this build's reflection has no keen::ecs::ServerConsumedPlayerInput (or no type hash for it)";
    } else if (!field_of(t, "keen::ecs::ServerConsumedPlayerInput", "consumedUnlockSkillAction", &at, &n, &cver) ||
               !field_of(t, cver, "version", &data, &n, nullptr) || n != 4 || at + data + 4 > csize) {
        *consumed_why = "this build's keen::ecs::ServerConsumedPlayerInput has no consumedUnlockSkillAction.version";
    } else {
        l.consumed_hash = chash;
        l.consumed_size = csize;
        l.consumed_at = static_cast<uint32_t>(at + data);
    }
    if (!l.consumed_hash)
        return "this build lacks ServerConsumedPlayerInput.consumedUnlockSkillAction.version, required for safe hosted requests";
    uint32_t ssize = 0, shash = 0;
    if (!struct_of(t, "keen::ecs::PlayerSkillsUi", &ssize, &shash) || !shash)
        *skills_why = "this build's reflection has no keen::ecs::PlayerSkillsUi (or no type hash for it)";
    else if (ssize > kMaxSkills)
        *skills_why = "keen::ecs::PlayerSkillsUi is larger than Kiln compares (" + std::to_string(ssize) + " B)";
    else
        l.skills_hash = shash, l.skills_size = ssize;
    *out = l;
    return nullptr;
}

KilnResult submit(const Env& env, KilnOwner owner, uint64_t expected_session, const KilnSkillInputRequest* request,
                  uint32_t* request_id) {
    if (request_id) *request_id = 0;
    if (!request || !request_id || request->size < sizeof(KilnSkillInputRequest) || owner == 0) return KILN_ERR_INVALID_ARGUMENT;
    if (!env.owner_alive) return KILN_ERR_REVOKED;
    const bool bound_now = g_bound.load(std::memory_order_acquire);
    if (!env.client_side || !env.hooks || env.remote ||
        (!bound_now && !g_installer.load(std::memory_order_acquire))) return KILN_ERR_UNAVAILABLE;
    const KilnSkillInputRequest q = *request;
    if (q.op > KILN_SKILL_INPUT_RESET || q.reserved || (q.op == KILN_SKILL_INPUT_RESET) != (q.node == 0))
        return KILN_ERR_INVALID_ARGUMENT;
    if (!bound_now) {
        if (!env.live_session || (expected_session && expected_session != env.live_session)) return KILN_SKILL_INPUT_ERR_STALE;
        if (!install_once()) return KILN_ERR_UNAVAILABLE;
    }
    const uint64_t now = now_ms();
    uint32_t id = 0;
    {
        std::lock_guard lock(g_mu);
        if (!g_bound.load(std::memory_order_relaxed)) return KILN_ERR_UNAVAILABLE;
        if (!env.live_session || env.live_session <= g_ended || (expected_session && expected_session != env.live_session))
            return KILN_SKILL_INPUT_ERR_STALE;
        expire(g_req, now);
        if (open(g_req)) return KILN_SKILL_INPUT_ERR_BUSY;
        id = ++g_next_id;
        if (!id) id = ++g_next_id;
        Request next;
        next.id = id;
        next.state = KILN_SKILL_INPUT_QUEUED;
        next.op = q.op;
        next.node = q.node;
        next.owner = owner;
        next.session = env.live_session;
        next.queued_at = now;
        g_req = next;
    }
    if (env.owner_alive_now && !env.owner_alive_now(owner)) {
        owner_gone(owner);
        return KILN_ERR_REVOKED;
    }
    *request_id = id;
    return KILN_OK;
}

KilnResult status(const Env& env, KilnOwner owner, uint32_t request_id, KilnSkillInputStatus* out) {
    if (!out || out->size < sizeof(KilnSkillInputStatus)) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    *out = KilnSkillInputStatus{};
    out->size = size;
    if (const KilnResult rc = caller_ok(env, owner); rc != KILN_OK) return rc;
    const uint64_t now = now_ms();
    std::lock_guard lock(g_mu);
    if (!request_id || request_id != g_req.id || owner != g_req.owner) return KILN_OK;
    expire(g_req, now);
    out->state = g_req.state;
    out->op = g_req.op;
    out->node = g_req.node;
    out->player = g_req.state == KILN_SKILL_INPUT_QUEUED ? 0 : g_req.player;
    out->version = g_req.version;
    out->flags = g_req.flags;
    out->steps = g_req.steps;
    out->age_ms = now > g_req.queued_at ? now - g_req.queued_at : 0;
    return KILN_OK;
}

uint32_t peek(KilnSkillInputStatus* out) {
    const uint64_t now = now_ms();
    std::lock_guard lock(g_mu);
    expire(g_req, now);
    *out = KilnSkillInputStatus{};
    out->size = sizeof *out;
    out->state = g_req.state;
    out->op = g_req.op;
    out->node = g_req.node;
    out->player = g_req.player;
    out->version = g_req.version;
    out->flags = g_req.flags;
    out->steps = g_req.steps;
    out->age_ms = g_req.id && now > g_req.queued_at ? now - g_req.queued_at : 0;
    return g_req.id;
}

KilnResult cancel(const Env& env, KilnOwner owner, uint32_t request_id, uint32_t* cancelled) {
    if (!cancelled) return KILN_ERR_INVALID_ARGUMENT;
    *cancelled = 0;
    if (const KilnResult rc = caller_ok(env, owner); rc != KILN_OK) return rc;
    std::lock_guard lock(g_mu);
    if (!request_id || request_id != g_req.id || owner != g_req.owner) return KILN_OK;
    if (g_req.state == KILN_SKILL_INPUT_QUEUED) {
        finish(g_req, KILN_SKILL_INPUT_CANCELLED);
        *cancelled = 1;
    }
    return KILN_OK;
}

void bind(const Layout* layout) {
    std::lock_guard lock(g_mu);
    if (open(g_req)) finish(g_req, KILN_SKILL_INPUT_CANCELLED);
    if (layout) g_layout = *layout;
    g_bound.store(layout != nullptr, std::memory_order_release);
    changed();
}

bool bound(const char** why) {
    if (g_bound.load(std::memory_order_acquire)) return true;
    if (why) *why = g_why.load(std::memory_order_acquire);
    return false;
}

void unbound_reason(const char* why) {
    g_install_failed.store(false, std::memory_order_release);
    g_why.store(why ? why : kUnbound, std::memory_order_release);
    changed();
}

void set_installer(Installer install) {
    std::lock_guard lock(g_install_mu);
    g_install_failed.store(false, std::memory_order_release);
    g_installer.store(install, std::memory_order_release);
    changed();
}

bool install_failed() { return g_install_failed.load(std::memory_order_acquire); }

bool usable(const char** why, bool* installed) {
    const bool now = g_bound.load(std::memory_order_acquire);
    if (installed) *installed = now;
    if (g_remote.load(std::memory_order_acquire)) {
        if (why) *why = kRemote;
        return false;
    }
    if (now || g_installer.load(std::memory_order_acquire)) return true;
    if (why) *why = g_why.load(std::memory_order_acquire);
    return false;
}

uint64_t generation() { return g_generation.load(std::memory_order_acquire); }

void remote_session(bool remote) {
    if (g_remote.exchange(remote, std::memory_order_acq_rel) != remote) changed();
}
bool remote_session() { return g_remote.load(std::memory_order_acquire); }

void observe(const Observation& o, const Game& g) {
    std::unique_lock lock(g_mu, std::try_to_lock);
    if (!lock.owns_lock()) {
        g_skipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    Request& r = g_req;
    if (!g_bound.load(std::memory_order_relaxed) || !open(r) || !o.record || !o.entity) return;
    const uint64_t now = now_ms();
    expire(r, now);
    if (!open(r) || o.session != r.session) return;
    if (r.last_step == o.step && r.seen) return;  // one count per step
    r.last_step = o.step;
    g_watch_session.store(o.session, std::memory_order_release);
    g_watch_entity.store(o.entity, std::memory_order_release);
    if (r.state == KILN_SKILL_INPUT_QUEUED && (!g.ready || !g.ready(g.ctx, o.world, o.entity))) {
        r.seen = false;
        r.stable = 0;
        return;
    }
    visit(o, g, g_layout, r, now);
}

bool wanted(KilnEntity* entity) {
    const KilnEntity e = g_watch_entity.load(std::memory_order_acquire);
    if (!e || !g_bound.load(std::memory_order_acquire)) return false;
    if (entity) *entity = e;
    return true;
}

void publish_consumed(KilnEntity entity, uint32_t version, uint32_t client_session) {
    g_consumed.store(static_cast<uint64_t>(entity) << 32 | version, std::memory_order_release);
    g_consumed_session.store(client_session, std::memory_order_release);
    g_consumed_ms.store(now_ms(), std::memory_order_release);
    const uint32_t watch = g_watch_version.load(std::memory_order_acquire);
    if (watch && version == watch && client_session == g_watch_session.load(std::memory_order_acquire) &&
        entity == g_watch_entity.load(std::memory_order_acquire))
        g_watch_hit.store(watch, std::memory_order_release);
}

void consumed_gone() { g_consumed_ms.store(0, std::memory_order_release); }

void session_ended(uint32_t session) {
    std::lock_guard lock(g_mu);
    if (session > g_ended) g_ended = session;
    if (open(g_req) && g_req.session <= session) finish(g_req, KILN_SKILL_INPUT_CANCELLED);
}

void owner_gone(KilnOwner owner) {
    if (owner == 0) return;
    std::lock_guard lock(g_mu);
    if (g_req.owner == owner && g_req.state == KILN_SKILL_INPUT_QUEUED) finish(g_req, KILN_SKILL_INPUT_CANCELLED);
}

Stats stats() {
    return {g_skipped.load(std::memory_order_relaxed), g_faults.load(std::memory_order_relaxed),
            g_installs.load(std::memory_order_relaxed), g_written.load(std::memory_order_relaxed)};
}

void set_clock_for_tests(uint64_t (*ms)()) { g_clock.store(ms ? ms : &steady_ms, std::memory_order_relaxed); }

void reset_for_tests() {
    std::lock_guard install(g_install_mu);
    g_installer.store(nullptr, std::memory_order_release);
    g_install_failed.store(false, std::memory_order_release);
    g_remote.store(false, std::memory_order_release);
    g_installs.store(0, std::memory_order_relaxed);
    changed();
    std::lock_guard lock(g_mu);
    g_req = {};
    g_next_id = g_ended = 0;
    g_layout = {};
    g_bound.store(false, std::memory_order_release);
    g_why.store(kUnbound, std::memory_order_release);
    g_skipped.store(0, std::memory_order_relaxed);
    g_faults.store(0, std::memory_order_relaxed);
    g_written.store(0, std::memory_order_relaxed);
    g_watch_entity.store(0, std::memory_order_relaxed);
    g_watch_version.store(0, std::memory_order_relaxed);
    g_watch_hit.store(0, std::memory_order_relaxed);
    g_watch_session.store(0, std::memory_order_relaxed);
    g_consumed_session.store(0, std::memory_order_relaxed);
    g_consumed.store(0, std::memory_order_relaxed);
    g_consumed_ms.store(0, std::memory_order_relaxed);
}

std::mutex& mutex_for_tests() { return g_mu; }

}  // namespace kiln::skill_input
