// SPDX-License-Identifier: MIT
// kiln.combat.damage's sites over a fake applyDamage frame (damage_core.h): the record the dispatcher gets, what it may
// change, and what is never touched. The numbers are kiln#174's Blizzard tick (normal 124, crit 179 with crit damage
// x1.64): base 85.9375 ice, hit 123.75 (+44 % bonuses), the game's crit adds (1.64 - 1) x base = 178.75.
//   g++ -std=c++20 -I native/core/abi native/services/combat/tests/damage_test.cpp && ./a.out
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../damage_core.h"

using namespace kc::damage;

static int g_fail = 0;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);             \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

namespace {

constexpr int kIce = 4, kHeal = 7, kCut = 0;

struct Frame {
    std::vector<uint8_t> mem = std::vector<uint8_t>(0x1000, 0);
    uint8_t ctx[0x60] = {};
    float attack_mod_value = 1.f;
    Layout L;
    KilnRegisters r{};
    Frame() {
        L.vec_a = disp8(0xF0), L.vec_b = 0x90, L.raw = disp8(0xA0), L.attack_mod = 0x38, L.attack_mod_off = disp8(0xA4);
        L.healing = 0x728, L.ctx = 0x720, L.crit = 0x41, L.immune = 0x48, L.ctx_impact = 0x40, L.ctx_program = 0x54;
        r.rsp = reinterpret_cast<uintptr_t>(mem.data()) + 0x100;
        r.rbp = reinterpret_cast<uintptr_t>(mem.data()) + 0x800;
        put<uintptr_t>(r.rbp, L.ctx, reinterpret_cast<uintptr_t>(ctx));
        uint32_t impact = 0xABC, program = 0x1234;
        std::memcpy(ctx + 0x40, &impact, 4);
        std::memcpy(ctx + 0x54, &program, 4);
        put<float*>(r.rbp, L.attack_mod, &attack_mod_value);
        put<uint8_t>(r.rbp, L.attack_mod_off, 0);  // connected
    }
    template <class T>
    void put(uintptr_t base, int32_t disp, T v) { std::memcpy(at(base, disp), &v, sizeof v); }
    template <class T>
    T get(uintptr_t base, int32_t disp) const {
        T v;
        std::memcpy(&v, at(base, disp), sizeof v);
        return v;
    }
    void vec(int32_t disp, int type, float v) {
        float a[kTypes] = {};
        a[type] = v;
        std::memcpy(at(r.rbp, disp), a, sizeof a);
    }
    void xmm(KilnXmm& x, float f) { std::memcpy(x.bytes, &f, 4); }
};

KilnDamageHit g_seen{};
int g_calls = 0;
int32_t g_set_amount = INT32_MIN;
int g_set_crit = -1;
void KILN_CALL dispatcher(KilnDamageHit* h, void*) {
    ++g_calls;
    g_seen = *h;
    if (g_set_amount != INT32_MIN) h->amount = g_set_amount;
    if (g_set_crit >= 0) h->crit = static_cast<uint8_t>(g_set_crit);
}
uint64_t g_elapsed = 1000;
bool g_fault = false;
bool direct(KilnDamageFn fn, KilnDamageHit* h, void* user, uint64_t* ns) {
    fn(h, user);
    *ns = g_elapsed;
    return !g_fault;
}
void reset_dispatcher() {
    g_seen = {}, g_calls = 0, g_set_amount = INT32_MIN, g_set_crit = -1, g_elapsed = 1000, g_fault = false;
}

// The Blizzard tick, crit landed: raw 60 ice, AttackMod 1, stat scale 1.4322917 (base 85.9375), +44 % (hit 123.75).
void blizzard(Frame& f, Stage& st, bool crit, bool target_stage = true, bool raw_stage = true) {
    if (raw_stage) {
        f.vec(f.L.vec_b, kIce, 60.f);
        f.r.rax = static_cast<uint32_t>(-60);
        on_raw(st, f.r, f.L);
    }
    f.vec(f.L.vec_b, kIce, 85.9375f);
    f.vec(f.L.vec_a, kIce, 123.75f);
    f.r.rax = static_cast<uint32_t>(-124);
    f.xmm(f.r.xmm11, 0.3f), f.xmm(f.r.xmm13, 1.64f), f.xmm(f.r.xmm14, 1.f), f.xmm(f.r.xmm15, 1.4322917f);
    f.put<uint8_t>(f.r.rbp, f.L.healing, 0);
    on_hit(st, f.r, f.L);
    const float pre = crit ? 123.75f + 0.64f * 85.9375f : 123.75f;
    f.vec(f.L.vec_a, kIce, pre);
    if (target_stage) on_target(st, f.r, f.L);
    f.vec(f.L.vec_b, kIce, pre);  // after susceptibility (x1: a training target)
    f.vec(f.L.vec_a, kIce, pre);  // after armour (none)
    f.r.rax = static_cast<uint32_t>(crit ? -179 : -124);
    f.r.r12 = 1, f.r.r15 = 2000, f.r.rsi = 0xFFFFFF24;  // sil = Magic | AoE
    f.put<uint8_t>(f.r.rsp, f.L.crit, crit ? 1 : 0);
    f.put<uint8_t>(f.r.rsp, f.L.immune, 0);
}

void test_disp8() {
    CHECK(disp8(0xF0) == -0x10);
    CHECK(disp8(0xA0) == -0x60);
    CHECK(disp8(0x38) == 0x38);
    CHECK(disp8(0x7F) == 0x7F);
    CHECK(disp8(0x80) == -0x80);
    CHECK(disp8(0x720) == 0x720);  // a d32 value stays as it is
}

void test_parts_and_amount() {
    reset_dispatcher();
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, true);
    const Dispatch d{&dispatcher, nullptr};
    g_set_amount = -203;  // kiln#174's wish: crit = hit x crit damage = 124 x 1.64
    CHECK(on_final(st, f.r, f.L, &d, &direct, c));
    CHECK(g_calls == 1);
    const KilnDamageHit& h = g_seen;
    CHECK(h.size == sizeof(KilnDamageHit));
    CHECK(h.flags == (KILN_DAMAGE_HIT_PLAYER_ATTACKER | KILN_DAMAGE_HIT_RAW | KILN_DAMAGE_HIT_TARGET));
    CHECK(h.attacker == 1 && h.target == 2000);
    CHECK(h.impact_id == 0xABC && h.program_id == 0x1234);
    CHECK(h.attack_category == 0x24);
    CHECK(h.raw[kIce] == 60.f && h.raw[kCut] == 0.f);
    CHECK(h.base[kIce] == 85.9375f);
    CHECK(h.hit[kIce] == 123.75f);
    CHECK(std::fabs(h.pre_target[kIce] - 178.75f) < 1e-3f);
    CHECK(std::fabs(h.susceptible[kIce] - 178.75f) < 1e-3f);
    CHECK(std::fabs(h.final_value[kIce] - 178.75f) < 1e-3f);
    CHECK(h.attack_mod == 1.f && h.stat_scale == 1.4322917f && h.weapon_scale == 1.f);
    CHECK(h.crit_chance == 0.3f && h.crit_factor == 1.64f);
    CHECK(h.raw_amount == -60 && h.hit_amount == -124 && h.game_amount == -179);
    CHECK(h.amount == -179);  // what the dispatcher started with
    CHECK(h.game_crit == 1 && h.crit == 1);
    // written back: eax, the crit byte untouched
    CHECK(static_cast<int32_t>(static_cast<uint32_t>(f.r.rax)) == -203 && (f.r.rax >> 32) == 0);
    CHECK(f.get<uint8_t>(f.r.rsp, f.L.crit) == 1);
    CHECK(c.calls == 1 && c.dispatched == 1 && c.amount_changed == 1 && c.crit_changed == 0 && c.partial == 0);
    CHECK(st.seen == 0 && st.frame == 0);  // consumed
}

void test_no_dispatcher_touches_nothing() {
    reset_dispatcher();
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, true);
    const auto before = f.mem;
    const KilnRegisters rb = f.r;
    CHECK(!on_final(st, f.r, f.L, nullptr, &direct, c));
    CHECK(std::memcmp(&rb, &f.r, sizeof rb) == 0);
    CHECK(before == f.mem);
    CHECK(c.calls == 1 && c.dispatched == 0);
    CHECK(st.seen == 0);
}

void test_unchanged_writes_nothing() {
    reset_dispatcher();
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, false);
    const auto before = f.mem;
    const uint64_t rax = f.r.rax | 0xDEAD000000000000ull;  // upper bits a write would clear
    f.r.rax = rax;
    const Dispatch d{&dispatcher, nullptr};
    CHECK(on_final(st, f.r, f.L, &d, &direct, c));
    CHECK(g_seen.game_crit == 0 && g_seen.game_amount == -124);
    CHECK(f.r.rax == rax);
    CHECK(before == f.mem);
    CHECK(c.amount_changed == 0 && c.crit_changed == 0);
}

void test_crit_flag_write() {
    reset_dispatcher();
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, false);
    const Dispatch d{&dispatcher, nullptr};
    g_set_crit = 1, g_set_amount = -203;  // a mod deciding the crit itself
    CHECK(on_final(st, f.r, f.L, &d, &direct, c));
    CHECK(f.get<uint8_t>(f.r.rsp, f.L.crit) == 1);
    CHECK(c.crit_changed == 1 && c.amount_changed == 1);
    reset_dispatcher();
    Stage st2;
    blizzard(f, st2, true);
    g_set_crit = 0;
    CHECK(on_final(st2, f.r, f.L, &d, &direct, c));
    CHECK(f.get<uint8_t>(f.r.rsp, f.L.crit) == 0);
    CHECK(c.crit_changed == 2);
}

void test_immune_keeps_eax() {
    reset_dispatcher();
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, false);
    f.put<uint8_t>(f.r.rsp, f.L.immune, 1);
    const uint64_t rax = f.r.rax;
    const Dispatch d{&dispatcher, nullptr};
    g_set_amount = -50;
    CHECK(on_final(st, f.r, f.L, &d, &direct, c));
    CHECK((g_seen.flags & KILN_DAMAGE_HIT_IMMUNE) != 0);
    CHECK(g_seen.game_amount == 0 && g_seen.amount == 0);
    CHECK(f.r.rax == rax);  // the game zeroes it itself
    CHECK(c.amount_changed == 0);
}

void test_missing_stages() {
    reset_dispatcher();
    const Dispatch d{&dispatcher, nullptr};
    {  // no raw, no target stage: dispatched, flags say so, pre_target = hit, raw 0, AttackMod 1
        Frame f;
        Stage st;
        Counters c;
        f.attack_mod_value = 0.5f;
        blizzard(f, st, false, false, false);
        CHECK(on_final(st, f.r, f.L, &d, &direct, c));
        CHECK((g_seen.flags & (KILN_DAMAGE_HIT_RAW | KILN_DAMAGE_HIT_TARGET)) == 0);
        CHECK(g_seen.raw[kIce] == 0.f && g_seen.attack_mod == 1.f && g_seen.raw_amount == 0);
        CHECK(g_seen.pre_target[kIce] == 123.75f);
        CHECK(c.partial == 1 && c.dispatched == 1);
    }
    {  // no hit stage: nothing dispatched
        reset_dispatcher();
        Frame f;
        Stage st;
        Counters c;
        f.vec(f.L.vec_b, kIce, 60.f);
        on_raw(st, f.r, f.L);
        CHECK(!on_final(st, f.r, f.L, &d, &direct, c));
        CHECK(g_calls == 0 && c.calls == 1 && c.dispatched == 0);
        CHECK(st.seen == 0);
    }
    {  // a stage of another call (another frame) is never used
        reset_dispatcher();
        Frame f;
        Stage st;
        Counters c;
        blizzard(f, st, true);
        f.r.rbp += 0x10;
        CHECK(!on_final(st, f.r, f.L, &d, &direct, c));
        CHECK(g_calls == 0);
        CHECK(st.seen == 0 && st.frame == 0);
    }
    {  // a raw stage of another frame is dropped when the hit stage comes
        reset_dispatcher();
        Frame f;
        Stage st;
        Counters c;
        f.vec(f.L.vec_b, kIce, 60.f);
        on_raw(st, f.r, f.L);
        f.r.rbp -= 0x20;  // another call
        blizzard(f, st, false, true, false);
        CHECK(on_final(st, f.r, f.L, &d, &direct, c));
        CHECK((g_seen.flags & KILN_DAMAGE_HIT_RAW) == 0);
    }
}

void test_attack_mod() {
    reset_dispatcher();
    const Dispatch d{&dispatcher, nullptr};
    {
        Frame f;
        Stage st;
        Counters c;
        f.attack_mod_value = 0.5f;
        blizzard(f, st, false);
        CHECK(on_final(st, f.r, f.L, &d, &direct, c));
        CHECK(g_seen.attack_mod == 0.5f);
    }
    {
        Frame f;
        Stage st;
        Counters c;
        f.attack_mod_value = 0.5f;
        f.put<uint8_t>(f.r.rbp, f.L.attack_mod_off, 0x18);  // not connected: the game skips the step
        blizzard(f, st, false);
        CHECK(on_final(st, f.r, f.L, &d, &direct, c));
        CHECK(g_seen.attack_mod == 1.f);
    }
    {
        Frame f;
        Stage st;
        Counters c;
        f.put<float*>(f.r.rbp, f.L.attack_mod, nullptr);
        blizzard(f, st, false);
        CHECK(on_final(st, f.r, f.L, &d, &direct, c));
        CHECK(g_seen.attack_mod == 1.f);
    }
}

void test_healing_and_players() {
    reset_dispatcher();
    const Dispatch d{&dispatcher, nullptr};
    Frame f;
    Stage st;
    Counters c;
    f.vec(f.L.vec_b, kHeal, 40.f);
    f.r.rax = 40;
    on_raw(st, f.r, f.L);
    f.vec(f.L.vec_b, kHeal, 40.f), f.vec(f.L.vec_a, kHeal, 40.f);
    f.put<uint8_t>(f.r.rbp, f.L.healing, 1);
    on_hit(st, f.r, f.L);
    on_target(st, f.r, f.L);
    f.r.rax = 40, f.r.r12 = 5000, f.r.r15 = 3;  // a creature heals a player
    CHECK(on_final(st, f.r, f.L, &d, &direct, c));
    CHECK((g_seen.flags & KILN_DAMAGE_HIT_HEALING) != 0);
    CHECK((g_seen.flags & KILN_DAMAGE_HIT_PLAYER_ATTACKER) == 0);
    CHECK(g_seen.game_amount == 40 && g_seen.raw_amount == 40);
    // root attacker 1023 is a player, 1024 and 0 are not
    for (uint32_t id : {0u, 1023u, 1024u}) {
        reset_dispatcher();
        Stage s2;
        blizzard(f, s2, false);
        f.r.r12 = id;
        CHECK(on_final(s2, f.r, f.L, &d, &direct, c));
        CHECK(((g_seen.flags & KILN_DAMAGE_HIT_PLAYER_ATTACKER) != 0) == (id == 1023u));
    }
}

void test_fault_and_slow() {
    reset_dispatcher();
    const Dispatch d{&dispatcher, nullptr};
    Frame f;
    Stage st;
    Counters c;
    blizzard(f, st, true);
    const uint64_t rax = f.r.rax;
    g_fault = true, g_set_amount = -1, g_set_crit = 0;
    CHECK(!on_final(st, f.r, f.L, &d, &direct, c));
    CHECK(f.r.rax == rax && f.get<uint8_t>(f.r.rsp, f.L.crit) == 1);  // the game's result stands
    CHECK(c.faults == 1 && c.amount_changed == 0 && c.crit_changed == 0);
    reset_dispatcher();
    Stage s2;
    blizzard(f, s2, false);
    g_elapsed = 250000;  // 0.25 ms
    CHECK(on_final(s2, f.r, f.L, &d, &direct, c));
    CHECK(c.slow == 1);
}

}  // namespace

int main() {
    test_disp8();
    test_parts_and_amount();
    test_no_dispatcher_touches_nothing();
    test_unchanged_writes_nothing();
    test_crit_flag_write();
    test_immune_keeps_eax();
    test_missing_stages();
    test_attack_mod();
    test_healing_and_players();
    test_fault_and_slow();
    std::printf("damage: %s (%d failures)\n", g_fail ? "FAIL" : "ok", g_fail);
    return g_fail ? 1 : 0;
}
