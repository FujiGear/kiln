// SPDX-License-Identifier: MIT
// Fake native pool: no game, no Windows/Wine. The production queue/drain, validation and slot guards are real.
#include <atomic>
#include <cstring>
#include <map>
#include <thread>
#include <set>
#include <string>
#include <vector>
#include "check.h"
#include "pins_gate.h"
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

// The Gate's personalPins kind (pins_gate.h) over a Watch: kiln.pins' table forwards to it, and a fake kiln.internal.gate
// (and .actions) keeps the kind's descriptor and the calls' records, so a case reads and acts as the Gate's turn would.
Watch* g_watch = nullptr;
KilnResult KILN_CALL p_status(KilnPinsStatus* out) { return g_watch->status(out); }
KilnResult KILN_CALL p_snapshot(KilnPin* out, uint32_t cap, uint32_t* count) { return g_watch->snapshot(out, cap, count); }
KilnResult KILN_CALL p_remove(KilnOwner o, uint64_t id, KilnPinDoneFn d, void* u, uint64_t* t) { return g_watch->remove(o, id, d, u, t); }
const KilnPinsApi kPins = {{sizeof(KilnPinsApi), KILN_PINS_VERSION}, &p_status, &p_snapshot, nullptr, nullptr, nullptr, &p_remove};
KilnGateKindDesc g_desc{};
std::vector<std::string> g_receipts;
KilnResult KILN_CALL g_register(KilnOwner, const KilnGateKindDesc* d, uint32_t* kind, uint32_t* first) { g_desc = *d; *kind = 1; *first = 100; return KILN_OK; }
KilnResult KILN_CALL g_actions(KilnOwner, const KilnGateKindDesc*, uint32_t, const KilnGateActionDesc*, uint32_t) { return KILN_OK; }
KilnResult KILN_CALL g_record(const KilnGateActionRecord* r) { g_receipts.emplace_back(r->receipt.ptr ? r->receipt.ptr : "", r->receipt.len); return KILN_OK; }
// the kind's action table keeps the actions table for its records: both live as long as the process, as the core's do
const KilnGateInternalApi kGate = [] {
    KilnGateInternalApi t{}; t.header = {sizeof t, KILN_GATE_INTERNAL_VERSION}; t.kind_desc_size = sizeof(KilnGateKindDesc);
    t.bind_write_size = sizeof(KilnGateBindWrite); t.register_kind = &g_register; return t;
}();
const KilnGateActionsInternalApi kGateActions = {{sizeof(KilnGateActionsInternalApi), KILN_GATE_ACTIONS_INTERNAL_VERSION},
                                                 sizeof(KilnGateActionDesc), sizeof(KilnGateActionRecord), &g_actions, &g_record};
struct Gate {
    GateKind kind{&kPins};
    explicit Gate(Watch& w) {
        g_watch = &w; g_desc = {}; g_receipts.clear();
        std::string why; CHECK(kind.kind.attach(&kGate, &kGateActions, 99, &why));
    }
    KilnResult count(int64_t* out) {
        const KilnGateKey key{sizeof(KilnGateKey), KILN_GATE_KEY_WORLD, 0, 0}; KilnContentValue v{};
        const KilnResult rc = g_desc.read(g_desc.user, &key, 0, &v); *out = v.i; return rc;
    }
    KilnGateResult remove(const std::string& json, KilnOwner owner = 7) {
        const KilnGateKey key{sizeof(KilnGateKey), KILN_GATE_KEY_WORLD, 0, 0};
        KilnGateBindWrite w{}; w.size = sizeof w; w.bind = KILN_GATE_BIND_ACTION; w.field = kiln::gate::schema::kPersonalPinsFieldRemove;
        w.owner = owner; w.json = {json.data(), json.size()};
        KilnGateResult r{}; r.size = sizeof r; CHECK_EQ(g_desc.action(g_desc.user, &key, &w, &r), KILN_OK); return r;
    }
};
std::string hex(uint64_t id) { char t[24]; std::snprintf(t, sizeof t, "0x%llx", static_cast<unsigned long long>(id)); return t; }
bool starts(const char* text, const char* prefix) { return std::strncmp(text, prefix, std::strlen(prefix)) == 0; }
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
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); w.writes_enabled(true); Gate g(w); Sink s; int64_t n = -1;
        CHECK(std::string(g_desc.registry.ptr, g_desc.registry.len) == "personalPins");
        CHECK_EQ(g_desc.flags, KILN_GATE_KIND_NO_SAVE | KILN_GATE_KIND_READ_ANY_THREAD);
        CHECK_EQ(g_desc.world_kind, KILN_WORLD_CLIENT); CHECK_EQ(g_desc.side, KILN_SIDE_CLIENT); CHECK_EQ(g_desc.field_count, 2u);
        CHECK_EQ(g.count(&n), KILN_ERR_UNAVAILABLE);  // no copy yet: never a made-up 0
        w.poll(1); CHECK_EQ(g.count(&n), KILN_OK); CHECK_EQ(n, 0);
        make(w, s); make(w, s); CHECK_EQ(g.count(&n), KILN_OK); CHECK_EQ(n, 2);
        int64_t other = -1; KilnResult rc = KILN_ERR_INTERNAL;
        std::thread([&] { rc = g.count(&other); }).join();  // READ_ANY_THREAD: kiln.pins' copy under its lock
        CHECK_EQ(rc, KILN_OK); CHECK_EQ(other, 2); CHECK_EQ(f.header.count, 2u);
        w.lost("world stopped"); CHECK_EQ(g.count(&n), KILN_ERR_UNAVAILABLE);
    }
    kmk_test::end("pins gate: personalPins.count reads kiln.pins' published copy (any thread), unavailable without one");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Gate g(w); Sink s; int64_t n = 0;
        const auto a = make(w, s), b = make(w, s); const auto before = f.removes;
        auto r = g.remove("{\"id\": \"" + hex(a) + "\"}");
        CHECK_EQ(r.outcome, KILN_GATE_APPLIED); CHECK_EQ(f.removes, before);  // queued: nothing runs until the client Pre
        CHECK_EQ(g_receipts.size(), 1u); CHECK(!g_receipts.empty() && starts(g_receipts[0].c_str(), "{\"queued\":true,\"ticket\":"));
        r = g.remove("{\"id\": \"" + std::to_string(b) + "\"}"); CHECK_EQ(r.outcome, KILN_GATE_APPLIED);  // decimal too
        w.drain(1); CHECK_EQ(f.removes, before + 2); CHECK_EQ(f.header.count, 0u); CHECK_EQ(g.count(&n), KILN_OK); CHECK_EQ(n, 0);
        CHECK_EQ(s.done.size(), 2u);  // the two creates' receipts only: a Gate call's outcome is the pin event, no mod callback
        r = g.remove("{\"id\": \"" + hex(a) + "\"}");  // gone now: refused at admission with kiln.pins' words
        CHECK_EQ(r.outcome, KILN_GATE_REFUSED); CHECK(starts(r.reason, "gate:refused: NotFound: no live pin 0x"));
    }
    kmk_test::end("pins gate: remove queues through kiln.pins' own remove under the calling mod, receipt queued + ticket");
    kmk_test::begin();
    {
        Fake f; Watch w(true, true, true, f.access(), f.ownership()); start(w); Gate g(w); Sink s;
        const auto id = make(w, s); const auto removes = f.removes;
        for (const char* bad : {"\"0\"", "\"\"", "\"0x\"", "\"-1\"", "\" 5\"", "\"18446744073709551616\"", "\"0x1ffffffffffffffff\"",
                                "\"0xg1\"", "\"1.5\"", "\"12a\"", "7"}) {
            const auto r = g.remove(std::string("{\"id\": ") + bad + "}");
            CHECK_EQ(r.outcome, KILN_GATE_REFUSED); CHECK(starts(r.reason, "gate:range: remove"));
        }
        CHECK_EQ(g.remove("{}").outcome, KILN_GATE_REFUSED);
        uint64_t v = 0; CHECK(parse_id("18446744073709551615", &v)); CHECK_EQ(v, UINT64_MAX); CHECK(parse_id("0XfF", &v)); CHECK_EQ(v, 255u);
        auto r = g.remove("{\"id\": \"0x999\"}"); CHECK_EQ(r.outcome, KILN_GATE_REFUSED); CHECK(starts(r.reason, "gate:refused: NotFound"));
        r = g.remove("{\"id\": \"" + hex(id) + "\"}", 8); CHECK_EQ(r.outcome, KILN_GATE_REFUSED); CHECK(starts(r.reason, "gate:revoked"));
        for (int i = 0; i < 1024; ++i) { uint64_t t = 0; auto p = spec(); CHECK_EQ(w.create(7, &p, &Sink::result, &s, &t), KILN_OK); }
        r = g.remove("{\"id\": \"" + hex(id) + "\"}"); CHECK_EQ(r.outcome, KILN_GATE_REFUSED); CHECK(starts(r.reason, "gate:queue_full"));
        CHECK_EQ(f.removes, removes); CHECK_EQ(f.bitmap_reads, 0);  // nothing reached the game, not even the slot check
        Fake sf; Watch server(false, false, false, sf.access(), sf.ownership()); Gate sg(server); int64_t n = 0;
        r = sg.remove("{\"id\": \"" + hex(id) + "\"}"); CHECK_EQ(r.outcome, KILN_GATE_REFUSED);
        CHECK(starts(r.reason, "gate:unavailable: personal pins are client only")); CHECK_EQ(sg.count(&n), KILN_ERR_UNAVAILABLE);
    }
    kmk_test::end("pins gate: a bad id is refused before kiln.pins; stale id, revoked owner, full queue and a server by their words");
    return kmk_test::finish("pins_write_test");
}
