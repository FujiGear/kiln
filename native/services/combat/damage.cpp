// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.damage, 0.2.0-dev.32.9: six mid links inside the game's applyDamage only read; the decided amount and crit flag go into the step's pending hits in kiln.combat's conclusion hook, behaviour hooks D7, decided by Kiln.Combat's handlers, not game data a mod writes)
// kiln.combat.damage (native/core/abi/services/kiln_combat_damage.h; Kiln.Combat's Combat.OnDamageCalculated): the end of
// the game's damage computation (kiln#174). Published by kiln-combat.dll next to kiln.combat.
//
// sigdb feature combat.damage_calc (sigdb/symbols/server.d/combat-damage.json) gives applyDamage's four frame-read sites, its two allocation handoffs, and the
// frame slots they read; damage_core.h is what they do (host-tested): they read each call's parts into the stash. The
// dispatcher runs in kiln.combat's conclusion hook (land_step, below): once per hit that lands, never for the repeats a
// zone spell computes several times a step. The links go in through kiln.hooks the first time a dispatcher is set
// (checked: no game thread inside the bytes they replace), never before, and stay for the process; with no dispatcher
// each one returns at once.
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "damage_core.h"
#include "kiln_api.h"
#include "kiln_game_enum.hpp"
#include "kiln_hook.hpp"
#include "services/kiln_caps.h"
#include "services/kiln_combat_damage.h"

namespace kc::damage {
void boot(const KilnApi* api, KilnOwner owner, bool hits, bool (*pending_index)(uintptr_t record, uint32_t* index));
Landings land_step(uint8_t* data, uint64_t count, const HitLayout& layout, bool (*already_hit)(void* user, uint32_t impact, uint32_t target),
               void* user);
}  // namespace kc::damage

namespace {
using namespace kc::damage;

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
Layout g_L;
uintptr_t g_raw = 0, g_hit = 0, g_target = 0, g_final = 0, g_queued = 0, g_queued_fallback = 0;
bool (*g_pending_index)(uintptr_t record, uint32_t* index) = nullptr;
bool g_available = false;
std::atomic<bool> g_installed{false};
std::atomic<bool> g_capture{false};
std::unordered_map<uint64_t, std::array<float, kTypes>> g_event_parts;  // tick only
std::atomic<const Dispatch*> g_dispatch{nullptr};
Counters g_c;
Stash g_stash;
std::atomic<uint32_t> g_bit_blocked{0}, g_bit_crit{0}, g_bit_immune{0}, g_bit_backstab{0}, g_bit_visceral{0};  // keen::ecs::HitEventFlags, from kiln.types
std::mutex g_mu;          // installation, the detail text
std::string g_detail;     // why available / installed is 0
kiln::MidHook2 g_raw_hook, g_hit_hook, g_target_hook, g_final_hook, g_queued_hook, g_queued_fallback_hook;
thread_local Stage t_stage;
thread_local KilnDamageHit t_pending;
thread_local uintptr_t t_pending_frame = 0;

constexpr char kRow[] = "combat.damage_calc";

void logf(int32_t level, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (static_cast<size_t>(n) >= sizeof buf) n = sizeof buf - 1;
    g_api->log(g_owner, level, KilnStr{buf, static_cast<size_t>(n)});
}
#define LOGW(...) logf(KILN_LOG_WARN, "damage: " __VA_ARGS__)
#define LOGI(...) logf(KILN_LOG_INFO, "damage: " __VA_ARGS__)

// The dispatcher under SEH (no C++ object with a destructor in this frame, as __try requires).
LARGE_INTEGER g_freq{};
bool guarded(KilnDamageFn fn, KilnDamageHit* hit, void* user, uint64_t* elapsed_ns) {
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    bool ok = true;
    __try {
        fn(hit, user);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    QueryPerformanceCounter(&b);
    *elapsed_ns = g_freq.QuadPart ? static_cast<uint64_t>((b.QuadPart - a.QuadPart) * 1000000000.0 / g_freq.QuadPart) : 0;
    return ok;
}

// ---- the mid links (the game's Impact thread) ----
bool active() { return g_capture.load(std::memory_order_acquire) || g_dispatch.load(std::memory_order_acquire); }
void hk_raw(KilnRegisters& r) {
    t_pending_frame = 0;
    if (active()) on_raw(t_stage, r, g_L);
}
void hk_hit(KilnRegisters& r) {
    if (active()) on_hit(t_stage, r, g_L);
}
void hk_target(KilnRegisters& r) {
    if (active()) on_target(t_stage, r, g_L);
}
void hk_final(KilnRegisters& r) {
    if (!active()) {
        t_stage.seen = 0;
        return;
    }
    KilnDamageHit h;
    if (on_final(t_stage, r, g_L, &h)) {
        t_pending = h;
        t_pending_frame = r.rbp;
        g_c.computed.fetch_add(1, std::memory_order_relaxed);
    }
}

void hk_queued(KilnRegisters& r) {
    if (t_pending_frame != r.rbp) return;
    t_pending_frame = 0;
    uint32_t index = 0;
    if (active() && g_pending_index && g_pending_index(r.rax, &index)) {
        t_pending.reserved0 = index;
        g_stash.put(t_pending);
    }
}

// ---- installation (tick thread, under g_mu) ----
bool install(kiln::MidHook2& h, uintptr_t at, void (*fn)(KilnRegisters&), const char* label) {
    const KilnHooksApi* hv = kiln::hooks_v2(g_api);
    const bool checked = hv && hv->header.size >= offsetof(KilnHooksApi, mid2_checked) + sizeof(void*) && hv->mid2_checked;
    const bool ok = checked ? h.install_checked(g_api, g_owner, at, fn, label) : h.install(g_api, g_owner, at, fn, label);
    if (!ok) LOGW("mid link %s at %p failed (%s)", label, reinterpret_cast<void*>(at), h.error());
    return ok;
}

bool install_links() {
    if (g_installed.load()) return true;
    // the last site first: a call that passes a link installed before the others finds no stage and is not dispatched
    const bool ok = install(g_queued_fallback_hook, g_queued_fallback, &hk_queued, "combat/DamageQueuedFallback") &&
                    install(g_queued_hook, g_queued, &hk_queued, "combat/DamageQueued") &&
                    install(g_final_hook, g_final, &hk_final, "combat/DamageFinal") &&
                    install(g_target_hook, g_target, &hk_target, "combat/DamageTarget") &&
                    install(g_hit_hook, g_hit, &hk_hit, "combat/DamageHit") &&
                    install(g_raw_hook, g_raw, &hk_raw, "combat/DamageRaw");
    if (!ok) {
        g_raw_hook.revoke(), g_hit_hook.revoke(), g_target_hook.revoke(), g_final_hook.revoke(), g_queued_hook.revoke(), g_queued_fallback_hook.revoke();
        g_detail = "a mid link inside applyDamage could not be installed (kiln.log)";
        return false;
    }
    g_installed.store(true);
    LOGI("links in: applyDamage raw %p, hit %p, target %p, final %p", reinterpret_cast<void*>(g_raw),
         reinterpret_cast<void*>(g_hit), reinterpret_cast<void*>(g_target), reinterpret_cast<void*>(g_final));
    return true;
}

bool prepare() {
    if (!g_bit_crit.load()) {  // the record's flag bits by name from the build's reflection (kiln.types loads late)
        const KilnTypesApi* t = kiln::game_enum::types(g_api);
        const uint64_t blocked = kiln::game_enum::bit(t, "keen::ecs::HitEventFlags", "WasBlocked");
        const uint64_t crit = kiln::game_enum::bit(t, "keen::ecs::HitEventFlags", "WasCrit");
        const uint64_t immune = kiln::game_enum::bit(t, "keen::ecs::HitEventFlags", "WasImmune");
        if (!crit || !blocked || !immune) {
            g_detail = t ? "keen::ecs::HitEventFlags has no WasCrit / WasBlocked / WasImmune on this build (kiln.types)"
                         : "kiln.types is not loaded: the hit record's flag bits are read from the build's reflection";
            return false;
        }
        g_bit_blocked.store(static_cast<uint32_t>(blocked)), g_bit_immune.store(static_cast<uint32_t>(immune));
        g_bit_crit.store(static_cast<uint32_t>(crit));
        // informative only: a build without them reports no backstab / visceral flag
        g_bit_backstab.store(static_cast<uint32_t>(kiln::game_enum::bit(t, "keen::ecs::HitEventFlags", "WasBackstab")));
        g_bit_visceral.store(static_cast<uint32_t>(kiln::game_enum::bit(t, "keen::ecs::HitEventFlags", "WasVisceral")));
        LOGI("hit flags from kiln.types: WasCrit 0x%llx, WasBlocked 0x%llx, WasImmune 0x%llx", static_cast<unsigned long long>(crit),
             static_cast<unsigned long long>(blocked), static_cast<unsigned long long>(immune));
    }
    if (!install_links()) return false;
    return true;
}

// ---- the table ----
KilnResult KILN_CALL t_set_dispatcher(KilnDamageFn fn, void* user) {
    if (!g_api->on_tick_thread()) return KILN_ERR_WRONG_THREAD;
    if (!g_available) return KILN_ERR_UNAVAILABLE;
    if (!fn) {
        g_dispatch.store(nullptr, std::memory_order_release);
        return KILN_OK;
    }
    std::lock_guard lock(g_mu);
    if (!prepare()) return KILN_ERR_UNAVAILABLE;
    // kept for the process: a call in flight may still read the one it loaded (dispatchers change a handful of times)
    g_dispatch.store(new Dispatch{fn, user}, std::memory_order_release);
    return KILN_OK;
}

KilnResult KILN_CALL t_status(KilnDamageStatus* out) {
    if (!out || out->size < sizeof(KilnDamageStatus)) return KILN_ERR_INVALID_ARGUMENT;
    *out = KilnDamageStatus{};
    out->size = sizeof *out;
    out->available = g_available;
    out->installed = g_installed.load();
    out->dispatcher = g_dispatch.load() != nullptr;
    out->computed = g_c.computed.load(), out->dispatched = g_c.dispatched.load();
    out->repeats = g_c.repeats.load(), out->unmatched = g_c.unmatched.load();
    out->amount_changed = g_c.amount_changed.load(), out->crit_changed = g_c.crit_changed.load();
    out->partial = g_c.partial.load(), out->faults = g_c.faults.load(), out->slow = g_c.slow.load();
    std::lock_guard lock(g_mu);
    std::snprintf(out->detail, sizeof out->detail, "%s", g_detail.c_str());
    return KILN_OK;
}

KilnResult KILN_CALL t_event_parts(uint64_t id, float* out, uint32_t count) {
    if (!g_api->on_tick_thread()) return KILN_ERR_WRONG_THREAD;
    if (!out || count < kTypes) return KILN_ERR_INVALID_ARGUMENT;
    auto it = g_event_parts.find(id);
    if (it == g_event_parts.end()) return KILN_ERR_NOT_FOUND;
    std::memcpy(out, it->second.data(), kTypes * sizeof(float));
    return KILN_OK;
}

const KilnCombatDamageApi kTable = {{sizeof(KilnCombatDamageApi), KILN_COMBAT_DAMAGE_VERSION}, &t_set_dispatcher, &t_status, &t_event_parts};

bool sym(const char* name, uintptr_t* out) { return g_api->symbol(KilnStr{name, std::strlen(name)}, out) == KILN_OK && *out; }
bool cst(const char* name, int64_t* out) { return g_api->constant(KilnStr{name, std::strlen(name)}, out) == KILN_OK; }

// The captures as signed displacements; the two vectors and the stack bytes must be distinct slots (sigdb's votes check
// the values themselves).
bool resolve() {
    if (!g_api->feature(KilnStr{kRow, sizeof kRow - 1})) {
        g_detail = "sigdb combat.damage_calc did not resolve on this build (applyDamage's sites or frame slots)";
        return false;
    }
    int64_t v[12] = {};
    static const char* const kNames[12] = {"combat/dmg.vec_a", "combat/dmg.vec_b", "combat/dmg.raw", "combat/dmg.attack_mod",
                                           "combat/dmg.attack_mod_off", "combat/dmg.healing", "combat/dmg.ctx", "combat/dmg.crit",
                                           "combat/dmg.immune", "combat/dmg.ctx_impact", "combat/dmg.ctx_program", "combat/dmg.player_limit"};
    for (int i = 0; i < 12; ++i)
        if (!cst(kNames[i], &v[i])) {
            g_detail = std::string("sigdb constant ") + kNames[i] + " is missing";
            return false;
        }
    g_L.vec_a = disp8(v[0]), g_L.vec_b = static_cast<int32_t>(v[1]), g_L.raw = disp8(v[2]);
    g_L.attack_mod = disp8(v[3]), g_L.attack_mod_off = disp8(v[4]), g_L.healing = static_cast<int32_t>(v[5]);
    g_L.ctx = static_cast<int32_t>(v[6]), g_L.crit = disp8(v[7]), g_L.immune = disp8(v[8]);
    g_L.ctx_impact = disp8(v[9]), g_L.ctx_program = disp8(v[10]);
    g_L.player_limit = static_cast<uint32_t>(v[11]);
    if (g_L.vec_a == g_L.vec_b || g_L.crit < 0 || g_L.immune < 0 || g_L.crit == g_L.immune || g_L.ctx_impact < 0 ||
        g_L.ctx_program < 0 || v[11] < 0 || v[11] >= UINT32_MAX) {
        g_detail = "applyDamage's frame slots on this build are not the layout kiln.combat.damage reads";
        return false;
    }
    if (!sym("combat/DamageRaw", &g_raw) || !sym("combat/DamageHit", &g_hit) || !sym("combat/DamageTarget", &g_target) ||
        !sym("combat/DamageFinal", &g_final) || !sym("combat/DamageQueued", &g_queued) ||
        !sym("combat/DamageQueuedFallback", &g_queued_fallback)) {
        g_detail = "a mid site of applyDamage is missing";
        return false;
    }
    return true;
}

void report_row() {
    const auto* caps = static_cast<const KilnCapsApi*>(g_api->service(KilnStr{KILN_CAPS_SERVICE, std::strlen(KILN_CAPS_SERVICE)}, 1));
    if (!caps || !caps->report) return;
    const std::string text = g_available ? "the end of the game's damage computation (applyDamage) can be read and changed"
                                         : g_detail;
    caps->report(g_owner, KilnStr{kRow, sizeof kRow - 1}, g_available ? KILN_CAP_AVAILABLE : KILN_CAP_UNAVAILABLE,
                 g_available ? KILN_CAP_REASON_NONE : KILN_CAP_REASON_SYMBOL_MISSING, KilnStr{text.data(), text.size()});
}

}  // namespace

namespace kc::damage {

void boot(const KilnApi* api, KilnOwner owner, bool hits, bool (*pending_index)(uintptr_t record, uint32_t* index)) {
    g_pending_index = pending_index;
    g_api = api;
    g_owner = owner;
    QueryPerformanceFrequency(&g_freq);
    {
        std::lock_guard lock(g_mu);
        g_available = resolve();
        if (g_available && !hits) {
            g_available = false;
            g_detail = "kiln.combat's conclusion hook is not in on this build (sigdb combat.hits): no point where hits land";
        }
    }
    if (g_available)
        LOGI("applyDamage sites resolved (frame: hit %d, base %d, raw %d, ctx %d; crit rsp+%d, immune rsp+%d); links go in "
             "with the first handler", g_L.vec_a, g_L.vec_b, g_L.raw, g_L.ctx, g_L.crit, g_L.immune);
    else
        LOGI("off: %s", g_detail.c_str());
    report_row();
    // published even when off: set_dispatcher answers UNAVAILABLE and status says why
    api->register_service(owner, KilnStr{KILN_COMBAT_DAMAGE_SERVICE, std::strlen(KILN_COMBAT_DAMAGE_SERVICE)}, &kTable);
}

// kiln.combat's conclusion hook, before anything else touches the step's pending list (worker thread, no kiln.combat lock
// held): the hits that land get the dispatcher, the parts of the step's applyDamage calls are let go.
Landings land_step(uint8_t* data, uint64_t count, const HitLayout& layout, bool (*already_hit)(void* user, uint32_t impact, uint32_t target),
               void* user) {
    const Dispatch* d = g_dispatch.load(std::memory_order_acquire);
    const std::vector<KilnDamageHit> parts = g_stash.take();  // drain even an empty pending step
    Landings out;
    if ((!d && !g_capture.load()) || parts.empty() || !data || !count) return out;
    HitLayout L = layout;
    L.blocked = g_bit_blocked.load(), L.crit = g_bit_crit.load(), L.immune = g_bit_immune.load();
    L.backstab = g_bit_backstab.load(), L.visceral = g_bit_visceral.load();
    const uint64_t faults = g_c.faults.load(std::memory_order_relaxed), slow = g_c.slow.load(std::memory_order_relaxed);
    land(data, count, L, [&](uint32_t impact, uint32_t target) { return already_hit(user, impact, target); }, parts, d,
         &guarded, g_c, g_capture.load() ? &out : nullptr);
    const uint64_t f2 = g_c.faults.load(std::memory_order_relaxed), s2 = g_c.slow.load(std::memory_order_relaxed);
    if (f2 != faults && f2 <= 3) LOGW("the dispatcher faulted (fault %llu): the game's result stood", static_cast<unsigned long long>(f2));
    if (s2 != slow && s2 <= 5) LOGW("the dispatcher took over 0.2 ms (slow call %llu)", static_cast<unsigned long long>(s2));
    return out;
}

void capture_events(bool enabled) {
    if (!enabled) {
        g_capture.store(false, std::memory_order_release);
        return;
    }
    if (g_capture.load() || !g_available) return;
    std::lock_guard lock(g_mu);
    if (prepare()) g_capture.store(true, std::memory_order_release);
}
void clear_events() { g_event_parts.clear(); }
void remember_event(uint64_t id, const float* final_value) {
    auto& out = g_event_parts[id];
    std::memcpy(out.data(), final_value, kTypes * sizeof(float));
}
void world_reset() {
    g_stash.take();
    clear_events();
}

}  // namespace kc::damage
