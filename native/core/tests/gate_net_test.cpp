// SPDX-License-Identifier: MIT
// Host test of the Gate in multiplayer, the pure part (src/services/gate_net.cpp, G1b; DESIGN 2.6, 2.7): the request codec
// against a hostile client (bounds, kinds a client may never ask), the client's outbox, the server's per-peer view updates
// (interest sets, removals first, the 4 KiB/s budget with the newest state winning, the 64 KiB join snapshot, nothing
// when no mod holds anything) and the client's store (updates in order, a gap asks for a reset, a malformed update
// changes nothing). Run by test-gate-save.sh (ASan/UBSan).
#include <cstdio>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "../src/services/gate_net.cpp"

using namespace kiln::gate_net;
using json = nlohmann::json;

namespace {
int g_fail = 0, g_pass = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}
KilnContentValue F(double v) {
    KilnContentValue c{};
    c.type = KILN_CV_FLOAT;
    c.f = v;
    return c;
}
const Key kWolf{KILN_GATE_KEY_ENTITY, 4711, 3}, kBear{KILN_GATE_KEY_ENTITY, 4712, 1}, kWorld{KILN_GATE_KEY_WORLD, 0, 0};

Entry hold(const char* registry, const char* field, Key key, const char* mod, double lo) {
    Entry e{registry, field, key, {}};
    Hold h;
    h.mod = mod;
    h.label = mod;
    h.kind = KILN_GATE_MIN;
    h.lo = F(lo);
    h.generation = 1;
    e.holds.push_back(h);
    return e;
}

void test_requests() {
    Request r;
    r.ticket = 77;
    r.ref = "creatureState[e:4711.3].attributes.stamina";
    r.value = F(50);
    r.mod = "my-mod";
    r.source = "stamina potion";
    Request back;
    std::string why;
    check(decode_request(encode_request(r), back, why) && back.ticket == 77 && back.ref == r.ref && back.mod == "my-mod" &&
              back.value.type == KILN_CV_FLOAT && back.value.f == 50 && back.kind == KILN_GATE_ONCE && back.source == r.source,
          "request: round trip");
    auto refused = [&](json o, const char* what) {
        Request x;
        std::string w;
        const bool ok = decode_request(o.dump(), x, w);
        check(!ok && w.rfind("gate:request", 0) == 0, what);
    };
    const json good = json::parse(encode_request(r));
    json j = good;
    j["kind"] = KILN_GATE_RAW_WRITE;
    refused(j, "request: a raw write from a client is refused");
    j = good;
    j["kind"] = KILN_GATE_RAW_PATCH;
    refused(j, "request: a raw patch from a client is refused");
    j = good;
    j["flags"] = KILN_GATE_NOW;
    refused(j, "request: a write applied at once from a client is refused");
    j = good;
    j["ticket"] = 0;
    refused(j, "request: ticket 0 is refused");
    j = good;
    j["ref"] = std::string(kMaxRefBytes + 1, 'x');
    refused(j, "request: an over-long ref is refused");
    j = good;
    j["mod"] = "Evil Mod";
    refused(j, "request: a mod id that is not one is refused");
    j = good;
    j["value"] = {{"guid", "00"}};
    refused(j, "request: a GUID value from a client is refused");
    j = good;
    j["json"] = std::string(kMaxJsonBytes + 1, 'x');
    refused(j, "request: action arguments over 64 KiB are refused");
    j = good;
    j["v"] = 2;
    refused(j, "request: another version is refused");
    j = good;
    j["kind"] = KILN_GATE_ACTION;
    refused(j, "request: an action without arguments is refused");
    j["json"] = "{\"give\":{\"item\":\"game:wood\",\"count\":5}}";
    Request act;
    check(decode_request(j.dump(), act, why) && act.kind == KILN_GATE_ACTION, "request: an action with arguments is read");
    Request junk;
    check(!decode_request("{not json", junk, why) && !decode_request(std::string(kMaxRequestBytes + 1, ' '), junk, why),
          "request: garbage and over-long text are refused");

    Outbox box;
    for (size_t i = 0; i < kOutboxLimit; ++i) box.push(r);
    check(!box.push(r) && box.size() == kOutboxLimit, "outbox: bounded (256)");
    check(box.take().size() == kOutboxLimit && box.size() == 0, "outbox: take empties it, oldest first");
}

void test_views() {
    Views v;
    check(v.next(1, {kWolf}, kPeerBytesPerSecond, false).empty() && v.keys().empty(),
          "views: nothing to send while no mod holds anything (zero cost)");
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 50), hold("creatureState", "health", kBear, "other", 10),
              hold("worldState", "timeScale", kWorld, "my-mod", 2)});
    check(v.keys().size() == 3, "views: the keys with holds (for interest sets)");
    const std::string first = v.next(1, {kWolf, kWorld}, kJoinSnapshotBytes, true);
    const json f = json::parse(first);
    check(f["reset"] == true && f["prev"] == 0 && f["set"].size() == 2, "views: a join gets a reset with its interest set (not the bear)");
    check(f["set"][0]["h"][0]["m"] == "my-mod" && f["set"][0]["h"][0]["lo"] == 50.0, "views: an entry names the hold's mod and bound");
    check(v.next(1, {kWolf, kWorld}, kPeerBytesPerSecond, false).empty(), "views: nothing changed: nothing sent");

    // the hold changes twice before the next pass: only the newest goes
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 60), hold("worldState", "timeScale", kWorld, "my-mod", 2)});
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 70), hold("worldState", "timeScale", kWorld, "my-mod", 2)});
    const json d = json::parse(v.next(1, {kWolf, kWorld}, kPeerBytesPerSecond, false));
    check(d["reset"] == false && d["prev"] == f["seq"] && d["set"].size() == 1 && d["set"][0]["h"][0]["lo"] == 70.0,
          "views: a delta names the update before it and carries the newest value only");

    // released: a removal
    v.update({hold("worldState", "timeScale", kWorld, "my-mod", 2)});
    const json g = json::parse(v.next(1, {kWolf, kWorld}, kPeerBytesPerSecond, false));
    check(g.contains("gone") && g["gone"].size() == 1 && g["gone"][0]["f"] == "attributes.stamina" && !g.contains("set"),
          "views: a released hold goes as a removal");
    // out of interest (the peer walked away from the wolf): gone too
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 80), hold("worldState", "timeScale", kWorld, "my-mod", 2)});
    v.next(1, {kWolf, kWorld}, kPeerBytesPerSecond, false);
    const json h = json::parse(v.next(1, {kWorld}, kPeerBytesPerSecond, false));
    check(h["gone"].size() == 1 && h["gone"][0]["k"][1] == 4711, "views: a key that left the interest set goes as a removal");

    // the budget: 200 holds, 4 KiB a pass; nothing is lost, removals first
    std::vector<Entry> many;
    std::vector<Key> interest;
    for (uint64_t i = 1; i <= 200; ++i) {
        const Key k{KILN_GATE_KEY_ENTITY, 10000 + i, 1};
        many.push_back(hold("creatureState", "attributes.stamina", k, "my-mod", static_cast<double>(i)));
        interest.push_back(k);
    }
    Views w;
    w.update(many);
    std::vector<Entry> got;
    ViewStore client;
    size_t updates = 0, max_bytes = 0;
    std::string why;
    bool reset = true, ordered = true;
    for (int pass = 0; pass < 100; ++pass) {
        const std::string u = w.next(2, interest, kPeerBytesPerSecond, reset);
        reset = false;
        if (u.empty()) break;
        ++updates;
        max_bytes = std::max(max_bytes, u.size());
        ordered &= client.apply(u, got, why);
    }
    check(ordered && client.entries().size() == 200 && updates > 1 && w.waiting(2) == 0,
          "views: 200 holds over a 4 KiB budget arrive whole over several updates, each taken in order");
    check(max_bytes <= kPeerBytesPerSecond, "views: no update over the budget");
    check(updates <= 200 * 140 / kPeerBytesPerSecond + 3, "views: the budget is used (few updates)");
}

void test_store() {
    Views v;
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 50)});
    ViewStore s;
    std::vector<Entry> changed;
    std::string why;
    const std::string a = v.next(1, {kWolf}, kJoinSnapshotBytes, true);
    check(s.apply(a, changed, why) && changed.size() == 1 && s.entries().size() == 1, "store: the reset is taken");
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 55)});
    const std::string b = v.next(1, {kWolf}, kPeerBytesPerSecond, false);
    v.update({hold("creatureState", "attributes.stamina", kWolf, "my-mod", 60)});
    const std::string c = v.next(1, {kWolf}, kPeerBytesPerSecond, false);
    changed.clear();
    check(!s.apply(c, changed, why) && why.find("follows") != std::string::npos && changed.empty(),
          "store: an update that does not follow the last one taken is refused (the client asks for a reset)");
    check(s.apply(b, changed, why) && s.apply(c, changed, why), "store: in order, both are taken");
    const std::string bad = R"({"v":1,"seq":99,"prev":)" + std::to_string(s.last()) + R"(,"set":[{"r":"x","f":"y","k":[1,2,3],"h":[{"m":"z","k":9}]}]})";
    changed.clear();
    check(!s.apply(bad, changed, why) && changed.empty() && s.entries().begin()->second.holds[0].lo.f == 60,
          "store: a malformed update changes nothing");
    const std::string r = v.next(1, {}, kJoinSnapshotBytes, true);  // the server starts it over with nothing in interest
    changed.clear();
    check(s.apply(r, changed, why) && s.entries().empty() && changed.size() == 1 && changed[0].holds.empty(),
          "store: a reset clears what the game held (each cleared entry reported)");
}
}  // namespace

int main() {
    test_requests();
    test_views();
    test_store();
    std::printf("gate_net_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
