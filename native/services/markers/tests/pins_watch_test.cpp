// SPDX-License-Identifier: MIT
// Linux host: pure node copies/diff and the real service state machine with fake guarded reads/owners.
#include <atomic>
#include <cstring>
#include <map>
#include <set>
#include <thread>
#include "check.h"
#include "pins_watch.h"

using namespace kmk::pins;
namespace {
struct Fake {
    uintptr_t registry = 0x1000;
    uint32_t generation = 1;
    Header header{};
    std::map<uintptr_t, Node> nodes;
    std::set<KilnOwner> owners{7, 8};
    int registry_reads = 0, generation_reads = 0, header_reads = 0, node_reads = 0;
    bool fault = false;
    Access access() {
        return {this,
            [](void* p, uintptr_t* out) { auto& f = *static_cast<Fake*>(p); ++f.registry_reads; *out = f.registry; return !f.fault; },
            [](void* p, uintptr_t, uint32_t* out) { auto& f = *static_cast<Fake*>(p); ++f.generation_reads; *out = f.generation; return !f.fault; },
            [](void* p, uintptr_t, Header* out) { auto& f = *static_cast<Fake*>(p); ++f.header_reads; *out = f.header; return !f.fault; },
            [](void* p, uintptr_t at, Node* out) { auto& f = *static_cast<Fake*>(p); ++f.node_reads;
                auto it = f.nodes.find(at); if (it == f.nodes.end() || f.fault) return false; *out = it->second; return true; }};
    }
    Owners ownership() {
        return {this, [](void* p, KilnOwner owner) { return static_cast<Fake*>(p)->owners.count(owner) != 0; }};
    }
    void one(uint32_t slot = 0) {
        header = {0x2000, 0x2000, 1};
        Node n{}; n.slot = slot; n.x = -INT64_C(4294967296); n.y = 3; n.z = 4; n.type = 42; n.colour = 7;
        n.name_len = 3; std::memcpy(n.name, "a\0b", 3); nodes[0x2000] = n;
    }
};
struct Sink {
    std::vector<KilnPinEvent> events;
    static void KILN_CALL receive(const KilnPinEvent* event, void* p) { static_cast<Sink*>(p)->events.push_back(*event); }
};
KilnPin pin() { KilnPin p{}; p.size = sizeof p; return p; }
KilnPinsStatus status(Watch& w, KilnResult want = KILN_OK) {
    KilnPinsStatus s{}; s.size = sizeof s; CHECK_EQ(w.status(&s), want); return s;
}
std::vector<Observed> walk_fake(Fake& f, bool want = true) {
    std::vector<Observed> out;
    const char* why = "";
    const auto a = f.access();
    CHECK_EQ(walk(f.header, [&](uintptr_t at, Node* n) { return a.node(a.user, at, n); }, &out, &why), want);
    if (!want) { CHECK(out.empty()); CHECK(why && *why); }
    return out;
}
}
int main() {
    kmk_test::begin();
    {
        Fake f; f.one();
        auto rows = walk_fake(f);
        CHECK_EQ(rows.size(), 1u); CHECK_EQ(rows[0].slot, 0u);
        CHECK_EQ(rows[0].pin.x, -INT64_C(4294967296)); CHECK_EQ(rows[0].pin.name_len, 3);
        CHECK(std::memcmp(rows[0].pin.name, "a\0b", 3) == 0);
        f.nodes[0x2000].name[0] = 'Z'; CHECK_EQ(rows[0].pin.name[0], 'a');
        CHECK_EQ(rows[0].pin.name[3], 0);
        f.nodes[0x2000].name_len = 128; std::memset(f.nodes[0x2000].name, 'x', 128);
        rows = walk_fake(f); CHECK_EQ(rows[0].pin.name[127], 'x');
        f.nodes[0x2000].name_len = 129; walk_fake(f, false);
    }
    kmk_test::end("pins: copied counted names, embedded NUL, 128-byte boundary, slot zero, exact signed coordinates");
    kmk_test::begin();
    {
        Fake f; f.header.count = 1025; walk_fake(f, false); CHECK_EQ(f.node_reads, 0);
        f.header = {0x2000, 0x2000 + 1023 * 0xc0, 1024};
        for (uint32_t i = 0; i < 1024; ++i) {
            Node n{}; n.slot = i; n.prev = i ? 0x2000 + (i - 1) * 0xc0 : 0;
            n.next = i < 1023 ? 0x2000 + (i + 1) * 0xc0 : 0; f.nodes[0x2000 + i * 0xc0] = n;
        }
        CHECK_EQ(walk_fake(f).size(), 1024u);
        f.nodes[0x2000].slot = 1024; walk_fake(f, false);
    }
    kmk_test::end("pins: engine cap 1024, count and slot validated before traversal");
    kmk_test::begin();
    {
        Fake f; f.one(); f.nodes[0x2000].next = 0x2000; walk_fake(f, false);
        f.nodes[0x2000].next = 0; f.header.count = 2; walk_fake(f, false);
        f.header.count = 1; f.header.tail = 0x3000; walk_fake(f, false);
        f.header.tail = 0x2000; f.nodes[0x2000].prev = 0x3000; walk_fake(f, false);
        f.nodes.clear(); walk_fake(f, false);
        f.header = {}; CHECK(walk_fake(f).empty());
    }
    kmk_test::end("pins: cycle, count/link/tail mismatch and unreadable node refuse the entire snapshot");
    kmk_test::begin();
    {
        Fake f; f.one(); Diff d;
        auto events = d.update(1, f.registry, walk_fake(f));
        CHECK_EQ(events.size(), 2u); CHECK_EQ(events[0].kind, KILN_PIN_RESET); CHECK_EQ(events[1].kind, KILN_PIN_ADDED);
        const auto id = d.rows()[0].pin.id; CHECK(id != 0); CHECK_EQ(id >> 32, d.epoch());
        CHECK(d.update(1, f.registry, walk_fake(f)).empty());
        events = d.update(1, f.registry, {}); CHECK_EQ(events.size(), 1u); CHECK_EQ(events[0].kind, KILN_PIN_REMOVED);
        CHECK_EQ(events[0].before.id, id); CHECK_EQ(events[0].after.id, 0u);
        events = d.update(2, f.registry, walk_fake(f)); CHECK_EQ(events[0].kind, KILN_PIN_RESET);
        CHECK(d.rows()[0].pin.id != id);
        events = d.update(2, 0x9000, walk_fake(f)); CHECK_EQ(events[0].kind, KILN_PIN_RESET);
    }
    kmk_test::end("pins: initial/add/remove/reset, unchanged payload, monotonic epoch identities");
    kmk_test::begin();
    {
        Fake f; f.one(); Diff d; d.update(1, f.registry, walk_fake(f)); const auto id = d.rows()[0].pin.id;
        f.nodes[0x2000].name[0] = 'c'; const auto events = d.update(1, f.registry, walk_fake(f));
        CHECK_EQ(events.size(), 2u); CHECK_EQ(events[0].kind, KILN_PIN_REMOVED); CHECK_EQ(events[1].kind, KILN_PIN_ADDED);
        CHECK_EQ(events[0].before.id, id); CHECK(events[1].after.id != id);
        CHECK(events[0].sequence < events[1].sequence);
        CHECK_EQ(events[0].before.name[0], 'a'); CHECK_EQ(events[1].after.name[0], 'c');
        CHECK_EQ(d.rows()[0].slot, 0u);
    }
    kmk_test::end("pins: a changed payload in a reused slot is removed plus added with a fresh id, never CHANGED");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch w(true, true, true, f.access(), f.ownership()); Sink sink; KilnHandle h = 0;
        CHECK_EQ(w.subscribe(7, &Sink::receive, &sink, &h), KILN_OK); CHECK(h != 0);
        status(w, KILN_ERR_UNAVAILABLE); w.poll(1);
        auto s = status(w); CHECK_EQ(s.capabilities, KILN_PINS_READ | KILN_PINS_EVENTS);
        CHECK(std::strstr(s.detail, "not in this build yet") != nullptr); CHECK_EQ(s.count, 1u);
        CHECK_EQ(sink.events.size(), 2u);
        uint32_t count = 99; CHECK_EQ(w.snapshot(nullptr, 0, &count), KILN_OK); CHECK_EQ(count, 1u);
        KilnPin out = pin(); CHECK_EQ(w.snapshot(&out, 0, &count), KILN_ERR_BUFFER_TOO_SMALL); CHECK_EQ(out.id, 0u);
        CHECK_EQ(w.snapshot(&out, 1, &count), KILN_OK); CHECK(out.id != 0);
        out.name[0] = 'z'; auto again = pin(); CHECK_EQ(w.snapshot(&again, 1, &count), KILN_OK); CHECK_EQ(again.name[0], 'a');
        out.size = 0; CHECK_EQ(w.snapshot(&out, 1, &count), KILN_ERR_INVALID_ARGUMENT);
        uint64_t ticket = 99; CHECK_EQ(w.create(7, nullptr, nullptr, nullptr, &ticket), KILN_ERR_UNAVAILABLE); CHECK_EQ(ticket, 0u);
        ticket = 99; CHECK_EQ(w.remove(7, again.id, nullptr, nullptr, &ticket), KILN_ERR_UNAVAILABLE); CHECK_EQ(ticket, 0u);
        CHECK_EQ(w.unsubscribe(h), KILN_OK); CHECK_EQ(w.unsubscribe(h), KILN_ERR_NOT_FOUND);
    }
    kmk_test::end("pins service: status/snapshot/subscription, copied output, short buffers and unavailable writes");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch w(true, true, true, f.access(), f.ownership()); w.poll(1);
        const int headers = f.header_reads, nodes = f.node_reads; w.poll(1);
        CHECK_EQ(f.header_reads, headers); CHECK_EQ(f.node_reads, nodes); CHECK_EQ(f.generation_reads, 2);
        ++f.generation; w.poll(1); CHECK_EQ(f.node_reads, nodes + 1);
        f.fault = true; w.poll(1); status(w, KILN_ERR_UNAVAILABLE);
        uint32_t count = 99; CHECK_EQ(w.snapshot(nullptr, 0, &count), KILN_ERR_UNAVAILABLE); CHECK_EQ(count, 0u);
        f.fault = false; w.poll(1); CHECK_EQ(status(w).count, 1u);
        f.registry = 0; w.poll(1); status(w, KILN_ERR_UNAVAILABLE);
    }
    kmk_test::end("pins service: unchanged generation skips traversal, guarded failure clears stale state and recovers");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch server(false, false, false, f.access(), f.ownership());
        status(server, KILN_ERR_UNAVAILABLE); server.poll(1); CHECK_EQ(f.registry_reads, 0);
        KilnHandle h = 99; Sink sink; CHECK_EQ(server.subscribe(7, &Sink::receive, &sink, &h), KILN_ERR_UNAVAILABLE); CHECK_EQ(h, 0u);
        Watch missing(true, false, true, f.access(), f.ownership()); missing.poll(1); CHECK_EQ(f.registry_reads, 0);
        status(missing, KILN_ERR_UNAVAILABLE);
    }
    kmk_test::end("pins service: server and missing executable guards never access game data");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch w(true, true, true, f.access(), f.ownership()); Sink sink; KilnHandle h = 0;
        CHECK_EQ(w.subscribe(99, &Sink::receive, &sink, &h), KILN_ERR_REVOKED);
        CHECK_EQ(w.subscribe(7, &Sink::receive, &sink, &h), KILN_OK);
        f.owners.erase(7); w.owner_gone(7); w.poll(1); CHECK(sink.events.empty());
        CHECK_EQ(w.unsubscribe(h), KILN_ERR_NOT_FOUND);
        struct Self { Watch* watch; KilnHandle handle = 0; int calls = 0; } self{&w};
        CHECK_EQ(w.subscribe(8, [](const KilnPinEvent*, void* p) { auto& s = *static_cast<Self*>(p); ++s.calls;
            CHECK_EQ(s.watch->unsubscribe(s.handle), KILN_OK); }, &self, &self.handle), KILN_OK);
        w.lost("world stopped"); CHECK_EQ(self.calls, 0); w.poll(2); CHECK_EQ(self.calls, 1);
    }
    kmk_test::end("pins service: revoked owners retire, no initial replay, self-unsubscribe and Post reset delivery");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch w(true, true, true, f.access(), f.ownership()); Sink sink; KilnHandle good = 0, bad = 0;
        CHECK_EQ(w.subscribe(7, [](const KilnPinEvent*, void*) { throw 1; }, nullptr, &bad), KILN_OK);
        CHECK_EQ(w.subscribe(8, &Sink::receive, &sink, &good), KILN_OK); w.poll(1);
        CHECK_EQ(sink.events.size(), 2u); CHECK_EQ(w.unsubscribe(bad), KILN_ERR_NOT_FOUND);
        CHECK_EQ(w.unsubscribe(good), KILN_OK);
    }
    kmk_test::end("pins service: a faulting callback retires without losing other subscribers' events");
    kmk_test::begin();
    {
        Fake f; f.one(); Watch w(true, true, true, f.access(), f.ownership());
        struct Blocking { std::atomic<bool> entered{false}, release{false}; } b;
        KilnHandle h = 0; CHECK_EQ(w.subscribe(7, [](const KilnPinEvent*, void* p) { auto& b = *static_cast<Blocking*>(p);
            b.entered = true; while (!b.release.load()) std::this_thread::yield(); }, &b, &h), KILN_OK);
        std::thread ticking([&] { w.poll(1); }); while (!b.entered.load()) std::this_thread::yield();
        std::atomic<bool> returned{false}; std::thread removing([&] { CHECK_EQ(w.unsubscribe(h), KILN_OK); returned = true; });
        CHECK(!returned.load()); b.release = true; ticking.join(); removing.join(); CHECK(returned.load());
    }
    kmk_test::end("pins service: cross-thread unsubscribe waits for an admitted callback");
    return kmk_test::finish("pins_watch_test");
}
