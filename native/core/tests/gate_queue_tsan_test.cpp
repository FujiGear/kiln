// SPDX-License-Identifier: MIT
// ThreadSanitizer suite of the Gate's queue and turn (src/services/gate_core.cpp): producer threads write, hold, release
// and commit transactions while the world thread runs turns and reader threads take results, status, journals and the
// report; owners are revoked meanwhile. Checks: no data race (TSan), every ticket gets a final result, per-owner FIFO
// within a field (each producer's last write wins on its own entity), and nothing deadlocks; then two worlds at once on two
// threads (a hosting client, two_worlds). Run by test-gate-tsan.sh.
#include "gate_test_support.h"

#include <random>

using namespace gt;
using kiln::gate::Gate;

// A hosting client (review of G1a): the server world's turns run on its own thread and the client world's on the main
// thread at the same time. Each world's CHANGE-cadence holds (foreign() from other threads) and AFTER_PROGRAMS holds
// (run_holds from each world's thread, holds armed and released meanwhile), PENDING writes completed from another
// thread, subscriptions coming and going during deliveries, the load order and a kind registered while turns run.
void two_worlds() {
    Core core;
    core.real_clock = true;
    core.side = KILN_SIDE_CLIENT;
    core.worlds[0] = core.worlds[2] = true;
    Gate g(core.env());
    core.gate = &g;
    Creatures srv, cli, srv_ecs, cli_ecs;
    cli.registry = "clientCreatures", cli.world_kind = KILN_WORLD_CLIENT, cli.side = KILN_SIDE_CLIENT;
    srv_ecs.registry = "serverFrame", srv_ecs.hold_point = KILN_GATE_POINT_AFTER_PROGRAMS;
    cli_ecs.registry = "clientFrame", cli_ecs.hold_point = KILN_GATE_POINT_AFTER_PROGRAMS;
    cli_ecs.world_kind = KILN_WORLD_CLIENT, cli_ecs.side = KILN_SIDE_CLIENT;
    const KilnOwner svc = core.make("service:kiln-combat");
    Creatures* kinds[] = {&srv, &cli, &srv_ecs, &cli_ecs};
    for (Creatures* k : kinds) {
        k->add(g, svc);
        for (uint64_t e = 1; e <= 8; ++e) k->spawn(e);
    }
    srv_ecs.pending = true;  // its ONCE writes answer PENDING; another thread completes them
    const KilnOwner m = core.make("mod:hosted");
    for (uint64_t e = 1; e <= 8; ++e)
        for (Creatures* k : {&srv, &cli}) {
            KilnGateHold h = hd(k->field(3), Creatures::key(e), KILN_GATE_PIN, vi(9));  // level: CHANGE cadence
            KilnHandle hh = 0;
            g.hold(m, &h, &hh, nullptr);
        }
    std::atomic<bool> stop{false}, go{false};
    std::atomic<uint64_t> step{0};
    auto world_loop = [&](uint32_t kind, Creatures* ecs) {
        while (!go.load()) std::this_thread::yield();
        while (!stop.load()) {
            const uint64_t s = step.fetch_add(1) + 1;
            g.turn(kind, s);
            g.run_holds(ecs->kind_id, s);
            std::this_thread::yield();
        }
        for (int i = 0; i < 20; ++i) g.turn(kind, step.fetch_add(1) + 1);
    };
    std::thread server(world_loop, KILN_WORLD_SERVER, &srv_ecs);
    std::thread client(world_loop, KILN_WORLD_CLIENT, &cli_ecs);
    core.world_thread[0] = server.get_id();
    core.world_thread[2] = client.get_id();
    go = true;
    std::vector<std::thread> producers;
    for (int p = 0; p < 2; ++p)
        producers.emplace_back([&, p] {
            const KilnOwner o = core.make("mod:t" + std::to_string(p));
            for (int i = 1; i <= 1500; ++i) {
                const KilnGateKey key = Creatures::key(1 + static_cast<uint64_t>(i % 8));
                const KilnContentValue now = vi(1);
                g.foreign(srv.field(3), &key, &now, ks("game"));
                g.foreign(cli.field(3), &key, &now, ks("game"));
                Creatures* ecs = i % 2 ? &srv_ecs : &cli_ecs;
                KilnGateHold h = hd(ecs->field(0), key, KILN_GATE_MIN, vi(150));
                KilnHandle hh = 0;
                if (g.hold(o, &h, &hh, nullptr) == KILN_OK && i % 3 == 0) g.release(o, hh, KILN_GATE_REMOVAL_DEFAULT);
                KilnGateWrite w = wr(srv_ecs.field(1), key, vf(1.0 * i));
                uint64_t t = 0;
                g.write(o, &w, &t);
                const KilnContentValue b = vi(100), a = vi(100 + i);
                g.note(o, cli.field(0), &key, &b, &a, KILN_GATE_ONCE, ks("old api"));
            }
        });
    std::thread completer([&] {  // the ECS binder's answers, from another thread
        for (uint64_t t = 1; !stop.load(); t = t % 20000 + 1) {
            KilnGateResult r{};
            r.size = sizeof r;
            r.outcome = KILN_GATE_APPLIED;
            g.complete(t, &r);
        }
    });
    Creatures late;
    late.registry = "lateKind";
    std::thread churn([&] {
        static std::atomic<int> heard{0};
        for (int i = 0; !stop.load(); ++i) {
            KilnHandle sub = 0;
            g.subscribe(m, ~0u >> 1 | KILN_GATE_NOTICE_ALL_OWNERS, [](const KilnGateResult*, KilnStr, void*) { ++heard; }, nullptr, &sub);
            g.set_mod_order(ks(i % 2 ? R"([{"mod":"hosted","gate":1}])" : R"([{"mod":"hosted","gate":0}])"));
            if (i == 50) late.add(g, svc);
            report(g);
            journal(g, "clientCreatures[e:1.1].level");
            g.unsubscribe(sub);
        }
    });
    for (auto& t : producers) t.join();
    stop = true;
    server.join();
    client.join();
    completer.join();
    churn.join();
    check(srv.get(1).level == 9 && cli.get(1).level == 9, "two worlds: each world's CHANGE holds re-applied on its own thread");
}

// The Native tier (review of G5a): old kiln.hooks writes and patches are noted (note_raw, raw_closed) from many threads,
// with mod_reload and revokes racing them, while the world thread runs turns (recording, coalescing, reverting) and readers
// take the report and raw journals. The producers never touch the memory themselves: the bytes "already written" are only
// described, and the turn alone reads and reverts them through the back-end.
void native_tier() {
    Core core;
    core.real_clock = true;
    Gate g(core.env());
    core.gate = &g;
    RawMem mem;
    mem.build();
    const KilnOwner svc = core.make("service:kiln-hooks");
    g.register_raw(svc, &mem.backend);
    std::atomic<bool> stop{false}, go{false};
    std::atomic<uint64_t> step{0};
    std::thread world([&] {
        while (!go.load()) std::this_thread::yield();
        while (!stop.load()) {
            g.turn(KILN_WORLD_SERVER, step.fetch_add(1) + 1);
            std::this_thread::yield();
        }
        // drain: the backlog first (TSan makes each turn slow), then the reload grace of the last revokes
        for (int i = 0; i < 100000 && g.stats(KILN_WORLD_SERVER).queued; ++i) g.turn(KILN_WORLD_SERVER, step.fetch_add(1) + 1);
        for (int i = 0; i < 50; ++i) g.turn(KILN_WORLD_SERVER, step.fetch_add(1) + 1);
    });
    core.world_thread[0] = world.get_id();
    go = true;
    auto le = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    constexpr int kThreads = 6, kNotes = 3000;
    std::atomic<int> refused{0};
    std::vector<std::thread> producers;
    for (int p = 0; p < kThreads; ++p)
        producers.emplace_back([&, p] {
            KilnOwner o = core.make("mod:n" + std::to_string(p));
            const KilnOwner dll = core.make("hooks:n" + std::to_string(p) + ".dll");
            for (int i = 1; i <= kNotes; ++i) {
                kiln::gate::RawNote n;
                n.address = reinterpret_cast<uintptr_t>(mem.data) + static_cast<uintptr_t>(p * 512 + (i % 64) * 4);
                n.before = le(static_cast<uint32_t>(i - 1)), n.after = le(static_cast<uint32_t>(i));
                n.source = "kiln.hooks write";
                n.removal = i % 3 ? KILN_GATE_REMOVAL_REVERT : KILN_GATE_REMOVAL_KEEP;
                if (g.note_raw(i % 5 ? o : dll, n) != KILN_OK) refused.fetch_add(1);
                if (i % 101 == 0) {
                    kiln::gate::RawNote pn;
                    pn.address = reinterpret_cast<uintptr_t>(mem.code) + static_cast<uintptr_t>(p * 64);
                    pn.before = std::string(1, '\0'), pn.after = std::string(1, '\xc3');
                    pn.kind = KILN_GATE_RAW_PATCH, pn.patch = static_cast<KilnHandle>(1000 + p * kNotes + i);
                    g.note_raw(o, pn);
                    g.raw_closed(pn.patch, "unpatched");
                }
                if (i % 499 == 0) {  // a hot reload of this producer's mod, then plain revokes
                    const std::string mod = "n" + std::to_string(p);
                    g.mod_reload(ks(mod), KILN_GATE_RELOAD_BEGIN);
                    core.revoke(o);
                    o = core.make("mod:" + mod);
                    KilnGateOwnerInfo info{};
                    info.size = sizeof info;
                    g.owner_info(o, &info);
                    g.mod_reload(ks(mod), KILN_GATE_RELOAD_END);
                }
            }
            core.revoke(o);
        });
    std::thread readers([&] {
        while (!stop.load()) {
            report(g);
            journal(g, "raw[addr:0x" + [&] { char b[24]; std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(mem.data))); return std::string(b); }() + ":4]");
            (void)g.stats(KILN_WORLD_SERVER);
        }
    });
    for (auto& t : producers) t.join();
    stop = true;
    world.join();
    readers.join();
    check(refused.load() == 0, "native tier: every note queued (any thread, no turn waited for)");
    const auto st = g.stats(KILN_WORLD_SERVER);
    check(st.queued == 0, "native tier: the queue drained (" + std::to_string(st.queued) + " left)");
    check(st.orphans == 0, "native tier: every removed owner's rows settled (" + std::to_string(st.orphans) + " orphans left)");
}

int main() {
    native_tier();
    two_worlds();
    Core core;
    core.real_clock = true;
    Gate g(core.env());
    core.gate = &g;
    Creatures cr;
    const KilnOwner svc = core.make("service:kiln-combat");
    cr.add(g, svc);
    constexpr int kProducers = 6, kWrites = 2000;
    for (uint64_t e = 1; e <= kProducers + 2; ++e) cr.spawn(e);
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> step{0};
    std::vector<KilnOwner> owners;
    for (int p = 0; p < kProducers; ++p) owners.push_back(core.make("mod:p" + std::to_string(p)));
    std::atomic<bool> go{false};
    std::thread world([&] {
        while (!go.load()) std::this_thread::yield();
        while (!stop.load()) {
            g.turn(KILN_WORLD_SERVER, step.fetch_add(1) + 1);
            std::this_thread::yield();
        }
        for (int i = 0; i < 50; ++i) g.turn(KILN_WORLD_SERVER, step.fetch_add(1) + 1);  // drain
    });
    core.world_thread[0] = world.get_id();  // before any thread asks (the go flag orders it for the world thread)
    go = true;
    std::vector<std::vector<uint64_t>> tickets(kProducers);
    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p)
        producers.emplace_back([&, p] {
            std::mt19937 rng(p);
            const KilnOwner o = owners[p];
            for (int i = 1; i <= kWrites; ++i) {
                KilnGateWrite w = wr(cr.field(0), Creatures::key(p + 1), vi(i));
                uint64_t t = 0;
                if (g.write(o, &w, &t) == KILN_OK) tickets[p].push_back(t);
                if (i % 97 == 0) {
                    KilnGateHold h = hd(cr.field(1), Creatures::key(p + 1), KILN_GATE_MIN, vf(static_cast<double>(rng() % 50)));
                    KilnHandle hh = 0;
                    if (g.hold(o, &h, &hh, nullptr) == KILN_OK && rng() % 2) g.release(o, hh, KILN_GATE_REMOVAL_DEFAULT);
                }
                if (i % 211 == 0) {
                    uint64_t txn = 0, a = 0, b = 0, tt = 0;
                    g.txn_begin(o, &txn);
                    KilnGateWrite x = wr(cr.field(1), Creatures::key(kProducers + 1), vf(1.0 * i));
                    x.txn = txn;
                    g.write(o, &x, &a);
                    KilnGateWrite y = wr(cr.field(3), Creatures::key(kProducers + 1), vi(i));
                    y.txn = txn;
                    g.write(o, &y, &b);
                    g.txn_commit(o, txn, &tt);
                }
            }
        });
    std::thread readers([&] {
        while (!stop.load()) {
            KilnGateStatus st{};
            st.size = sizeof st;
            g.status(&st);
            report(g);
            journal(g, "creatureState[e:1.1].health");
            KilnContentValue v{};
            const KilnGateKey k = Creatures::key(1);
            g.read(1, cr.field(0), &k, &v);
            KilnGateResult r{};
            r.size = sizeof r;
            g.result(1, &r);
            std::vector<kiln::gate::Record> recs;
            g.for_each_record(0, true, [&](const kiln::gate::Record& x) { recs.push_back(x); });
        }
    });
    // a revoke and a sub-owner race the producers
    std::thread revoker([&] {
        for (int i = 0; i < 20; ++i) {
            const KilnOwner o = core.make("mod:short" + std::to_string(i));
            KilnOwner sub = 0;
            g.bind_foreign(o, ks("emf"), ks("pkg"), &sub);
            KilnGateWrite w = wr(cr.field(0), Creatures::key(kProducers + 2), vi(i));
            uint64_t t = 0;
            g.write(sub, &w, &t);
            core.revoke(o);
        }
    });
    for (auto& t : producers) t.join();
    revoker.join();
    stop = true;
    world.join();
    readers.join();
    // every ticket final; each producer's own entity ends at its last write (FIFO within a field per owner)
    size_t open = 0, total = 0;
    for (int p = 0; p < kProducers; ++p)
        for (uint64_t t : tickets[p]) {
            KilnGateResult r{};
            r.size = sizeof r;
            if (g.result(t, &r) == KILN_OK) {
                ++total;
                open += r.outcome == KILN_GATE_QUEUED || r.outcome == KILN_GATE_PENDING;
            }
        }
    check(total > 0 && open == 0, "every ticket has a final result (" + std::to_string(total) + " checked)");
    bool fifo = true;
    for (int p = 0; p < kProducers; ++p) fifo &= cr.get(p + 1).health == kWrites;
    check(fifo, "per owner, the last write of a field wins (FIFO kept across threads and turns)");
    check(g.stats(0).queued == 0, "the queue drained");
    return finish("gate_queue_tsan_test");
}
