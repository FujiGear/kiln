// SPDX-License-Identifier: MIT
// gate: binder creatureState (kiln.combat.damage: what damage.cpp's mid links inside applyDamage read and write, D7; see damage.cpp)
// kiln.combat.damage (native/core/abi/services/kiln_combat_damage.h): the four mid sites inside the game's applyDamage and
// the one record they build for the dispatcher. Pure: host-tested by tests/damage_test.cpp over a fake frame, no game.
// The game side (sigdb, links, the table) is damage.cpp. Evidence: docs/re/combat.md "Damage computation".
//
// One applyDamage call passes the sites in this order on one thread (the frame pointer rbp ties them together):
//   raw    after the raw sum:   [rbp+vec_b] = the Damage config (13 floats), eax = its sum; AttackMod's float* at
//                               [rbp+attack_mod] (used when the byte [rbp+attack_mod_off] is 0)
//   hit    after the hit sum:   [rbp+vec_a] = hit, [rbp+vec_b] = base, eax = hit sum; xmm11 crit chance, xmm13 crit
//                               factor, xmm14 weapon scale, xmm15 stat scale; [rbp+healing] byte
//   target before the target:   [rbp+vec_a] = hit + crit + backstab increments
//   final  after the final sum: eax = final sum (the game uses eax next), [rbp+vec_a] = final, [rbp+vec_b] = after
//                               susceptibility; [rsp+crit] crit byte, [rsp+immune] immune byte; r12d root source, r15d
//                               target, sil attack category; [rbp+ctx] = NativeCtx* (impact id, program id)
// final builds the KilnDamageHit, runs the dispatcher and writes back what it changed: eax (not for an immune target:
// the game forces 0 there) and the crit byte. Without a dispatcher, or without the hit stage of the same call, nothing
// is read or written.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>

#include "services/kiln_combat_damage.h"
#include "services/kiln_hooks.h"

namespace kc::damage {

constexpr uint32_t kTypes = KILN_DAMAGE_TYPES;
constexpr uint32_t kMaxPlayer = 1023;  // player entities are 1..1023 (the game's own test: id - 1 < 0x3ff)

// sigdb's frame slots: signed displacements from rbp (vec_a, vec_b, raw, attack_mod, attack_mod_off, healing, ctx) or
// rsp (crit, immune), and offsets into the NativeCtx (ctx_impact, ctx_program).
struct Layout {
    int32_t vec_a = 0, vec_b = 0, raw = 0, attack_mod = 0, attack_mod_off = 0, healing = 0, ctx = 0;
    int32_t crit = 0, immune = 0, ctx_impact = 0, ctx_program = 0;
};
// A disp8 hole (sigdb d8, 0..255) as the signed displacement the instruction means.
inline int32_t disp8(int64_t v) { return v >= 0x80 && v <= 0xFF ? static_cast<int32_t>(v) - 0x100 : static_cast<int32_t>(v); }

enum : uint32_t { kSeenRaw = 1, kSeenHit = 2, kSeenTarget = 4 };

// One call's parts between its sites (thread-local in damage.cpp).
struct Stage {
    uintptr_t frame = 0;  // rbp of the call that filled it
    uint32_t seen = 0;
    float raw[kTypes] = {}, base[kTypes] = {}, hit[kTypes] = {}, pre[kTypes] = {};
    float attack_mod = 1.f, stat = 1.f, weapon = 1.f, chance = 0.f, factor = 1.f;
    int32_t raw_amount = 0, hit_amount = 0;
    uint8_t healing = 0;
};

struct Dispatch {
    KilnDamageFn fn = nullptr;
    void* user = nullptr;
};

struct Counters {
    std::atomic<uint64_t> calls{0}, dispatched{0}, amount_changed{0}, crit_changed{0}, partial{0}, faults{0}, slow{0};
};

// Runs fn(hit, user); false when it faulted (damage.cpp wraps it in SEH; the host test calls it directly).
using GuardedCall = bool (*)(KilnDamageFn fn, KilnDamageHit* hit, void* user, uint64_t* elapsed_ns);

inline float xmm_float(const KilnXmm& x) {
    float f;
    std::memcpy(&f, x.bytes, sizeof f);
    return f;
}
inline uint8_t* at(uintptr_t base, int32_t disp) { return reinterpret_cast<uint8_t*>(base + static_cast<intptr_t>(disp)); }
inline void read_vec(float* out, uintptr_t base, int32_t disp) { std::memcpy(out, at(base, disp), kTypes * sizeof(float)); }

void on_raw(Stage& st, const KilnRegisters& r, const Layout& L);
void on_hit(Stage& st, const KilnRegisters& r, const Layout& L);
void on_target(Stage& st, const KilnRegisters& r, const Layout& L);
// Returns true when the dispatcher ran.
bool on_final(Stage& st, KilnRegisters& r, const Layout& L, const Dispatch* d, GuardedCall call, Counters& c);

// --------------------------------------------------------------------------------------------------- the sites --

inline void on_raw(Stage& st, const KilnRegisters& r, const Layout& L) {
    st = Stage{};
    st.frame = r.rbp;
    read_vec(st.raw, r.rbp, L.vec_b);
    st.raw_amount = static_cast<int32_t>(static_cast<uint32_t>(r.rax));
    float* mod = nullptr;
    std::memcpy(&mod, at(r.rbp, L.attack_mod), sizeof mod);
    if (*at(r.rbp, L.attack_mod_off) == 0 && mod) st.attack_mod = *mod;  // the game's own test before its AttackMod step
    st.seen = kSeenRaw;
}

inline void on_hit(Stage& st, const KilnRegisters& r, const Layout& L) {
    if (st.frame != r.rbp) {  // no raw stage of this call (a link installed in between, or another call's leftovers)
        st = Stage{};
        st.frame = r.rbp;
    }
    read_vec(st.hit, r.rbp, L.vec_a);
    read_vec(st.base, r.rbp, L.vec_b);
    st.hit_amount = static_cast<int32_t>(static_cast<uint32_t>(r.rax));
    st.chance = xmm_float(r.xmm11);
    st.factor = xmm_float(r.xmm13);
    st.weapon = xmm_float(r.xmm14);
    st.stat = xmm_float(r.xmm15);
    st.healing = *at(r.rbp, L.healing) != 0;
    st.seen |= kSeenHit;
}

inline void on_target(Stage& st, const KilnRegisters& r, const Layout& L) {
    if (st.frame != r.rbp || !(st.seen & kSeenHit)) return;
    read_vec(st.pre, r.rbp, L.vec_a);
    st.seen |= kSeenTarget;
}

inline bool on_final(Stage& st, KilnRegisters& r, const Layout& L, const Dispatch* d, GuardedCall call, Counters& c) {
    c.calls.fetch_add(1, std::memory_order_relaxed);
    const bool mine = st.frame == r.rbp && (st.seen & kSeenHit);
    const uint32_t seen = st.seen;
    if (!mine || !d || !d->fn) {
        st.seen = 0, st.frame = 0;
        return false;
    }
    KilnDamageHit h{};
    h.size = sizeof h;
    const bool immune = *at(r.rsp, L.immune) != 0;
    const auto attacker = static_cast<uint32_t>(r.r12);
    h.flags = (st.healing ? KILN_DAMAGE_HIT_HEALING : 0u) | (immune ? KILN_DAMAGE_HIT_IMMUNE : 0u) |
              (attacker >= 1 && attacker <= kMaxPlayer ? KILN_DAMAGE_HIT_PLAYER_ATTACKER : 0u) |
              ((seen & kSeenRaw) ? KILN_DAMAGE_HIT_RAW : 0u) | ((seen & kSeenTarget) ? KILN_DAMAGE_HIT_TARGET : 0u);
    h.attacker = attacker;
    h.target = static_cast<uint32_t>(r.r15);
    uintptr_t ctx = 0;
    std::memcpy(&ctx, at(r.rbp, L.ctx), sizeof ctx);
    if (ctx) {
        std::memcpy(&h.impact_id, at(ctx, L.ctx_impact), sizeof h.impact_id);
        std::memcpy(&h.program_id, at(ctx, L.ctx_program), sizeof h.program_id);
    }
    h.attack_category = static_cast<uint8_t>(r.rsi);
    if (seen & kSeenRaw) std::memcpy(h.raw, st.raw, sizeof h.raw);
    std::memcpy(h.base, st.base, sizeof h.base);
    std::memcpy(h.hit, st.hit, sizeof h.hit);
    std::memcpy(h.pre_target, (seen & kSeenTarget) ? st.pre : st.hit, sizeof h.pre_target);
    read_vec(h.susceptible, r.rbp, L.vec_b);
    read_vec(h.final_value, r.rbp, L.vec_a);
    h.stat_scale = st.stat, h.weapon_scale = st.weapon;
    h.attack_mod = (seen & kSeenRaw) ? st.attack_mod : 1.f;
    h.crit_chance = st.chance, h.crit_factor = st.factor;
    h.raw_amount = (seen & kSeenRaw) ? st.raw_amount : 0;
    h.hit_amount = st.hit_amount;
    h.game_amount = immune ? 0 : static_cast<int32_t>(static_cast<uint32_t>(r.rax));
    h.amount = h.game_amount;
    h.game_crit = *at(r.rsp, L.crit) != 0;
    h.crit = h.game_crit;
    st.seen = 0, st.frame = 0;  // consumed before the dispatcher runs: a fault there leaves no stale stage
    uint64_t ns = 0;
    const bool ok = call(d->fn, &h, d->user, &ns);
    c.dispatched.fetch_add(1, std::memory_order_relaxed);
    if ((seen & (kSeenRaw | kSeenTarget)) != (kSeenRaw | kSeenTarget)) c.partial.fetch_add(1, std::memory_order_relaxed);
    if (ns > 200000) c.slow.fetch_add(1, std::memory_order_relaxed);
    if (!ok) {
        c.faults.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!immune && h.amount != h.game_amount) {
        r.rax = static_cast<uint32_t>(h.amount);  // a 32-bit write: the game reads eax (cmove ecx, eax)
        c.amount_changed.fetch_add(1, std::memory_order_relaxed);
    }
    if ((h.crit != 0) != (h.game_crit != 0)) {
        *at(r.rsp, L.crit) = h.crit ? 1 : 0;
        c.crit_changed.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

}  // namespace kc::damage
