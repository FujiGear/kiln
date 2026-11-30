// SPDX-License-Identifier: MIT
// Fake native pool: no game, no Windows/Wine. The production queue/drain, validation and slot guards are real.
#include <atomic>
#include <cstring>
#include <map>
#include <thread>
#include <set>
#include "check.h"
#include "pins_watch.h"
using namespace kmk::pins;
namespace {
struct Fake {
    uintptr_t registry = 0x1000;
    uint32_t generation = 1, slots = 1024, next_slot = 0, native_result = 0;
    Header header{};
    std::map<uintptr_t, Node> nodes;
    std::set<KilnOwner> owners{7};
    uint64_t bits[16]{};
    int creates = 0, removes = 0, bitmap_reads = 0, type_answer = -1;
    bool fault_create = false, fault_remove = false;
    static uintptr_t address(uint32_t slot) { return 0x2000 + slot * 0xc0; }
    Access access() {
        Access a{this,
            [](void* p, uintptr_t* out) { *out = static_cast<Fake*>(p)->registry; return true; },
            [](void* p, uintptr_t, uint32_t* out) { *out = static_cast<Fake*>(p)->generation; return true; },
            [](void* p, uintptr_t, Header* out) { *out = static_cast<Fake*>(p)->header; return true; },
            [](void* p, uintptr_t at, Node* out) { auto& f = *static_cast<Fake*>(p); auto it = f.nodes.find(at);
                if (it == f.nodes.end()) return false;
                *out = it->second; return true; }};
        a.create = [](void* p, uintptr_t, const KilnPin* spec, uint32_t* result) {
            auto& f = *static_cast<Fake*>(p); ++f.creates;
            if (f.fault_create) return false;
            *result = f.native_result; if (*result) return true;
            const auto at = address(f.next_slot); Node n{}; n.slot = f.next_slot++;
            n.x = spec->x; n.y = spec->y; n.z = spec->z; n.type = spec->type; n.colour = spec->colour;
            n.name_len = spec->name_len; std::memcpy(n.name, spec->name, n.name_len); n.prev = f.header.tail;
            if (f.header.tail) f.nodes[f.header.tail].next = at; else f.header.head = at;
            f.nodes[at] = n; f.header.tail = at; ++f.header.count; ++f.generation;
            f.bits[n.slot / 64] |= UINT64_C(1) << (n.slot % 64); return true;
        };
        a.remove = [](void* p, uintptr_t, uint32_t slot) {
            auto& f = *static_cast<Fake*>(p); ++f.removes; if (f.fault_remove) return false;
            const auto at = address(slot); const auto n = f.nodes.at(at);
            if (n.prev) f.nodes[n.prev].next = n.next; else f.header.head = n.next;
            if (n.next) f.nodes[n.next].prev = n.prev; else f.header.tail = n.prev;
            f.nodes.erase(at); --f.header.count; ++f.generation; f.bits[slot / 64] &= ~(UINT64_C(1) << (slot % 64)); return true;
        };
        a.pool = [](void* p, uintptr_t, Pool* out) { auto& f = *static_cast<Fake*>(p); *out = {f.slots, 0xc0, 0x2000, 0x9000}; return true; };
        a.bitmap = [](void* p, uintptr_t at, uint64_t* out) { auto& f = *static_cast<Fake*>(p); ++f.bitmap_reads;
            const auto index = (at - 0x9000) / 8; if (index >= 16) return false; *out = f.bits[index]; return true; };
        a.type = [](void* p, uint32_t) { return static_cast<Fake*>(p)->type_answer; };
        return a;
    }
    Owners ownership() { return {this, [](void* p, KilnOwner o) { return static_cast<Fake*>(p)->owners.count(o) != 0; }}; }
};
struct Sink {
    std::vector<KilnPinResult> done;
    std::vector<KilnPinEvent> events;
    static void KILN_CALL result(const KilnPinResult* r, void* p) { static_cast<Sink*>(p)->done.push_back(*r); }
    static void KILN_CALL event(const KilnPinEvent* r, void* p) { static_cast<Sink*>(p)->events.push_back(*r); }
};
KilnPin spec() { auto p = absent(); p.type = 42; p.name_len = 4; std::memcpy(p.name, "test", 4); return p; }
void start(Watch& w) { w.writes_enabled(true); w.poll(1); }
uint64_t create(Watch& w, Sink& s, KilnPin p = spec()) { uint64_t ticket = 0;
    CHECK_EQ(w.create(7, &p, &Sink::result, &s, &ticket), KILN_OK); CHECK(ticket != 0); return ticket; }
uint64_t make(Watch& w, Sink& s) { create(w, s); w.drain(1); CHECK_EQ(s.done.back().status, KILN_PIN_ACCEPTED); return s.done.back().pin.id; }
}
int main() {
    kmk_test::begin();
    {
        std::vector<uint8_t> raw(108); auto put = [&](size_t at, uint32_t v) { std::memcpy(raw.data() + at, &v, 4); };
        put(8, 16); put(12, 1); put(16, 12); put(20, 1); put(24, 42); put(44, 42);
        std::vector<uint32_t> ids; CHECK(pin_type_ids(raw, &ids)); CHECK_EQ(ids.size(), 1u); CHECK_EQ(ids[0], 42u);
        // The image GUID is all zero: unlike the icon catalog, membership must still include this type.
        put(44, 43); CHECK(!pin_type_ids(raw, &ids)); CHECK(ids.empty());
        put(44, 42); put(8, UINT32_MAX / 2); CHECK(!pin_type_ids(raw, &ids)); CHECK(ids.empty());
    }
    kmk_test::end("pins writes: complete marker-type resource membership includes types without icons and rejects malformed blobs");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s; uint64_t t = 99;
        for (int bad = 0; bad < 7; ++bad) { auto p = spec();
            if (bad == 0) p.size = 0;
            if (bad == 1) p.id = 1;
            if (bad == 2) p.reserved = 1;
            if (bad == 3) p.reserved2 = 1;
            if (bad == 4) p.colour = 8;
            if (bad == 5) p.name_len = 129;
            if (bad == 6) { p.name_len = 2; p.name[0] = char(0xc0); p.name[1] = char(0x80); }
            CHECK_EQ(w.create(7, &p, &Sink::result, &s, &t), KILN_ERR_INVALID_ARGUMENT); CHECK_EQ(t, 0u);
        }
        f.type_answer = 0; auto p = spec(); CHECK_EQ(w.create(7, &p, &Sink::result, &s, &t), KILN_ERR_INVALID_ARGUMENT);
        f.type_answer = -1; p.type = 0; CHECK_EQ(w.create(7, &p, &Sink::result, &s, &t), KILN_ERR_INVALID_ARGUMENT);
        w.drain(1); CHECK_EQ(f.creates, 0); CHECK(s.done.empty());
    }
    kmk_test::end("pins writes: validation before queueing, invalid UTF-8, metadata membership and nonzero fallback");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        auto p = spec(); p.x = INT64_MIN; p.y = INT64_MAX; p.name_len = 128; std::memset(p.name, 'x', 128);
        create(w, s, p); p.name[0] = 'z'; w.drain(1);
        CHECK_EQ(s.done.size(), 1u); CHECK_EQ(s.done[0].pin.x, INT64_MIN); CHECK_EQ(s.done[0].pin.y, INT64_MAX);
        CHECK_EQ(s.done[0].pin.name_len, 128); CHECK_EQ(s.done[0].pin.name[0], 'x');
        p = spec(); p.name_len = 3; std::memcpy(p.name, "a\0b", 3); create(w, s, p); w.drain(1);
        CHECK_EQ(s.done.back().status, KILN_PIN_ACCEPTED); CHECK(std::memcmp(s.done.back().pin.name, "a\0b", 3) == 0);
    }
    kmk_test::end("pins writes: exact int64 32.32 endpoints, owned names, 128 bytes and valid UTF-8 control bytes");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s; KilnHandle h = 0;
        CHECK_EQ(w.subscribe(7, &Sink::event, &s, &h), KILN_OK);
        for (int i = 0; i < 17; ++i) create(w, s);
        CHECK_EQ(f.creates, 0); w.poll(1); CHECK_EQ(f.creates, 0); CHECK(s.done.empty());
        w.drain(1); CHECK_EQ(f.creates, 16); CHECK_EQ(s.done.size(), 16u); CHECK(s.events.empty());
        CHECK(s.done[0].pin.id != 0); CHECK_EQ(s.done[0].pin.id >> 32, s.done[15].pin.id >> 32);
        w.poll(1); CHECK_EQ(s.events.size(), 16u); for (const auto& e : s.events) CHECK_EQ(e.kind, KILN_PIN_ADDED);
        w.poll(1); CHECK_EQ(s.events.size(), 16u); w.drain(1); CHECK_EQ(f.creates, 17); w.poll(1); CHECK_EQ(s.events.size(), 17u);
    }
    kmk_test::end("pins writes: Pre only, 16 per tick, assigned ids and exactly one ADDED delivered in Post");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        std::atomic<int> accepted{0}, refused{0}, bad{0};
        std::vector<std::thread> producers;
        for (int n = 0; n < 8; ++n) producers.emplace_back([&] {
            const auto p = spec();
            for (int i = 0; i < 256; ++i) {
                uint64_t ticket = 99;
                const auto rc = w.create(7, &p, &Sink::result, &s, &ticket);
                if (rc == KILN_OK && ticket) ++accepted;
                else if (rc == KILN_ERR_BUFFER_TOO_SMALL && !ticket) ++refused;
                else ++bad;
            }
        });
        for (auto& thread : producers) thread.join();
        CHECK_EQ(accepted.load(), 1024); CHECK_EQ(refused.load(), 1024); CHECK_EQ(bad.load(), 0);
        CHECK_EQ(f.creates, 0); CHECK(s.done.empty());
        w.drain(1); CHECK_EQ(f.creates, 16); CHECK_EQ(s.done.size(), 16u);
        for (int i = 0; i < 16; ++i) create(w, s);
        uint64_t ticket = 99; const auto p = spec();
        CHECK_EQ(w.create(7, &p, &Sink::result, &s, &ticket), KILN_ERR_BUFFER_TOO_SMALL); CHECK_EQ(ticket, 0u);
    }
    kmk_test::end("pins writes: any-thread admission is bounded to 1024 pending operations and drain releases capacity");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        f.native_result = 0x27; create(w, s); w.drain(1);
        CHECK_EQ(s.done[0].status, KILN_PIN_FULL); CHECK_EQ(s.done[0].native_result, 0x27u);
        CHECK(std::strstr(s.done[0].reason, "the game's pin list is full (1024)") != nullptr);
        CHECK_EQ(f.header.count, 0u); f.native_result = 9; create(w, s); w.drain(1); CHECK_EQ(s.done.back().status, KILN_PIN_GAME_REFUSED);
    }
    kmk_test::end("pins writes: native allocation full and other refusal results are copied receipts");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s; const auto id = make(w, s); uint64_t t = 99;
        CHECK_EQ(w.remove(7, id + 100, &Sink::result, &s, &t), KILN_ERR_NOT_FOUND); CHECK_EQ(t, 0u);
        CHECK_EQ(w.remove(7, id, &Sink::result, &s, &t), KILN_OK); CHECK_EQ(f.removes, 0); w.drain(1);
        CHECK_EQ(f.removes, 1); CHECK_EQ(s.done.back().status, KILN_PIN_ACCEPTED); CHECK_EQ(s.done.back().pin.id, id);
        CHECK_EQ(f.header.count, 0u); CHECK(f.bitmap_reads > 0);
        CHECK_EQ(w.remove(7, id, &Sink::result, &s, &t), KILN_ERR_NOT_FOUND);
    }
    kmk_test::end("pins writes: valid removal, immediate unknown/stale id refusal and copied before-value");
    kmk_test::begin();
    {
        for (int bad = 0; bad < 3; ++bad) {
            Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s; const auto id = make(w, s); uint64_t t = 0;
            CHECK_EQ(w.remove(7, id, &Sink::result, &s, &t), KILN_OK);
            if (bad == 0) f.slots = 0;
            if (bad == 1) f.bits[0] = 0;
            if (bad == 2) f.nodes[0x2000].name[0] = 'R';  // same slot, generation deliberately unchanged
            w.drain(1); CHECK_EQ(f.removes, 0); CHECK_EQ(s.done.back().status, KILN_PIN_NOT_FOUND);
            if (bad == 0) CHECK_EQ(f.bitmap_reads, 0);
        }
    }
    kmk_test::end("pins writes: out-of-range before bitmap, unoccupied slot and reused payload refuse before native remove");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        f.fault_create = true; create(w, s); w.drain(1); CHECK_EQ(s.done.back().status, KILN_PIN_GAME_REFUSED); CHECK_EQ(f.header.count, 0u);
        f.fault_create = false; w.poll(1); const auto id = make(w, s); f.fault_remove = true; uint64_t t = 0;
        CHECK_EQ(w.remove(7, id, &Sink::result, &s, &t), KILN_OK); w.drain(1);
        CHECK_EQ(s.done.back().status, KILN_PIN_GAME_REFUSED); CHECK_EQ(f.header.count, 1u);
    }
    kmk_test::end("pins writes: guarded native faults yield failed receipts without deleting unrelated pins");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        make(w, s); create(w, s); const auto done = s.done.size(); f.owners.erase(7); w.owner_gone(7); w.drain(1);
        CHECK_EQ(s.done.size(), done); CHECK_EQ(f.header.count, 1u); CHECK_EQ(f.creates, 1);
    }
    kmk_test::end("pins writes: owner revoke drops pending writes and callbacks, never accepted pins");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Sink s;
        create(w, s); w.lost("world stopped"); CHECK(s.done.empty()); w.drain(2);
        CHECK_EQ(s.done.size(), 1u); CHECK_EQ(s.done[0].status, KILN_PIN_CANCELLED); CHECK_EQ(f.creates, 0);
        create(w, s); f.registry = 0x8000; w.drain(2); CHECK_EQ(s.done.back().status, KILN_PIN_CANCELLED); CHECK_EQ(f.creates, 0);
    }
    kmk_test::end("pins writes: live owners receive CANCELLED at Pre for world/session/registry replacement");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w);
        KilnPinsStatus s{}; s.size = sizeof s; CHECK_EQ(w.status(&s), KILN_OK);
        CHECK_EQ(s.capabilities, KILN_PINS_READ | KILN_PINS_EVENTS | KILN_PINS_CREATE | KILN_PINS_REMOVE);
        w.lost("world stopped"); s.size = sizeof s; CHECK_EQ(w.status(&s), KILN_ERR_UNAVAILABLE); CHECK_EQ(s.capabilities, 0u);
    }
    kmk_test::end("pins writes: capability bits require the reachable registry and qualified write support");
    return kmk_test::finish("pins_write_test");
}
