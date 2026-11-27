// SPDX-License-Identifier: MIT
// The Gate's instance records saved with the world (gate_save.h; DESIGN 2.5): the format 1 codec, migration by ids.lock
// id, and the engine that stages the core's records and decides, per saved record, at a world's load.
// gate: exempt kiln record (Kiln's own save records; no game memory)
#include "gate_save.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "nlohmann/json.hpp"

namespace kiln::gate_save {
namespace {
using json = nlohmann::json;
using ojson = nlohmann::ordered_json;  // the bundle keeps the design's member order: diffs of two saves stay readable

const char* hold_name(uint32_t h) {
    switch (h) {
        case kHoldPin: return "pin";
        case kHoldMin: return "min";
        case kHoldMax: return "max";
        case kHoldRange: return "range";
        default: return nullptr;
    }
}
uint32_t hold_of(const std::string& s) {
    if (s == "pin") return kHoldPin;
    if (s == "min") return kHoldMin;
    if (s == "max") return kHoldMax;
    if (s == "range") return kHoldRange;
    return kHoldNone;
}
const char* cadence_name(uint32_t c) {
    switch (c) {
        case kCadenceStep: return "step";
        case kCadenceChange: return "change";
        case kCadenceInline: return "inline";
        default: return nullptr;
    }
}
uint32_t cadence_of(const std::string& s) {
    if (s == "step") return kCadenceStep;
    if (s == "change") return kCadenceChange;
    if (s == "inline") return kCadenceInline;
    return kCadenceDefault;
}

std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}
bool unhex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != n * 2) return false;
    auto v = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; ++i) {
        const int hi = v(s[2 * i]), lo = v(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return true;
}

// A value in JSON: null (none), a bool, an integer (INT), a number with a fraction or exponent (FLOAT), {"time": s},
// {"guid": hex}, or an array (a list field). The JSON number form keeps int and float apart (50 vs 50.0).
ojson value_json(const Value& v) {
    if (!v.list.empty()) return ojson::parse(v.list, nullptr, false);
    switch (v.type) {
        case kCvBool: return ojson(v.i != 0);
        case kCvInt: return ojson(v.i);
        case kCvFloat: return std::isfinite(v.f) ? ojson(v.f) : ojson(nullptr);
        case kCvTime: return ojson{{"time", v.f}};
        case kCvGuid: return ojson{{"guid", hex(v.guid, 16)}};
        default: return ojson(nullptr);
    }
}
bool value_of(const ojson& j, Value& v) {
    v = Value{};
    if (j.is_null()) return true;
    if (j.is_boolean()) {
        v.type = kCvBool;
        v.i = j.get<bool>() ? 1 : 0;
        v.f = static_cast<double>(v.i);
        return true;
    }
    if (j.is_number_integer()) {
        v.type = kCvInt;
        v.i = j.is_number_unsigned() ? static_cast<int64_t>(j.get<uint64_t>()) : j.get<int64_t>();
        v.f = static_cast<double>(v.i);
        return true;
    }
    if (j.is_number_float()) {
        v.type = kCvFloat;
        v.f = j.get<double>();
        return true;
    }
    if (j.is_array()) {
        v.list = j.dump();
        return true;
    }
    if (j.is_object() && j.size() == 1 && j.contains("time") && j["time"].is_number()) {
        v.type = kCvTime;
        v.f = j["time"].get<double>();
        v.i = static_cast<int64_t>(std::llround(v.f * 1e9));
        return true;
    }
    if (j.is_object() && j.size() == 1 && j.contains("guid") && j["guid"].is_string()) {
        v.type = kCvGuid;
        return unhex(j["guid"].get<std::string>(), v.guid, 16);
    }
    return false;
}

// the members encode() writes itself; anything else in a record read is kept in Record::extra
constexpr const char* kKnown[] = {"key",     "field", "name",    "owner",  "generation", "kind", "hold",  "lo",
                                  "hi",      "cadence", "removal", "base", "last",       "since", "game", "missed",
                                  "parked"};
bool known_member(const std::string& k) {
    for (const char* m : kKnown)
        if (k == m) return true;
    return false;
}

ojson record_json(const Record& r) {
    ojson o;
    o["key"] = r.key;
    o["field"] = r.field;
    o["name"] = r.name;
    o["owner"] = r.owner;
    o["generation"] = r.generation;
    o["kind"] = r.kind == Kind::Hold ? "hold" : "once";
    if (r.kind == Kind::Hold) {
        if (const char* h = hold_name(r.hold)) o["hold"] = h;
        if (r.hold == kHoldPin || r.hold == kHoldMin || r.hold == kHoldRange) o["lo"] = value_json(r.lo);
        if (r.hold == kHoldMax || r.hold == kHoldRange) o["hi"] = value_json(r.hi);
        if (const char* c = cadence_name(r.cadence)) o["cadence"] = c;
    }
    o["removal"] = r.removal == kRemovalKeep ? "keep" : "revert";
    o["base"] = value_json(r.base);
    o["last"] = value_json(r.last);
    o["since"] = r.since;
    if (r.game.count != 0) o["game"] = ojson{{"count", r.game.count}, {"last", value_json(r.game.last)}, {"step", r.game.step}};
    if (r.missed != 0) o["missed"] = r.missed;
    if (!r.parked.empty()) o["parked"] = r.parked;
    if (!r.extra.empty()) {
        const ojson x = ojson::parse(r.extra, nullptr, false);
        if (x.is_object())
            for (const auto& [k, v] : x.items())
                if (!known_member(k)) o[k] = v;
    }
    return o;
}

template <class T>
bool get_uint(const ojson& o, const char* k, T& out) {
    if (!o.contains(k)) return true;
    if (!o[k].is_number_unsigned()) return false;
    out = static_cast<T>(o[k].get<uint64_t>());
    return true;
}

bool record_of(const ojson& o, Record& r, std::string& why) {
    if (!o.is_object()) return why = "not an object", false;
    if (!o.contains("key") || !o["key"].is_string() || o["key"].get<std::string>().empty()) return why = "no key", false;
    if (!o.contains("owner") || !o["owner"].is_string() || o["owner"].get<std::string>().empty()) return why = "no owner", false;
    if (!o.contains("field") || !o["field"].is_number_unsigned()) return why = "no field id", false;
    if (!o.contains("kind") || !o["kind"].is_string()) return why = "no kind", false;
    r = Record{};
    r.key = o["key"].get<std::string>();
    r.owner = o["owner"].get<std::string>();
    r.field = static_cast<uint32_t>(o["field"].get<uint64_t>());
    if (o.contains("name") && o["name"].is_string()) r.name = o["name"].get<std::string>();
    const std::string kind = o["kind"].get<std::string>();
    if (kind == "hold") r.kind = Kind::Hold;
    else if (kind == "once") r.kind = Kind::Once;
    else return why = "unknown kind '" + kind + "'", false;
    if (!get_uint(o, "generation", r.generation) || r.generation > 1) return why = "bad generation", false;
    if (r.kind == Kind::Hold) {
        if (!o.contains("hold") || !o["hold"].is_string() || (r.hold = hold_of(o["hold"].get<std::string>())) == kHoldNone)
            return why = "a hold without a hold kind", false;
        if (o.contains("lo") && !value_of(o["lo"], r.lo)) return why = "bad lo", false;
        if (o.contains("hi") && !value_of(o["hi"], r.hi)) return why = "bad hi", false;
        if ((r.hold == kHoldPin || r.hold == kHoldMin || r.hold == kHoldRange) && r.lo.empty()) return why = "a hold without lo", false;
        if ((r.hold == kHoldMax || r.hold == kHoldRange) && r.hi.empty()) return why = "a hold without hi", false;
        if (o.contains("cadence") && o["cadence"].is_string()) r.cadence = cadence_of(o["cadence"].get<std::string>());
    }
    if (o.contains("removal")) {
        if (!o["removal"].is_string()) return why = "bad removal", false;
        const std::string rm = o["removal"].get<std::string>();
        if (rm == "keep") r.removal = kRemovalKeep;
        else if (rm == "revert") r.removal = kRemovalRevert;
        else return why = "unknown removal '" + rm + "'", false;
    }
    if (o.contains("base") && !value_of(o["base"], r.base)) return why = "bad base", false;
    if (o.contains("last") && !value_of(o["last"], r.last)) return why = "bad last", false;
    if (!get_uint(o, "since", r.since)) return why = "bad since", false;
    if (o.contains("game")) {
        const ojson& g = o["game"];
        if (!g.is_object() || !get_uint(g, "count", r.game.count) || !get_uint(g, "step", r.game.step) ||
            (g.contains("last") && !value_of(g["last"], r.game.last)))
            return why = "bad game", false;
    }
    if (!get_uint(o, "missed", r.missed)) return why = "bad missed", false;
    if (o.contains("parked") && o["parked"].is_string()) r.parked = o["parked"].get<std::string>();
    ojson extra = ojson::object();
    for (const auto& [k, v] : o.items())
        if (!known_member(k)) extra[k] = v;
    if (!extra.empty()) r.extra = extra.dump();
    return true;
}

// Whether a saved value fits a field of KILN_REGISTRY_TYPE_* `type` (0: any). An integer fits a float field (the JSON
// form of 120.0 written by another tool); a fraction never fits an int field.
bool fits(uint32_t type, const Value& v) {
    if (v.empty() || type == 0) return true;
    switch (type) {
        case 1: case 4: case 5: return v.list.empty() && (v.type == kCvInt);           // INT, ENUM, ID
        case 2: return v.list.empty() && (v.type == kCvFloat || v.type == kCvInt || v.type == kCvTime);  // FLOAT
        case 3: return v.list.empty() && (v.type == kCvBool || (v.type == kCvInt && (v.i == 0 || v.i == 1)));  // BOOL
        case 6: return !v.list.empty();                                                 // LIST
        default: return true;
    }
}
}  // namespace

bool operator==(const Value& a, const Value& b) {
    if (a.list != b.list || a.type != b.type) return false;
    switch (a.type) {
        case kCvBool: case kCvInt: return a.i == b.i;
        case kCvFloat: case kCvTime: return a.f == b.f || (std::isnan(a.f) && std::isnan(b.f));
        case kCvGuid: return std::memcmp(a.guid, b.guid, 16) == 0;
        default: return true;
    }
}

std::string encode(const Bundle& b) {
    ojson o;
    o["format"] = kFormat;
    o["registry"] = b.registry;
    o["schema"] = b.schema;
    o["kiln"] = b.kiln;
    ojson recs = ojson::array();
    for (const Record& r : b.records) recs.push_back(record_json(r));
    o["records"] = std::move(recs);
    return o.dump();
}

DecodeResult decode(std::string_view text) {
    DecodeResult d;
    if (text.size() > kMaxBundleBytes) {
        d.status = DecodeResult::Status::Malformed;
        d.error = "larger than " + std::to_string(kMaxBundleBytes >> 20) + " MiB";
        return d;
    }
    const ojson o = ojson::parse(text, nullptr, false);
    if (o.is_discarded() || !o.is_object()) {
        d.status = DecodeResult::Status::Malformed;
        d.error = o.is_discarded() ? "not JSON" : "not a JSON object";
        return d;
    }
    if (!o.contains("format") || !o["format"].is_number_integer()) {
        d.status = DecodeResult::Status::Malformed;
        d.error = "no format";
        return d;
    }
    const int64_t format = o["format"].get<int64_t>();
    if (format > kFormat) {
        d.status = DecodeResult::Status::Newer;
        d.error = "format " + std::to_string(format) + " is newer than this Kiln's " + std::to_string(kFormat);
        return d;
    }
    if (format < 1) {
        d.status = DecodeResult::Status::Malformed;
        d.error = "format " + std::to_string(format);
        return d;
    }
    d.bundle.format = static_cast<int>(format);
    if (o.contains("registry") && o["registry"].is_string()) d.bundle.registry = o["registry"].get<std::string>();
    if (o.contains("schema") && o["schema"].is_string()) d.bundle.schema = o["schema"].get<std::string>();
    if (o.contains("kiln") && o["kiln"].is_string()) d.bundle.kiln = o["kiln"].get<std::string>();
    if (o.contains("records")) {
        if (!o["records"].is_array()) {
            d.status = DecodeResult::Status::Malformed;
            d.error = "records is not a list";
            return d;
        }
        for (const ojson& r : o["records"]) {
            Record rec;
            std::string why;
            if (record_of(r, rec, why)) d.bundle.records.push_back(std::move(rec));
            else {
                ++d.skipped;
                if (d.error.empty()) d.error = why;
            }
        }
    }
    return d;
}

Migration migrate(const FieldTable& t, Record& r) {
    for (const FieldInfo& f : t.fields) {
        if (f.id != r.field) continue;
        if (!fits(f.type, r.base) || !fits(f.type, r.last) || !fits(f.type, r.lo) || !fits(f.type, r.hi))
            return Migration::TypeChanged;
        if (r.name == f.name) return Migration::Same;
        r.name = f.name;
        return Migration::Renamed;
    }
    for (const FieldInfo& f : t.retired)
        if (f.id == r.field) return Migration::Retired;
    return Migration::Unknown;
}

const char* migration_token(Migration m) {
    switch (m) {
        case Migration::Retired: return "retired_field";
        case Migration::Unknown: return "unknown_field";
        case Migration::TypeChanged: return "type_changed";
        default: return "";
    }
}

// ---- the engine (slice 2) ----
void Engine::load(const std::vector<std::pair<std::string, std::string>>&, uint32_t, uint64_t) {}
void Engine::pump(uint64_t) {}
std::vector<std::pair<std::string, std::string>> Engine::stage(uint32_t, uint64_t) { return {}; }
void Engine::close() {}
std::string Engine::report_json() const { return "{}"; }
size_t Engine::waiting() const { return 0; }

}  // namespace kiln::gate_save
