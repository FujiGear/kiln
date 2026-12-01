// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.damage, 0.2.0-dev.32.9: four mid links inside the game's applyDamage are behaviour hooks D7; the only writes are that call's own eax and crit byte, decided by Kiln.Combat's handlers, not game data a mod writes)
// kiln.combat.damage (native/core/abi/services/kiln_combat_damage.h; Kiln.Combat's Combat.OnDamageCalculated): the end of
// the game's damage computation (kiln#174). Published by kiln-combat.dll next to kiln.combat.
//
// sigdb feature combat.damage_calc (sigdb/symbols/server.d/combat-damage.json) gives applyDamage's four mid sites and the
// frame slots they read; damage_core.h is what they do (host-tested). The links go in through kiln.hooks the first time a
// dispatcher is set (checked: no game thread inside the bytes they replace), never before, and stay for the process; with
// no dispatcher each one returns at once.
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "damage_core.h"
#include "kiln_api.h"
#include "kiln_hook.hpp"
#include "services/kiln_caps.h"
#include "services/kiln_combat_damage.h"

namespace kc::damage {
void boot(const KilnApi* api, KilnOwner owner);
}  // namespace kc::damage

namespace {
using namespace kc::damage;

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
Layout g_L;
uintptr_t g_raw = 0, g_hit = 0, g_target = 0, g_final = 0;
bool g_available = false;
std::atomic<bool> g_installed{false};
std::atomic<const Dispatch*> g_dispatch{nullptr};
Counters g_c;
std::mutex g_mu;          // installation, the detail text
std::string g_detail;     // why available / installed is 0
kiln::MidHook2 g_raw_hook, g_hit_hook, g_target_hook, g_final_hook;
thread_local Stage t_stage;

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
void hk_raw(KilnRegisters& r) {
    if (g_dispatch.load(std::memory_order_acquire)) on_raw(t_stage, r, g_L);
}
void hk_hit(KilnRegisters& r) {
    if (g_dispatch.load(std::memory_order_acquire)) on_hit(t_stage, r, g_L);
}
void hk_target(KilnRegisters& r) {
    if (g_dispatch.load(std::memory_order_acquire)) on_target(t_stage, r, g_L);
}
void hk_final(KilnRegisters& r) {
    const Dispatch* d = g_dispatch.load(std::memory_order_acquire);
    const uint64_t faults = g_c.faults.load(std::memory_order_relaxed), slow = g_c.slow.load(std::memory_order_relaxed);
    on_final(t_stage, r, g_L, d, &guarded, g_c);
    const uint64_t f2 = g_c.faults.load(std::memory_order_relaxed), s2 = g_c.slow.load(std::memory_order_relaxed);
    if (f2 != faults && f2 <= 3) LOGW("the dispatcher faulted (fault %llu): the game's result stood", static_cast<unsigned long long>(f2));
    if (s2 != slow && s2 <= 5) LOGW("the dispatcher took over 0.2 ms (slow call %llu)", static_cast<unsigned long long>(s2));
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
    const bool ok = install(g_final_hook, g_final, &hk_final, "combat/DamageFinal") &&
                    install(g_target_hook, g_target, &hk_target, "combat/DamageTarget") &&
                    install(g_hit_hook, g_hit, &hk_hit, "combat/DamageHit") &&
                    install(g_raw_hook, g_raw, &hk_raw, "combat/DamageRaw");
    if (!ok) {
        g_raw_hook.revoke(), g_hit_hook.revoke(), g_target_hook.revoke(), g_final_hook.revoke();
        g_detail = "a mid link inside applyDamage could not be installed (kiln.log)";
        return false;
    }
    g_installed.store(true);
    LOGI("links in: applyDamage raw %p, hit %p, target %p, final %p", reinterpret_cast<void*>(g_raw),
         reinterpret_cast<void*>(g_hit), reinterpret_cast<void*>(g_target), reinterpret_cast<void*>(g_final));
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
    if (!install_links()) return KILN_ERR_UNAVAILABLE;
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
    out->calls = g_c.calls.load(), out->dispatched = g_c.dispatched.load();
    out->amount_changed = g_c.amount_changed.load(), out->crit_changed = g_c.crit_changed.load();
    out->partial = g_c.partial.load(), out->faults = g_c.faults.load(), out->slow = g_c.slow.load();
    std::lock_guard lock(g_mu);
    std::snprintf(out->detail, sizeof out->detail, "%s", g_detail.c_str());
    return KILN_OK;
}

const KilnCombatDamageApi kTable = {{sizeof(KilnCombatDamageApi), KILN_COMBAT_DAMAGE_VERSION}, &t_set_dispatcher, &t_status};

bool sym(const char* name, uintptr_t* out) { return g_api->symbol(KilnStr{name, std::strlen(name)}, out) == KILN_OK && *out; }
bool cst(const char* name, int64_t* out) { return g_api->constant(KilnStr{name, std::strlen(name)}, out) == KILN_OK; }

// Every slot within the frame the prologue builds (sub rsp 0x7c8, rbp = entry rsp - 0x708): a value outside means a
// changed function, not a usable layout.
bool resolve() {
    if (!g_api->feature(KilnStr{kRow, sizeof kRow - 1})) {
        g_detail = "sigdb combat.damage_calc did not resolve on this build (applyDamage's sites or frame slots)";
        return false;
    }
    int64_t v[11] = {};
    static const char* const kNames[11] = {"combat/dmg.vec_a", "combat/dmg.vec_b", "combat/dmg.raw", "combat/dmg.attack_mod",
                                           "combat/dmg.attack_mod_off", "combat/dmg.healing", "combat/dmg.ctx", "combat/dmg.crit",
                                           "combat/dmg.immune", "combat/dmg.ctx_impact", "combat/dmg.ctx_program"};
    for (int i = 0; i < 11; ++i)
        if (!cst(kNames[i], &v[i])) {
            g_detail = std::string("sigdb constant ") + kNames[i] + " is missing";
            return false;
        }
    g_L.vec_a = disp8(v[0]), g_L.vec_b = static_cast<int32_t>(v[1]), g_L.raw = disp8(v[2]);
    g_L.attack_mod = disp8(v[3]), g_L.attack_mod_off = disp8(v[4]), g_L.healing = static_cast<int32_t>(v[5]);
    g_L.ctx = static_cast<int32_t>(v[6]), g_L.crit = disp8(v[7]), g_L.immune = disp8(v[8]);
    g_L.ctx_impact = disp8(v[9]), g_L.ctx_program = disp8(v[10]);
    const auto in_frame = [](int32_t d, int32_t size) { return d >= -0x700 && d + size <= 0x730; };
    const auto in_stack = [](int32_t d) { return d >= 0 && d < 0x80; };
    if (!in_frame(g_L.vec_a, 52) || !in_frame(g_L.vec_b, 52) || !in_frame(g_L.raw, 4) || !in_frame(g_L.attack_mod, 8) ||
        !in_frame(g_L.attack_mod_off, 1) || !in_frame(g_L.healing, 1) || !in_frame(g_L.ctx, 8) || !in_stack(g_L.crit) ||
        !in_stack(g_L.immune) || g_L.ctx_impact < 0 || g_L.ctx_program < 0 ||
        g_L.vec_a == g_L.vec_b) {
        g_detail = "applyDamage's frame slots on this build are not the layout kiln.combat.damage reads";
        return false;
    }
    if (!sym("combat/DamageRaw", &g_raw) || !sym("combat/DamageHit", &g_hit) || !sym("combat/DamageTarget", &g_target) ||
        !sym("combat/DamageFinal", &g_final)) {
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

void boot(const KilnApi* api, KilnOwner owner) {
    g_api = api;
    g_owner = owner;
    QueryPerformanceFrequency(&g_freq);
    {
        std::lock_guard lock(g_mu);
        g_available = resolve();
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

}  // namespace kc::damage
