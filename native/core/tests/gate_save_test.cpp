// SPDX-License-Identifier: MIT
// Host test of the Gate's saved records (src/services/gate_save.cpp, G1b; DESIGN 2.5): bundle format 1 round trip,
// newer and malformed bundles kept as they are, migration by ids.lock id, and the load rules over a fake core and a fake
// Kiln.Saves (key matching, parking, drop after 3 loads, owner states with Q2, removal at load: revert, keep, drifted),
// and staging (live records, carried ones, since). Run by test-gate-save.sh (ASan/UBSan).
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "../src/services/gate_save.cpp"

using namespace kiln::gate_save;
using json = nlohmann::json;

namespace {
int g_fail = 0, g_pass = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

Value I(int64_t v) {
    Value x;
    x.type = kCvInt;
    x.i = v;
    x.f = static_cast<double>(v);
    return x;
}
Value F(double v) {
    Value x;
    x.type = kCvFloat;
    x.f = v;
    return x;
}
Value B(bool v) {
    Value x;
    x.type = kCvBool;
    x.i = v ? 1 : 0;
    x.f = v ? 1 : 0;
    return x;
}

Record hold_rec(const std::string& key, uint32_t field, const std::string& name, const std::string& owner) {
    Record r;
    r.key = key;
    r.field = field;
    r.name = name;
    r.owner = owner;
    r.generation = 1;
    r.kind = Kind::Hold;
    r.hold = kHoldMin;
    r.lo = F(50);
    r.cadence = kCadenceStep;
    r.removal = kRemovalRevert;
    r.base = F(120);
    r.last = F(120);
    r.since = 3011;
    r.game.count = 14;
    r.game.last = F(31);
    r.game.step = 90122;
    return r;
}

Record once_rec(const std::string& key, uint32_t field, const std::string& name, const std::string& owner, Value base,
                Value last, uint32_t removal = kRemovalRevert) {
    Record r;
    r.key = key;
    r.field = field;
    r.name = name;
    r.owner = owner;
    r.kind = Kind::Once;
    r.removal = removal;
    r.base = base;
    r.last = last;
    r.since = 10;
    return r;
}

FieldTable creature_table() {
    FieldTable t;
    t.registry = "creatureState";
    t.schema = "0.1.0";
    t.fields = {{1, "health", 1}, {7, "attributes.stamina", 2}, {9, "invulnerable", 3}, {12, "attributes.mana", 2}};
    t.retired = {{4, "oldStamina", 2}};
    return t;
}

// ---- slice 1: the codec and migration ----
void test_codec() {
    Bundle b;
    b.registry = "creatureState";
    b.schema = "0.1.0";
    b.kiln = "0.2.0-dev.32";
    b.records.push_back(hold_rec("t:6a1f0000-0000-0000-0000-000000000001@1024.5,88.0,-310.2", 7, "attributes.stamina", "my-mod"));
    Record range = hold_rec("c:0110000100abcdef.2", 1, "health", "other-mod");
    range.hold = kHoldRange;
    range.lo = I(10);
    range.hi = I(500);
    range.base = I(250);
    range.last = I(250);
    range.cadence = kCadenceDefault;
    range.game = {};
    b.records.push_back(range);
    Record pin = hold_rec("world", 9, "invulnerable", "emf:big_stacks");
    pin.hold = kHoldPin;
    pin.lo = B(true);
    pin.removal = kRemovalKeep;
    pin.base = B(false);
    pin.last = B(true);
    pin.generation = 0;
    b.records.push_back(pin);
    Record once = once_rec("pet:42", 12, "attributes.mana", "my-mod", F(80.25), F(10.5));
    once.missed = 2;
    once.parked = "unmatched";
    b.records.push_back(once);
    Record list = once_rec("world", 13, "buffs", "my-mod", Value{}, Value{});
    list.base.list = "[1,2]";
    list.last.list = "[1,2,3]";
    b.records.push_back(list);

    const std::string text = encode(b);
    const json j = json::parse(text);
    check(j["format"] == 1 && j["registry"] == "creatureState" && j["schema"] == "0.1.0" && j["kiln"] == "0.2.0-dev.32",
          "codec: the bundle header (format 1, registry, schema, kiln)");
    const json& r0 = j["records"][0];
    check(r0["key"] == b.records[0].key && r0["field"] == 7 && r0["name"] == "attributes.stamina" && r0["owner"] == "my-mod" &&
              r0["generation"] == 1 && r0["kind"] == "hold" && r0["hold"] == "min" && r0["lo"] == 50.0 &&
              r0["cadence"] == "step" && r0["removal"] == "revert" && r0["base"] == 120.0 && r0["last"] == 120.0 &&
              r0["since"] == 3011 && r0["game"]["count"] == 14 && r0["game"]["last"] == 31.0 && r0["game"]["step"] == 90122,
          "codec: a min hold is written in the design's form (DESIGN 2.5)");
    check(!r0.contains("hi") && !r0.contains("missed") && !r0.contains("parked"),
          "codec: a min hold has no hi; a live record has no missed/parked members");
    check(j["records"][1]["lo"].is_number_integer() && j["records"][1]["hi"] == 500 && !j["records"][1].contains("cadence") &&
              !j["records"][1].contains("game"),
          "codec: a range hold of an int field keeps integers; default cadence and no game changes are left out");
    check(j["records"][2]["lo"] == true && j["records"][2]["removal"] == "keep" && j["records"][2]["generation"] == 0,
          "codec: a bool pin, keep removal, generation 0");
    check(j["records"][3]["kind"] == "once" && !j["records"][3].contains("hold") && j["records"][3]["missed"] == 2 &&
              j["records"][3]["parked"] == "unmatched",
          "codec: a once record with its parked state");
    check(j["records"][4]["base"] == json::array({1, 2}) && j["records"][4]["last"] == json::array({1, 2, 3}),
          "codec: a list field's values are JSON arrays");

    const DecodeResult d = decode(text);
    bool same = d.status == DecodeResult::Status::Ok && d.bundle.records.size() == b.records.size() && d.skipped == 0;
    for (size_t i = 0; same && i < b.records.size(); ++i) {
        const Record &x = b.records[i], &y = d.bundle.records[i];
        same = x.key == y.key && x.field == y.field && x.name == y.name && x.owner == y.owner && x.generation == y.generation &&
               x.kind == y.kind && x.hold == y.hold && x.lo == y.lo && x.hi == y.hi && x.cadence == y.cadence &&
               x.removal == y.removal && x.base == y.base && x.last == y.last && x.since == y.since &&
               x.game.count == y.game.count && x.game.last == y.game.last && x.game.step == y.game.step &&
               x.missed == y.missed && x.parked == y.parked;
    }
    check(same, "codec: decode(encode(b)) gives every record back, member for member");
    check(d.bundle.records.size() > 1 && d.bundle.records[0].lo.type == kCvFloat && d.bundle.records[1].lo.type == kCvInt &&
              d.bundle.records[2].lo.type == kCvBool,
          "codec: value types survive (float 50.0 stays float, int stays int, bool stays bool)");
    check(encode(d.bundle) == text, "codec: the round trip is byte for byte");

    // members a newer Kiln of format 1 added survive a round trip through this one
    json k = json::parse(text);
    k["records"][0]["futureMember"] = {{"x", 1}};
    const DecodeResult e = decode(k.dump());
    check(e.status == DecodeResult::Status::Ok && json::parse(encode(e.bundle))["records"][0]["futureMember"]["x"] == 1,
          "codec: an unknown member of a record is written back unchanged");

    json newer = json::parse(text);
    newer["format"] = 2;
    const DecodeResult n = decode(newer.dump());
    check(n.status == DecodeResult::Status::Newer && !n.error.empty(), "codec: a newer format is refused (the file is kept)");
    check(decode("{not json").status == DecodeResult::Status::Malformed, "codec: text that is not JSON is malformed");
    check(decode("[1,2]").status == DecodeResult::Status::Malformed, "codec: a bundle that is not an object is malformed");
    json bad = json::parse(text);
    bad["records"][1].erase("owner");
    bad["records"][2]["kind"] = "sometimes";
    const DecodeResult s = decode(bad.dump());
    check(s.status == DecodeResult::Status::Ok && s.skipped == 2 && s.bundle.records.size() == 3,
          "codec: a record without an owner or with an unknown kind is skipped and counted, the others read");
}

void test_migration() {
    const FieldTable t = creature_table();
    Record same = hold_rec("world", 7, "attributes.stamina", "m");
    check(migrate(t, same) == Migration::Same && same.name == "attributes.stamina", "migration: a field of the same id and name");
    Record renamed = hold_rec("world", 7, "stamina", "m");
    check(migrate(t, renamed) == Migration::Renamed && renamed.name == "attributes.stamina",
          "migration: a renamed field maps by its ids.lock id to its current name");
    Record retired = hold_rec("world", 4, "oldStamina", "m");
    check(migrate(t, retired) == Migration::Retired && std::string(migration_token(Migration::Retired)) == "retired_field",
          "migration: a retired field's record is parked (retired_field), never applied");
    Record unknown = hold_rec("world", 99, "fromANewerKiln", "m");
    check(migrate(t, unknown) == Migration::Unknown && unknown.name == "fromANewerKiln",
          "migration: an id this build does not know is parked (unknown_field) and keeps its name");
    Record byname = hold_rec("world", 99, "health", "m");
    check(migrate(t, byname) == Migration::Unknown, "migration: ids decide, never names (an unknown id with a known name)");
    Record typed = once_rec("world", 1, "health", "m", F(1.5), F(2.5));  // health is an int field
    check(migrate(t, typed) == Migration::TypeChanged, "migration: a float value for an int field is parked (type_changed)");
    Record intf = once_rec("world", 7, "attributes.stamina", "m", I(3), I(4));  // an int value is fine for a float field
    check(migrate(t, intf) == Migration::Same, "migration: an integer value for a float field applies");
}
}  // namespace

int main() {
    test_codec();
    test_migration();
    std::printf("gate_save_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
