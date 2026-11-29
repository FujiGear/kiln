// SPDX-License-Identifier: MIT
// ThreadSanitizer test of the Gate's per-use counters (lane G10: src/gate_counter.h UseCounter, src/gate_events.h
// Kind::flush): worker threads bump the uses of several owners while the flushing thread takes them, partly (a flush
// bound), into the real Gate core's event writer. Every use is counted exactly once: what the flushes wrote plus what
// still waits equals what the workers bumped, per owner, and no race is reported. Run by test-gate-actions.sh (-fsanitize=thread).
#include "gate_test_support.h"

#include "../src/gate_events.h"

using namespace gt;
using kiln::gate::Gate;
namespace E = kiln::gate::events;

namespace {

Gate* g_gate = nullptr;

// UseCounter alone: 4 workers x 8 owners x 20,000 uses, a taker that gives back part of each take
void test_counter_concurrent() {
    kiln::gate::UseCounter c;
    constexpr int kWorkers = 4, kOwners = 8, kUses = 20000;
    std::atomic<bool> done{false};
    std::map<uint64_t, uint64_t> taken;
    std::thread taker([&] {
        uint64_t round = 0;
        while (!done.load(std::memory_order_acquire)) {
            c.take([&](uint64_t owner, uint64_t n, const void*) -> uint64_t {
                const uint64_t use = (++round % 3 == 0) ? n / 2 : n;  // every third take uses half: the rest is given back
                taken[owner] += use;
                return use;
            });
        }
    });
    std::vector<std::thread> workers;
    for (int w = 0; w < kWorkers; ++w)
        workers.emplace_back([&, w] {
            for (int i = 0; i < kUses; ++i) c.bump(1000 + static_cast<uint64_t>((i + w) % kOwners));
        });
    for (auto& t : workers) t.join();
    done.store(true, std::memory_order_release);
    taker.join();
    c.take([&](uint64_t owner, uint64_t n, const void*) -> uint64_t {
        taken[owner] += n;
        return n;
    });
    uint64_t total = 0;
    bool each = taken.size() == kOwners;
    for (const auto& [o, n] : taken) {
        total += n;
        each = each && n == static_cast<uint64_t>(kWorkers) * kUses / kOwners;
    }
    check(total == static_cast<uint64_t>(kWorkers) * kUses && c.pending() == 0 && c.dropped() == 0,
          "UseCounter: 80,000 uses bumped on 4 threads while a taker took them (half given back every third take): all counted once");
    check(each, "UseCounter: each of the 8 owners has exactly its 10,000 uses");
}

// Kind::flush over the real core while workers bump: the Gate's per-(field, mod) writes equal the uses
void test_flush_concurrent() {
    Core core;
    core.any_thread = true;
    core.world_thread[0] = core.world_thread[1] = core.world_thread[2] = std::this_thread::get_id();
    Gate g(core.env(), kiln::gate::Config());
    core.gate = &g;
    g_gate = &g;
    KilnGateInternalApi gi{};
    gi.header = {sizeof gi, KILN_GATE_INTERNAL_VERSION};
    gi.kind_desc_size = sizeof(KilnGateKindDesc);
    gi.bind_write_size = sizeof(KilnGateBindWrite);
    gi.register_kind = [](KilnOwner s, const KilnGateKindDesc* d, uint32_t* k, uint32_t* f) { return g_gate->register_kind(s, d, k, f); };
    KilnGateApi ga{};
    ga.header = {sizeof ga, KILN_GATE_VERSION};
    ga.event_write = [](KilnOwner o, const void* c, uint32_t f, const KilnContentValue* v) { return g_gate->event_write(o, c, f, v); };
    E::Kind k("event:ToolWear", {{"debit", KILN_REGISTRY_TYPE_INT}});
    const KilnOwner svc = core.make("service:kiln-items");
    check(k.attach(&gi, &ga, svc), "the event kind registers");
    const KilnOwner a = core.make("mod:wear_a"), b = core.make("mod:wear_b");
    kiln::gate::UseCounter uses;
    constexpr int kUses = 3000;
    std::atomic<bool> done{false};
    size_t flushed = 0;
    std::thread flusher([&] {
        while (!done.load(std::memory_order_acquire)) flushed += k.flush(uses, 0, 64);  // a small bound: most flushes give back
    });
    std::thread wa([&] { for (int i = 0; i < kUses; ++i) uses.bump(a); });
    std::thread wb([&] { for (int i = 0; i < kUses; ++i) uses.bump(b); });
    wa.join();
    wb.join();
    done.store(true, std::memory_order_release);
    flusher.join();
    while (uses.pending()) flushed += k.flush(uses, 0, 64);
    check(flushed == 2u * kUses, "Kind::flush: every use of two owners bumped on two threads became one event write (" +
                                     std::to_string(flushed) + " of " + std::to_string(2 * kUses) + ")");
    const std::string rep = report(g);
    check(has(rep, R"("who":"wear_a","writes":3000)") && has(rep, R"("who":"wear_b","writes":3000)"),
          "the report counts 3,000 debits per owner");
}

}  // namespace

int main() {
    test_counter_concurrent();
    test_flush_concurrent();
    return finish("gate_counter_tsan_test");
}
