// SPDX-License-Identifier: MIT
// Host test of the Gate's raw tier (src/services/gate_core.cpp, DESIGN 5.1) against a fake Native-tier back-end
// (gate_test_support.h RawMem): classification (game data takes writes, game code takes patches, Kiln's image and unmapped
// memory take nothing), coverage (a raw write inside a mapped Kiln field), generation 0 kept as today (labelled, never
// refused for class or coverage: risk R3) and generation 1 refused, revert/drift on removal, NOW writes on the world thread,
// symbol refs resolved by the back-end, raw reads (classified, budgeted). Run by test-gate-raw.sh (ASan/UBSan).
#include "gate_test_support.h"

using namespace gt;
using kiln::gate::Gate;

namespace {

struct Fixture {
    Core core;
    std::unique_ptr<Gate> g;
    RawMem mem;
    KilnOwner svc = 0;
    uint64_t step = 0;
    Fixture() {
        core.world_thread[0] = std::this_thread::get_id();
        g = std::make_unique<Gate>(core.env());
        core.gate = g.get();
        svc = core.make("service:kiln-hooks");
        mem.build();
        g->register_raw(svc, &mem.backend);
        g->set_mod_order(ks(R"([{"mod":"new","gate":1},{"mod":"old","gate":0}])"));
    }
    void turn() { g->turn(KILN_WORLD_SERVER, ++step); }
    std::string addr(const uint8_t* base, size_t off, size_t n) {
        char b[64];
        std::snprintf(b, sizeof b, "addr:0x%llx:%zu", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(base) + off), n);
        return b;
    }
    uint64_t raw(KilnOwner o, const std::string& ref, uint64_t value, uint32_t kind = KILN_GATE_RAW_WRITE, uint32_t flags = 0,
                 uint32_t removal = 0) {
        KilnGateWrite w{};
        w.size = sizeof w;
        w.kind = kind;
        w.ref = ks(ref);
        w.value = vi(static_cast<int64_t>(value));
        w.flags = flags;
        w.removal = removal;
        uint64_t t = 0;
        g->write(o, &w, &t);
        return t;
    }
    uint32_t u32(const uint8_t* base, size_t off) {
        uint32_t v;
        std::memcpy(&v, base + off, 4);
        return v;
    }
};

void test_classification() {
    Fixture f;
    const KilnOwner nw = f.core.make("mod:new"), old = f.core.make("mod:old");
    // game data takes writes, for both generations
    const uint64_t t1 = f.raw(nw, f.addr(f.mem.data, 0, 4), 0x11223344);
    f.turn();
    const KilnGateResult r1 = res(*f.g, t1);
    check(f.u32(f.mem.data, 0) == 0x11223344 && r1.outcome == KILN_GATE_APPLIED, "a raw write into game data applies at the turn");
    check(r1.before.i == 0 && r1.after.i == 0x11223344, "its result carries the bytes before and after");
    // game code: generation 1 refused (patch it instead), generation 0 kept as today and labelled
    const uint64_t t2 = f.raw(nw, f.addr(f.mem.code, 0, 2), 0x9090);
    const uint64_t t3 = f.raw(old, f.addr(f.mem.code, 8, 2), 0xcccc);
    f.turn();
    check(res(*f.g, t2).outcome == KILN_GATE_REFUSED && has(res(*f.g, t2).reason, "gate:raw_unsafe") && f.u32(f.mem.code, 0) == 0,
          "generation 1: a data write into game code is gate:raw_unsafe");
    check(res(*f.g, t3).outcome == KILN_GATE_APPLIED && has(res(*f.g, t3).reason, "labelled") && f.mem.code[8] == 0xcc,
          "generation 0: the same write is kept as today, labelled (R3)");
    // Kiln's own image and unmapped memory: refused for both
    const uint64_t t4 = f.raw(old, f.addr(f.mem.kiln, 0, 4), 1);
    KilnGateWrite w{};
    w.size = sizeof w;
    w.kind = KILN_GATE_RAW_WRITE;
    w.ref = ks("addr:0x10:4");
    w.value = vi(1);
    uint64_t t5 = 0;
    f.g->write(old, &w, &t5);
    f.turn();
    check(has(res(*f.g, t4).reason, "gate:raw_unsafe") && has(res(*f.g, t5).reason, "gate:raw_unsafe"),
          "Kiln's image and unmapped memory: gate:raw_unsafe whatever the generation");
    // patches: game code takes them (now, the back-end holds them); data does not for generation 1
    const uint64_t p1 = f.raw(nw, f.addr(f.mem.code, 16, 2), 0xebfe, KILN_GATE_RAW_PATCH);
    check(res(*f.g, p1).outcome == KILN_GATE_APPLIED && f.mem.code[16] == 0xfe && f.mem.patches.size() == 1,
          "a patch of game code applies at once and the back-end holds it");
    const uint64_t p2 = f.raw(nw, f.addr(f.mem.data, 64, 2), 0x0101, KILN_GATE_RAW_PATCH);
    check(has(res(*f.g, p2).reason, "gate:raw_unsafe"), "generation 1: a patch of game data is refused (write it instead)");
    // the bytes of a longer write come as hex
    KilnGateWrite hw{};
    hw.size = sizeof hw;
    hw.kind = KILN_GATE_RAW_WRITE;
    const std::string r12 = f.addr(f.mem.data, 100, 12);
    hw.ref = ks(r12);
    hw.json = ks("0x0102030405060708090a0b0c");
    uint64_t th = 0;
    f.g->write(nw, &hw, &th);
    f.turn();
    check(res(*f.g, th).outcome == KILN_GATE_APPLIED && f.mem.data[100] == 1 && f.mem.data[111] == 12, "a 12-byte write from hex");
    hw.json = ks("0102");
    f.g->write(nw, &hw, &th);
    f.turn();
    check(has(res(*f.g, th).reason, "gate:not_exact"), "hex that does not match the ref's length: gate:not_exact");
}

void test_coverage() {
    Fixture f;
    const KilnOwner nw = f.core.make("mod:new"), old = f.core.make("mod:old");
    f.mem.covered_at = reinterpret_cast<uintptr_t>(f.mem.data) + 200;
    const uint64_t t1 = f.raw(nw, f.addr(f.mem.data, 200, 4), 7);
    const uint64_t t2 = f.raw(old, f.addr(f.mem.data, 202, 4), 7);
    f.turn();
    check(res(*f.g, t1).outcome == KILN_GATE_REFUSED && has(res(*f.g, t1).reason, "gate:raw_covered:creatureState.health"),
          "generation 1: a raw write inside a mapped field is gate:raw_covered:<field>");
    check(res(*f.g, t2).outcome == KILN_GATE_APPLIED && has(report(*f.g), R"("covered":"creatureState.health")"),
          "generation 0: kept as today, the report names the field it covers");
}

void test_removal_and_now() {
    Fixture f;
    const KilnOwner a = f.core.make("mod:new");
    f.raw(a, f.addr(f.mem.data, 300, 4), 0xaaaa);
    f.raw(a, f.addr(f.mem.data, 304, 4), 0xbbbb, KILN_GATE_RAW_WRITE, 0, KILN_GATE_REMOVAL_KEEP);
    f.raw(a, f.addr(f.mem.data, 308, 4), 0xcccc);
    f.turn();
    uint32_t game = 0x1234;
    std::memcpy(f.mem.data + 308, &game, 4);  // the game wrote it since
    f.core.revoke(a);
    f.turn();
    f.turn();
    check(f.u32(f.mem.data, 300) == 0, "removal: a raw write reverts with compare-before-write");
    check(f.u32(f.mem.data, 304) == 0xbbbb, "removal: KEEP leaves it");
    check(f.u32(f.mem.data, 308) == 0x1234 && has(report(*f.g), "drifted"), "removal: a drifted raw value stays");
    // NOW: on the world thread, at once
    const KilnOwner b = f.core.make("mod:new");
    const uint64_t t = f.raw(b, f.addr(f.mem.data, 400, 4), 0x55, KILN_GATE_RAW_WRITE, KILN_GATE_NOW);
    check(f.u32(f.mem.data, 400) == 0x55 && res(*f.g, t).outcome == KILN_GATE_APPLIED, "NOW on the world thread: applied at once");
    f.core.world_thread[0] = std::thread::id();
    const uint64_t t2 = f.raw(b, f.addr(f.mem.data, 404, 4), 0x66, KILN_GATE_RAW_WRITE, KILN_GATE_NOW);
    check(f.u32(f.mem.data, 404) == 0 && has(res(*f.g, t2).reason, "gate:wrong_thread"), "NOW off the world thread: gate:wrong_thread");
    f.core.world_thread[0] = std::this_thread::get_id();
    // a patch's owner revoked: the back-end restores it (today's kiln.hooks rule), the report says so
    const uint64_t p = f.raw(b, f.addr(f.mem.code, 32, 1), 0xc3, KILN_GATE_RAW_PATCH);
    check(res(*f.g, p).outcome == KILN_GATE_APPLIED && f.mem.code[32] == 0xc3, "patch applied");
    f.mem.revoke_patches(b);
    f.core.revoke(b);
    f.turn();
    check(f.mem.code[32] == 0 && has(report(*f.g), R"("outcome":"restored")"), "a revoked owner's patch: restored by the back-end, reported");
}

void test_refs_and_reads() {
    Fixture f;
    const KilnOwner a = f.core.make("mod:new");
    // symbol refs are resolved by the back-end
    const uint64_t t = f.raw(a, "sym:test/counter+0x10:4", 0x42);
    f.turn();
    check(res(*f.g, t).outcome == KILN_GATE_APPLIED && f.u32(f.mem.data, 0x10) == 0x42, "raw[sym:...]: the back-end resolves the symbol");
    const uint64_t t2 = f.raw(a, "sym:nope+0:4", 1);
    check(has(res(*f.g, t2).reason, "does not resolve"), "an unknown symbol: refused, it does not resolve");
    KilnGateField fl{};
    fl.size = sizeof fl;
    KilnGateKey k{};
    check(f.g->resolve(ks("raw[sym:test/counter+0x10:4]"), &fl, &k) == KILN_OK && k.a == reinterpret_cast<uintptr_t>(f.mem.data) + 0x10 && k.b == 4,
          "resolve(raw[sym:...]): address and length");
    // raw reads: classified, budgeted, never journaled
    uint32_t v = 0;
    check(f.g->raw_read(a, ks("raw[sym:test/counter+0x10:4]"), 0, &v, 4) == KILN_OK && v == 0x42, "raw_read by ref");
    check(f.g->raw_read(a, KilnStr{nullptr, 0}, reinterpret_cast<uintptr_t>(f.mem.data) + 0x10, &v, 4) == KILN_OK, "raw_read by address");
    check(f.g->raw_read(a, KilnStr{nullptr, 0}, 0x20, &v, 4) == KILN_ERR_UNAVAILABLE, "raw_read of unmapped memory: UNAVAILABLE (gate:raw_unsafe)");
    f.g->config().frame_reads = 2;
    f.g->config().frame_hard = true;
    int ok = 0;
    for (int i = 0; i < 4; ++i) ok += f.g->raw_read(a, KilnStr{nullptr, 0}, reinterpret_cast<uintptr_t>(f.mem.data), &v, 4) == KILN_OK;
    check(ok == 0, "raw reads count against the owner's frame budget (strict: refused past it)");
    // without a back-end
    Core core;
    core.world_thread[0] = std::this_thread::get_id();
    Gate g(core.env());
    core.gate = &g;
    const KilnOwner o = core.make("mod:x");
    KilnGateWrite w{};
    w.size = sizeof w;
    w.kind = KILN_GATE_RAW_WRITE;
    w.ref = ks("addr:0x1000:4");
    uint64_t tt = 0;
    g.write(o, &w, &tt);
    g.turn(0, 1);
    check(has(res(g, tt).reason, "gate:no_binder"), "no Native-tier back-end: gate:no_binder");
    // a raw ref is not a ONCE field, and a ONCE field takes no raw kind
    KilnGateWrite once{};
    once.size = sizeof once;
    once.kind = KILN_GATE_ONCE;
    once.ref = ks("raw[addr:0x1000:4]");
    g.write(o, &once, &tt);
    check(has(res(g, tt).reason, "RAW_WRITE"), "a ONCE write of a raw ref is refused (raw entries take RAW_WRITE or RAW_PATCH)");
}

}  // namespace

int main() {
    test_classification();
    test_coverage();
    test_removal_and_now();
    test_refs_and_reads();
    return finish("gate_raw_test");
}
