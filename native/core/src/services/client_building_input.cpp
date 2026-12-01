// SPDX-License-Identifier: MIT
// kiln.client's building input (client_building_input.h says what and how).
// Adapted from ShroudForge (MIT, Copyright (c) 2026 bonsaibauer): modules/game-runtime/native/player-input/
// apply_building_input.cpp of ShroudForge 1.7.9.
#include "client_building_input.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

#include "kiln_game_enum.hpp"

namespace kiln::building_input {
namespace {

constexpr uint64_t kQueueMs = 5000;          // a request not emitted by then times out (a pressed one still releases)
constexpr uint64_t kDismantleHoldMs = 1200;  // a dismantle is held this long, written again at every visit
// A press its input never came back for (the local player's entity or its ClientPlayerInput changed before the release)
// ends this long after the press, unreleased: the slot is not kept for the rest of the session. A release comes one input
// version after the press (a dismantle's 1.2 s later); the game's own input writer rewrites every digital bit each step.
constexpr uint64_t kUnreleasedMs = 10000;

// keen::WorldTransform: position in Q32.32 metres, quaternion x y z w, scale.
struct Transform {
    int64_t position[3];
    float rotation[4];
    float scale[3];
    uint32_t padding;
};
static_assert(sizeof(Transform) == 56, "keen::WorldTransform is 56 bytes");

struct Command {
    uint32_t id = 0, status = KILN_BUILDING_INPUT_UNKNOWN, terminal = 0;  // terminal: what a pressed one ends as
    uint32_t kind = 0, player = 0, item = 0, material = 0, slot = 0, target = 0;
    uint32_t session = 0, pressed_version = 0;
    KilnOwner owner = 0;
    Transform transform{};
    uint64_t queued_at = 0, pressed_at = 0;
    uintptr_t input = 0;  // the ClientPlayerInput that took the press: the only one released
};

uint64_t steady_ms() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

const char* const kUnbound =
    "no verified client input observation point on this game build: sigdb has no client.input_observation (the local "
    "input writer's observation point, the client world's step and the ClientPlayerInput layout) for it";

std::atomic<uint64_t (*)()> g_clock{&steady_ms};
std::mutex g_mu;  // the slot below; never held across a call out of this file
Command g_cmd;
uint32_t g_next_id = 0;
uint32_t g_ended = 0;  // the newest client session whose world stopped
Layout g_layout{};
const char* const kInstallFailed = "hooking the local input observation point failed (kiln.log says why)";
const char* const kInstallThrew = "hooking the local input observation point failed at the first request: it threw";

std::atomic<bool> g_bound{false};
std::atomic<const char*> g_why{kUnbound};  // bound()'s answer while unbound
std::atomic<uint64_t> g_skipped{0}, g_faults{0};
std::atomic<uint64_t> g_installs{0};  // installer calls that returned (written under g_install_mu)
std::mutex g_install_mu;  // one install at a time; taken before g_mu (bind), never inside it
std::atomic<Installer> g_installer{nullptr};
std::atomic<bool> g_install_failed{false};
std::atomic<uint64_t> g_generation{1};

void changed() { g_generation.fetch_add(1, std::memory_order_acq_rel); }

// The first submit's install (the lazy producer, client_building_input.h). True when the producer is bound.
bool install_once() {
    // An attempt that ended while this submit waited for the mutex answers for it too: a burst of first submits spends
    // one attempt, and a later submit tries again.
    const uint64_t seen = g_installs.load(std::memory_order_acquire);
    std::lock_guard install(g_install_mu);
    if (g_bound.load(std::memory_order_acquire)) return true;  // another submit installed it meanwhile
    const Installer install_fn = g_installer.load(std::memory_order_acquire);
    if (!install_fn) return false;  // a failed install before this one (final), or none
    if (g_installs.load(std::memory_order_relaxed) != seen) return false;  // refused while this one waited
    const uint64_t attempt = seen + 1;
    Layout layout{};
    const char* why = nullptr;
    Install result = Install::Failed;
    try {  // the caller is a mod's thread: nothing the install throws leaves submit
        result = install_fn(&layout, &why);
    } catch (...) {
        why = kInstallThrew;
    }
    g_installs.store(attempt, std::memory_order_release);
    if (result == Install::Bound) {
        // The installer stays: a submit that read "not bound" meanwhile finds it, waits here and finds the producer
        // bound (dropping it first would answer that submit unavailable).
        bind(&layout);
        return true;
    }
    if (result == Install::Again && attempt < kInstallAttempts) return false;  // nothing written; a later submit tries
    g_install_failed.store(true, std::memory_order_release);  // before the installer goes: usable() false implies it
    g_why.store(why ? why : kInstallFailed, std::memory_order_release);
    g_installer.store(nullptr, std::memory_order_release);
    changed();
    return false;
}

uint64_t now_ms() { return g_clock.load(std::memory_order_relaxed)(); }
bool open(const Command& c) { return c.status == KILN_BUILDING_INPUT_QUEUED || c.status == KILN_BUILDING_INPUT_PRESSED; }
uint32_t shown(const Command& c) { return c.terminal ? c.terminal : c.status; }
uint64_t bit(uint8_t n) { return n < 64 ? uint64_t{1} << n : 0; }

// The request's fields, by the source's rules (KfcRuntimeWorldBuildingInput). The source does this math in long double,
// which is double on its Windows compilers; double here keeps the same results on every compiler.
bool convert(const KilnBuildingInput& in, Command& out) {
    const uint32_t kind = in.action;
    if (!in.player || kind > KILN_BUILDING_ACTION_DISMANTLE || in.slot > 255 || in.reserved ||
        (kind == KILN_BUILDING_ACTION_SELECT && !in.item_id) ||
        (kind == KILN_BUILDING_ACTION_DISMANTLE) != (in.target_entity_id != 0))
        return false;
    out.kind = kind;
    out.player = in.player;
    out.item = in.item_id;
    out.material = in.material_item_id;
    out.slot = in.slot;
    out.target = in.target_entity_id;
    out.transform = {};
    if (kind == KILN_BUILDING_ACTION_PLACE || kind == KILN_BUILDING_ACTION_REMOVE || kind == KILN_BUILDING_ACTION_DISMANTLE) {
        double norm = 0;
        for (double r : in.rotation) {
            if (!std::isfinite(r)) return false;
            norm += r * r;
        }
        if (!std::isfinite(norm) || norm < 1e-12) return false;
        const double length = std::sqrt(norm);
        for (int i = 0; i < 4; ++i) out.transform.rotation[i] = static_cast<float>(in.rotation[i] / length);
        for (int i = 0; i < 3; ++i) {
            const double fixed = std::ldexp(in.position[i], 32);
            if (!std::isfinite(fixed) || fixed <= static_cast<double>(INT64_MIN) || fixed >= static_cast<double>(INT64_MAX) ||
                !std::isfinite(in.scale[i]) || in.scale[i] <= 0 || in.scale[i] > 1024)
                return false;
            out.transform.position[i] = static_cast<int64_t>(std::llround(fixed));
            out.transform.scale[i] = static_cast<float>(in.scale[i]);
        }
    }
    return true;
}

// The source's 5 s rule, at every submit, status and visit; and the end of a press never released (kUnreleasedMs).
// `now` may be older than the request (a submit reads the clock before it takes the slot): then nothing has expired.
void expire(Command& c, uint64_t now) {
    if (now <= c.queued_at || now - c.queued_at <= kQueueMs) return;
    if (c.status == KILN_BUILDING_INPUT_QUEUED) {
        c.status = KILN_BUILDING_INPUT_TIMEOUT;
    } else if (c.status == KILN_BUILDING_INPUT_PRESSED) {
        c.terminal = KILN_BUILDING_INPUT_TIMEOUT;  // still released at its next input
        if (now > c.pressed_at && now - c.pressed_at > kUnreleasedMs) c.status = c.terminal;
    }
}

void fault(Command& c) {
    c.status = KILN_BUILDING_INPUT_CANCELLED;
    g_faults.fetch_add(1, std::memory_order_relaxed);
}

// Both verdict words (primary, then secondary) without the verdict bits (Layout::verdict: the four keen::ecs::CursorFlag
// bits the game's server takes from the player's own cursor: server_cursor_no_prediction ORs them into ServerCursor's
// flags after judging the received transforms itself; a placement runs only when those flags are 0. InvalidCursorTransform,
// AreaOccupied, InvalidSurfaceNormal, DisableCursor: 0, 8, 10, 15 on 26430625, DisableCursor 16 on 27054636. They are the
// verdict on the player's crosshair, not on a mod's transform: the server judges the transform's occupancy and the
// character's state itself; only the surface normal is the client's check alone (docs/re/client.md, "The cursor's
// verdict")), every other bit as the game left it; written only when one of them is set. False when a copy faulted.
// Nothing on a build without the words or the bits (cursor_flags or verdict 0).
bool clear_verdict(const Observation& o, const Memory& m, const Layout& l) {
    if (!l.cursor_flags || !l.verdict) return true;
    uint32_t words[2];
    if (!m.read(m.ctx, words, o.record + l.cursor_flags, sizeof words)) return false;
    if (!((words[0] | words[1]) & l.verdict)) return true;
    words[0] &= ~l.verdict;
    words[1] &= ~l.verdict;
    return m.write(m.ctx, o.record + l.cursor_flags, words, sizeof words);
}

// One visit to the request's own player's input (the source's apply()). g_mu is held.
void apply(const Observation& o, const Memory& m, const Layout& l, Command& c, uint64_t now) {
    uint64_t bits = 0;
    if (!m.read(m.ctx, &bits, o.record + l.digital, sizeof bits)) return fault(c);
    const auto put = [&](uint32_t offset, const void* bytes, size_t n) { return m.write(m.ctx, o.record + offset, bytes, n); };
    const Transform cursor[2] = {c.transform, c.transform};  // primary and secondary
    // The request's transform, then the verdict on it (the player's own crosshair's taken out): the two always together,
    // before the bits that press or release, so one input message carries all of them.
    const auto write_cursor = [&] { return put(l.cursor, cursor, sizeof cursor) && clear_verdict(o, m, l); };
    const uint64_t building = bit(l.mainhand) | bit(l.mainhand_tap) | bit(l.mainhand_hold) | bit(l.mainhand_release) |
                              bit(l.secondary) | bit(l.contextual) | bit(l.contextual_hold) | bit(l.undo);
    const uint64_t dismantle = bit(l.contextual) | bit(l.contextual_hold);
    if (c.status == KILN_BUILDING_INPUT_PRESSED) {
        // Released only on the input object that took the press: never redirected to another one.
        if (o.record != c.input) return;
        if (c.kind == KILN_BUILDING_ACTION_DISMANTLE && now - c.pressed_at < kDismantleHoldMs) {
            bits |= dismantle;
            if (!write_cursor() || !put(l.digital, &bits, sizeof bits)) fault(c);
            return;
        }
        // A system may visit the same input more than once per input version: the press lives until a later one.
        if (o.version == c.pressed_version) return;
        if (c.kind != KILN_BUILDING_ACTION_UNDO && !write_cursor()) return fault(c);
        bits &= ~building;
        if (c.kind == KILN_BUILDING_ACTION_PLACE) bits |= bit(l.mainhand_release);
        if (!put(l.digital, &bits, sizeof bits)) return fault(c);
        c.status = c.terminal ? c.terminal : KILN_BUILDING_INPUT_DISPATCHED;  // emitted, not acknowledged by the world
        return;
    }
    if (bits & building) return;  // the player's own building action finishes first
    if (c.kind == KILN_BUILDING_ACTION_SELECT) {
        // Data first, the version stamp last (the game picks the action up by its version).
        const auto slot = static_cast<uint8_t>(c.slot);
        if (!put(l.create + 4, &slot, 1) || !put(l.create + 8, &c.item, 4) || !put(l.create, &o.version, 4)) return fault(c);
        if (c.material) {
            // The terrain and default building material; roof and overgrowth stay the game's.
            const uint32_t materials[2] = {c.material, c.material};
            if (!put(l.stock + 4, materials, sizeof materials) || !put(l.stock, &o.version, 4)) return fault(c);
        }
        c.status = KILN_BUILDING_INPUT_DISPATCHED;
    } else {
        if (c.kind == KILN_BUILDING_ACTION_DISMANTLE && !c.target) return;  // submit refuses it; never pressed without one
        // The request's transform, and the player's own cursor's verdict without the four bits the server takes from
        // it (Layout::verdict; every other bit stays): the player's crosshair (on the sky, say) no longer refuses a mod's
        // placement. The game's cursor program writes the player's verdict again at its next step; nothing is restored.
        // The server still checks permission, range, recipe, occupancy and the character's state as for the player's
        // own input; the surface normal is the mod's to check.
        if (c.kind != KILN_BUILDING_ACTION_UNDO && !write_cursor()) return fault(c);
        bits |= c.kind == KILN_BUILDING_ACTION_PLACE    ? bit(l.mainhand) | bit(l.mainhand_tap)
                : c.kind == KILN_BUILDING_ACTION_REMOVE ? bit(l.secondary)
                : c.kind == KILN_BUILDING_ACTION_UNDO   ? bit(l.undo)
                                                        : dismantle;
        if (!put(l.digital, &bits, sizeof bits)) return fault(c);
        c.status = KILN_BUILDING_INPUT_PRESSED;
        c.pressed_version = o.version;
        c.pressed_at = now;
    }
    c.input = o.record;
}

// The checks status and cancel share.
KilnResult caller_ok(const Env& env, KilnOwner owner) {
    if (owner == 0) return KILN_ERR_INVALID_ARGUMENT;
    if (!env.owner_alive) return KILN_ERR_REVOKED;
    if (!env.client_side || !env.hooks) return KILN_ERR_UNAVAILABLE;
    return KILN_OK;
}

}  // namespace

KilnResult submit(const Env& env, KilnOwner owner, uint64_t expected_session, const KilnBuildingInput* input,
                  uint32_t* request_id) {
    if (request_id) *request_id = 0;
    if (!input || !request_id || input->size < sizeof(KilnBuildingInput) || owner == 0) return KILN_ERR_INVALID_ARGUMENT;
    if (!env.owner_alive) return KILN_ERR_REVOKED;
    const bool bound_now = g_bound.load(std::memory_order_acquire);
    if (!env.client_side || !env.hooks || (!bound_now && !g_installer.load(std::memory_order_acquire)))
        return KILN_ERR_UNAVAILABLE;
    Command next;
    if (!convert(*input, next)) return KILN_ERR_INVALID_ARGUMENT;
    if (!bound_now) {
        // The lazy producer's first use: only a request that could be queued now installs it (the slot's own checks
        // below still decide; a session that ends meanwhile answers stale there).
        if (!env.live_session || (expected_session && expected_session != env.live_session))
            return KILN_CLIENT_ERR_BUILDING_STALE;
        if (!install_once()) return KILN_ERR_UNAVAILABLE;
    }
    const uint64_t now = now_ms();
    {
        std::lock_guard lock(g_mu);
        if (!g_bound.load(std::memory_order_relaxed)) return KILN_ERR_UNAVAILABLE;  // stopped meanwhile
        if (!env.live_session || env.live_session <= g_ended || (expected_session && expected_session != env.live_session))
            return KILN_CLIENT_ERR_BUILDING_STALE;
        expire(g_cmd, now);
        if (open(g_cmd)) return KILN_CLIENT_ERR_BUILDING_BUSY;
        next.id = ++g_next_id;
        if (!next.id) next.id = ++g_next_id;
        next.status = KILN_BUILDING_INPUT_QUEUED;
        next.owner = owner;
        next.session = env.live_session;
        next.queued_at = now;
        g_cmd = next;
    }
    // The owner may have been revoked after env was read: its owner_gone() then ran before the request was in the slot
    // and found nothing. Asked again now (outside the slot's lock), a revoke after this answer finds the request there.
    if (env.owner_alive_now && !env.owner_alive_now(owner)) {
        owner_gone(owner);
        return KILN_ERR_REVOKED;
    }
    *request_id = next.id;
    return KILN_OK;
}

KilnResult status(const Env& env, KilnOwner owner, uint32_t request_id, uint32_t* state) {
    if (!state) return KILN_ERR_INVALID_ARGUMENT;
    *state = KILN_BUILDING_INPUT_UNKNOWN;
    if (const KilnResult rc = caller_ok(env, owner); rc != KILN_OK) return rc;
    const uint64_t now = now_ms();
    std::lock_guard lock(g_mu);
    if (!request_id || request_id != g_cmd.id || owner != g_cmd.owner) return KILN_OK;
    expire(g_cmd, now);
    *state = shown(g_cmd);
    return KILN_OK;
}

KilnResult cancel(const Env& env, KilnOwner owner, uint32_t request_id, uint32_t* cancelled) {
    if (!cancelled) return KILN_ERR_INVALID_ARGUMENT;
    *cancelled = 0;
    if (const KilnResult rc = caller_ok(env, owner); rc != KILN_OK) return rc;
    std::lock_guard lock(g_mu);
    if (!request_id || request_id != g_cmd.id || owner != g_cmd.owner) return KILN_OK;
    // A queued request never runs; a pressed one is released at its next input; a finished one stays as it ended.
    if (g_cmd.status == KILN_BUILDING_INPUT_QUEUED) g_cmd.status = KILN_BUILDING_INPUT_CANCELLED;
    else if (g_cmd.status == KILN_BUILDING_INPUT_PRESSED) g_cmd.terminal = KILN_BUILDING_INPUT_CANCELLED;
    *cancelled = 1;
    return KILN_OK;
}

const char* resolve_names(const KilnTypesApi* types, Layout* l, std::string* missing, const char** verdict_why) {
    constexpr std::string_view kInput = "keen::ecs::PlayerInputType", kFlag = "keen::ecs::CursorFlag";
    const auto note = [&](std::string_view type, std::string_view name) {
        if (!missing) return;
        if (!missing->empty()) *missing += ", ";
        *missing += std::string(type.substr(type.rfind(':') + 1)) + "." + std::string(name);
    };
    const char* verdict_off = nullptr;
    const auto keep_verdict = [&](const char* why) {
        if (!verdict_off) verdict_off = why;
        l->cursor_flags = 0;
        l->verdict = 0;
    };
    const auto done = [&](const char* why) {
        if (why) keep_verdict(why);
        if (verdict_why) *verdict_why = verdict_off;
        return why;
    };
    if (!types)
        return done("kiln.types is not loaded: the game's PlayerInputType numbers can't be read on this build, so building "
                    "input stays off");
    struct Want {
        std::string_view name;
        uint8_t* out;
    };
    const Want want[] = {
        {"MainhandAction", &l->mainhand},         {"MainhandAction_Tap", &l->mainhand_tap},
        {"MainhandAction_Hold", &l->mainhand_hold}, {"MainhandAction_Release", &l->mainhand_release},
        {"SecondaryBuildingAction", &l->secondary}, {"ContextualAction", &l->contextual},
        {"ContextualAction_Hold", &l->contextual_hold}, {"BuildingUndo", &l->undo},
    };
    bool all = true;
    for (const Want& w : want) {
        const int64_t v = game_enum::value(types, kInput, w.name);
        if (v < 0 || v > 63) {
            note(kInput, w.name);
            all = false;
            continue;
        }
        *w.out = static_cast<uint8_t>(v);
    }
    if (!all)
        return done("a keen::ecs::PlayerInputType name building input presses is not on this game build (kiln.log names it)");
    // The record's parts lie inside the build's own component (its reflected size; the verdict words after the check below).
    const uint32_t record = game_enum::type_size(types, "keen::ecs::ClientPlayerInput");
    const auto inside = [&](uint64_t at, uint64_t n) { return record && at + n <= record; };
    if (!inside(l->cursor, 112) || !inside(l->digital, 8) || !inside(l->create, 12) || !inside(l->stock, 12))
        return done("a client.input_observation offset lies outside this build's keen::ecs::ClientPlayerInput");
    if (l->cursor_flags && !inside(l->cursor_flags, 8))
        keep_verdict("the client.cursor_verdict words lie outside this build's keen::ecs::ClientPlayerInput");
    // The verdict: the four names, exactly the bits the build's server merges.
    uint32_t named = 0;
    for (std::string_view name : {"InvalidCursorTransform", "AreaOccupied", "InvalidSurfaceNormal", "DisableCursor"}) {
        const uint64_t b = game_enum::bit(types, kFlag, name, 32);
        if (!b) note(kFlag, name);
        named |= static_cast<uint32_t>(b);
    }
    if (l->cursor_flags && l->verdict != named)
        keep_verdict("the cursor-verdict bits the game's server merges are not the four CursorFlag names Kiln clears on this "
                     "build");
    if (!l->cursor_flags) l->verdict = 0;
    return done(nullptr);
}

void bind(const Layout* layout) {
    std::lock_guard lock(g_mu);
    // Installed or removed, the input path changed under an open request (the source's Reset).
    if (open(g_cmd)) g_cmd.status = KILN_BUILDING_INPUT_CANCELLED;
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
    g_install_failed.store(false, std::memory_order_release);  // a reason of the build, not of an install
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
    if (now || g_installer.load(std::memory_order_acquire)) return true;
    if (why) *why = g_why.load(std::memory_order_acquire);
    return false;
}

uint64_t generation() { return g_generation.load(std::memory_order_acquire); }

void observe(const Observation& o, const Memory& m) {
    std::unique_lock lock(g_mu, std::try_to_lock);
    if (!lock.owns_lock()) {
        g_skipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    Command& c = g_cmd;
    if (!g_bound.load(std::memory_order_relaxed) || !open(c) || !o.record) return;
    const uint64_t now = now_ms();
    expire(c, now);  // a queued request times out; a pressed one still releases, unless it was never released in time
    if (!open(c) || o.entity != c.player || o.session != c.session) return;
    apply(o, m, g_layout, c, now);
}

void session_ended(uint32_t session) {
    std::lock_guard lock(g_mu);
    if (session > g_ended) g_ended = session;
    // Its input object is gone with the world: nothing is left to release.
    if (open(g_cmd) && g_cmd.session <= session) g_cmd.status = KILN_BUILDING_INPUT_CANCELLED;
}

void owner_gone(KilnOwner owner) {
    if (owner == 0) return;
    std::lock_guard lock(g_mu);
    if (g_cmd.owner != owner) return;
    if (g_cmd.status == KILN_BUILDING_INPUT_QUEUED) g_cmd.status = KILN_BUILDING_INPUT_CANCELLED;
    else if (g_cmd.status == KILN_BUILDING_INPUT_PRESSED) g_cmd.terminal = KILN_BUILDING_INPUT_CANCELLED;
}

Stats stats() {
    return {g_skipped.load(std::memory_order_relaxed), g_faults.load(std::memory_order_relaxed),
            g_installs.load(std::memory_order_relaxed)};
}

void set_clock_for_tests(uint64_t (*ms)()) { g_clock.store(ms ? ms : &steady_ms, std::memory_order_relaxed); }

void reset_for_tests() {
    std::lock_guard install(g_install_mu);
    g_installer.store(nullptr, std::memory_order_release);
    g_install_failed.store(false, std::memory_order_release);
    g_installs.store(0, std::memory_order_relaxed);
    changed();
    std::lock_guard lock(g_mu);
    g_cmd = {};
    g_next_id = 0;
    g_ended = 0;
    g_layout = {};
    g_bound.store(false, std::memory_order_release);
    g_why.store(kUnbound, std::memory_order_release);
    g_skipped.store(0, std::memory_order_relaxed);
    g_faults.store(0, std::memory_order_relaxed);
}

void set_next_id_for_tests(uint32_t last) {
    std::lock_guard lock(g_mu);
    g_next_id = last;
}

std::mutex& mutex_for_tests() { return g_mu; }

}  // namespace kiln::building_input
