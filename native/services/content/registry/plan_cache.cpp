// SPDX-License-Identifier: MIT
// kiln.content registry stage: the plan cache (plan_cache.h).
#include "plan_cache.h"

#include <algorithm>

#include "../../../core/src/services/boot_gamedata.h"

namespace kc::registry::plan_cache {

namespace {

std::string sha_hex(const std::string& s) { return kiln::boot_gd::hex_of(kiln::boot_gd::sha256(s)); }

struct Bad {
    std::string why;
};
[[noreturn]] void bad(const std::string& why) { throw Bad{why}; }

const json& at(const json& j, const char* k) {
    if (!j.is_object() || !j.contains(k)) bad(std::string("no ") + k);
    return j[k];
}
std::string str(const json& j, const char* k) {
    const json& v = at(j, k);
    if (!v.is_string()) bad(std::string(k) + " is not text");
    return v.get<std::string>();
}
bool flag(const json& j, const char* k) {
    const json& v = at(j, k);
    if (!v.is_boolean()) bad(std::string(k) + " is not true or false");
    return v.get<bool>();
}
uint64_t num(const json& j, const char* k) {
    const json& v = at(j, k);
    if (!v.is_number_integer() || (!v.is_number_unsigned() && v.get<int64_t>() < 0)) bad(std::string(k) + " is not a whole number");
    return v.get<uint64_t>();
}
const json& arr(const json& j, const char* k) {
    const json& v = at(j, k);
    if (!v.is_array()) bad(std::string(k) + " is not a list");
    return v;
}
template <class E>
E small_enum(const json& j, const char* k, int last) {
    const uint64_t v = num(j, k);
    if (v > static_cast<uint64_t>(last)) bad(std::string(k) + " is out of range");
    return static_cast<E>(v);
}

// ---- values, with their kinds kept (an int stays an int) ----
json value_json(const Value& v) {
    switch (v.kind) {
        case Value::Int: return {{"i", v.i}};
        case Value::Num: return {{"d", v.d}};
        case Value::Bool: return {{"b", v.b}};
        case Value::Text: return {{"t", v.t}};
        case Value::List: {
            json a = json::array();
            for (const Value& x : v.list) a.push_back(value_json(x));
            return {{"l", a}};
        }
        case Value::Struct: {
            json a = json::array();
            for (const Value& x : v.list) a.push_back(value_json(x));
            return {{"k", v.keys}, {"s", a}};
        }
        default: return nullptr;
    }
}
Value value_from(const json& j, int depth = 0) {
    if (depth > 32) bad("a value nests too deep");
    if (j.is_null()) return Value{};
    if (!j.is_object() || j.size() < 1 || j.size() > 2) bad("not a value");
    if (j.contains("i") && j["i"].is_number_integer()) return Value::integer(j["i"].get<int64_t>());
    if (j.contains("d") && j["d"].is_number()) return Value::number(j["d"].get<double>());
    if (j.contains("b") && j["b"].is_boolean()) return Value::boolean(j["b"].get<bool>());
    if (j.contains("t") && j["t"].is_string()) return Value::text(j["t"].get<std::string>());
    if (j.contains("l") && j["l"].is_array()) {
        std::vector<Value> out;
        for (const json& x : j["l"]) out.push_back(value_from(x, depth + 1));
        return Value::of_list(std::move(out));
    }
    if (j.contains("k") && j.contains("s") && j["k"].is_array() && j["s"].is_array() && j["k"].size() == j["s"].size()) {
        Value v;
        v.kind = Value::Struct;
        for (size_t i = 0; i < j["k"].size(); ++i) {
            if (!j["k"][i].is_string()) bad("a struct key is not text");
            v.keys.push_back(j["k"][i].get<std::string>());
            v.list.push_back(value_from(j["s"][i], depth + 1));
        }
        return v;
    }
    bad("not a value");
}
json values_json(const std::vector<Value>& vs) {
    json a = json::array();
    for (const Value& v : vs) a.push_back(value_json(v));
    return a;
}
std::vector<Value> values_from(const json& a) {
    if (!a.is_array()) bad("values are not a list");
    std::vector<Value> out;
    for (const json& x : a) out.push_back(value_from(x));
    return out;
}
json value_map_json(const std::map<std::string, Value>& m) {
    json o = json::object();
    for (const auto& [k, v] : m) o[k] = value_json(v);
    return o;
}
std::map<std::string, Value> value_map_from(const json& o) {
    if (!o.is_object()) bad("values are not an object");
    std::map<std::string, Value> out;
    for (auto it = o.begin(); it != o.end(); ++it) out[it.key()] = value_from(it.value());
    return out;
}
json opt_json(const std::optional<double>& d) { return d ? json(*d) : json(nullptr); }
std::optional<double> opt_from(const json& j, const char* k) {
    const json& v = at(j, k);
    if (v.is_null()) return std::nullopt;
    if (!v.is_number()) bad(std::string(k) + " is not a number");
    return v.get<double>();
}

// ---- the parts of a result ----
json op_json(const Op& op) {
    return {{"set", op.set}, {"value", value_json(op.value)}, {"mul", opt_json(op.mul)}, {"add", opt_json(op.add)}, {"min", opt_json(op.min)},
            {"max", opt_json(op.max)}, {"raiseOnly", op.raise_only}, {"lowerOnly", op.lower_only}};
}
Op op_from(const json& j) {
    Op op;
    op.set = flag(j, "set");
    op.value = value_from(at(j, "value"));
    op.mul = opt_from(j, "mul"), op.add = opt_from(j, "add"), op.min = opt_from(j, "min"), op.max = opt_from(j, "max");
    op.raise_only = flag(j, "raiseOnly"), op.lower_only = flag(j, "lowerOnly");
    return op;
}
json field_ref_json(const FieldRef& f) { return json::array({f.registry, f.id, f.field}); }
FieldRef field_ref_from(const json& j) {
    if (!j.is_array() || j.size() != 3 || !j[0].is_string() || !j[1].is_string() || !j[2].is_string()) bad("not a field");
    return {j[0].get<std::string>(), j[1].get<std::string>(), j[2].get<std::string>()};
}
json entry_ref_json(const EntryRef& e) { return json::array({e.registry, e.id}); }
EntryRef entry_ref_from(const json& j) {
    if (!j.is_array() || j.size() != 2 || !j[0].is_string() || !j[1].is_string()) bad("not an entry");
    return {j[0].get<std::string>(), j[1].get<std::string>()};
}
json element_json(const ElementRef& e) { return {{"on", e.on}, {"list", e.list}, {"all", e.all}, {"index", e.index}, {"leaf", e.leaf}}; }
ElementRef element_from(const json& j) {
    ElementRef e;
    e.on = flag(j, "on"), e.list = str(j, "list"), e.all = flag(j, "all"), e.leaf = str(j, "leaf");
    const uint64_t i = num(j, "index");
    if (i > UINT32_MAX) bad("an element index is out of range");
    e.index = static_cast<uint32_t>(i);
    return e;
}
json refusal_json(const Refusal& x) {
    return {{"mod", x.mod}, {"source", x.source}, {"stage", static_cast<int>(x.stage)}, {"n", x.n}, {"reason", x.reason}, {"entry", x.entry},
            {"registry", x.registry}, {"id", x.id}, {"field", x.field}, {"raw", x.raw}};
}
Refusal refusal_from(const json& j) {
    Refusal x;
    x.mod = str(j, "mod"), x.source = str(j, "source"), x.stage = small_enum<Stage>(j, "stage", 2);
    const uint64_t n = num(j, "n");
    if (n > UINT32_MAX) bad("an edit number is out of range");
    x.n = static_cast<uint32_t>(n);
    x.reason = str(j, "reason"), x.entry = str(j, "entry"), x.registry = str(j, "registry"), x.id = str(j, "id"), x.field = str(j, "field");
    x.raw = flag(j, "raw");
    return x;
}
json refusals_json(const std::vector<Refusal>& rs) {
    json a = json::array();
    for (const Refusal& x : rs) a.push_back(refusal_json(x));
    return a;
}
std::vector<Refusal> refusals_from(const json& a) {
    if (!a.is_array()) bad("refusals are not a list");
    std::vector<Refusal> out;
    for (const json& x : a) out.push_back(refusal_from(x));
    return out;
}
uint32_t u32(const json& j, const char* k) {
    const uint64_t v = num(j, k);
    if (v > UINT32_MAX) bad(std::string(k) + " is out of range");
    return static_cast<uint32_t>(v);
}

// An element row's spec, as compose made it (compose.cpp field_targets, the old paths' element rows, the removal's check rows):
// the list's leaf (an element of a list of structs) or its plain element, named by the element path. Derived from the schema:
// the schema is part of the key.
std::shared_ptr<const FieldSpec> element_spec_of(const Schema& schema, const std::string& registry, const ElementRef& e, const std::string& name) {
    const RegistrySpec* rs = schema.registry(registry);
    const FieldSpec* list = rs ? rs->field(e.list) : nullptr;
    if (!list) bad("an element row names no list of the schema: " + registry + "." + e.list);
    FieldSpec spec;
    if (!e.leaf.empty()) {
        const FieldSpec* leaf = list->element_field(e.leaf);
        if (!leaf) bad("an element row names no leaf of the schema: " + registry + "." + e.list + "[]." + e.leaf);
        spec = *leaf;
    } else {
        spec = *list;
        spec.type = list->element;
        spec.element_fields.clear();
    }
    spec.name = name;
    return std::make_shared<const FieldSpec>(std::move(spec));
}

json chain_row_json(const ChainRow& c) {
    json j = {{"kind", static_cast<int>(c.kind)}, {"raw", c.raw}, {"element", element_json(c.element)}, {"mod", c.mod}, {"who", c.who},
              {"archiveField", c.archive_field}, {"standIn", c.stand_in}, {"stage", static_cast<int>(c.stage)}, {"source", c.source},
              {"n", c.n}, {"op", op_json(c.op)}, {"list", static_cast<int>(c.list)}, {"listValues", values_json(c.list_values)},
              {"exclusive", c.exclusive}, {"front", c.front}, {"after", value_json(c.after)}};
    j["elementSpec"] = c.element_spec ? json(c.element_spec->name) : json(nullptr);
    return j;
}
ChainRow chain_row_from(const json& j, const Schema& schema, const std::string& registry) {
    ChainRow c;
    c.kind = small_enum<WriterKind>(j, "kind", static_cast<int>(WriterKind::Runtime));
    c.raw = str(j, "raw"), c.element = element_from(at(j, "element")), c.mod = str(j, "mod"), c.who = str(j, "who");
    c.archive_field = flag(j, "archiveField"), c.stand_in = flag(j, "standIn"), c.stage = small_enum<Stage>(j, "stage", 2);
    c.source = str(j, "source"), c.n = u32(j, "n"), c.op = op_from(at(j, "op"));
    c.list = small_enum<ListOp>(j, "list", static_cast<int>(ListOp::Replace));
    c.list_values = values_from(at(j, "listValues"));
    c.exclusive = flag(j, "exclusive"), c.front = flag(j, "front"), c.after = value_from(at(j, "after"));
    const json& es = at(j, "elementSpec");
    if (es.is_string()) c.element_spec = element_spec_of(schema, registry, c.element, es.get<std::string>());
    else if (!es.is_null()) bad("an element spec is not a name");
    return c;
}

json outcome_json(const FieldOutcome& fo) {
    json chain = json::array();
    for (const ChainRow& c : fo.chain) chain.push_back(chain_row_json(c));
    json fin = json::array();
    for (const double d : fo.formula_inputs) fin.push_back(d);
    return {{"base", value_json(fo.base)}, {"chain", chain}, {"result", value_json(fo.result)}, {"winner", fo.winner},
            {"summary", json::array({fo.summary.last, fo.summary.prev_other, fo.summary.last_excl, fo.summary.prev_excl_other})},
            {"formulaInputs", fin}};
}
FieldOutcome outcome_from(const json& j, const Schema& schema, const std::string& registry) {
    FieldOutcome fo;
    fo.base = value_from(at(j, "base"));
    for (const json& c : arr(j, "chain")) fo.chain.push_back(chain_row_from(c, schema, registry));
    fo.result = value_from(at(j, "result"));
    fo.winner = str(j, "winner");
    const json& s = arr(j, "summary");
    if (s.size() != 4) bad("a summary is not four numbers");
    for (const json& x : s)
        if (!x.is_number_integer()) bad("a summary is not four numbers");
    fo.summary = {s[0].get<int>(), s[1].get<int>(), s[2].get<int>(), s[3].get<int>()};
    const int last = static_cast<int>(fo.chain.size());
    for (const int i : {fo.summary.last, fo.summary.prev_other, fo.summary.last_excl, fo.summary.prev_excl_other})
        if (i < -1 || i >= last) bad("a summary names no row of its chain");
    for (const json& d : arr(j, "formulaInputs")) {
        if (!d.is_number()) bad("a formula input is not a number");
        fo.formula_inputs.push_back(d.get<double>());
    }
    return fo;
}

json result_json(const Result& r) {
    json fields = json::array();
    for (const auto& [ref, fo] : r.fields) fields.push_back({{"ref", field_ref_json(ref)}, {"outcome", outcome_json(fo)}});
    json lines = json::array();
    for (const Line& l : r.lines)
        lines.push_back({{"kind", static_cast<int>(l.kind)}, {"field", field_ref_json(l.field)}, {"winner", l.winner}, {"loser", l.loser},
                         {"text", l.text}, {"certainty", static_cast<int>(l.certainty)}});
    json added = json::array(), removed = json::array();
    for (const EntryRef& e : r.added) added.push_back(entry_ref_json(e));
    for (const EntryRef& e : r.removed) removed.push_back(entry_ref_json(e));
    json defs = json::array();
    for (const auto& [ref, d] : r.definitions)
        defs.push_back({{"ref", entry_ref_json(ref)}, {"like", d.like}, {"base", d.base}, {"mod", d.mod}, {"source", d.source}, {"n", d.n},
                        {"constructorValues", value_map_json(d.constructor_values)}, {"values", value_map_json(d.values)}, {"traits", d.traits}});
    json rems = json::array();
    for (const auto& [ref, x] : r.removals)
        rems.push_back({{"ref", entry_ref_json(ref)}, {"mod", x.mod}, {"source", x.source}, {"stage", static_cast<int>(x.stage)}, {"n", x.n}, {"reason", x.reason}});
    return {{"fields", fields}, {"lines", lines}, {"refused", refusals_json(r.refused)}, {"added", added}, {"removed", removed},
            {"definitions", defs}, {"removals", rems}};
}
Result result_from(const json& j, const Schema& schema) {
    Result r;
    for (const json& f : arr(j, "fields")) {
        const FieldRef ref = field_ref_from(at(f, "ref"));
        if (!r.fields.emplace(ref, outcome_from(at(f, "outcome"), schema, ref.registry)).second) bad("a field twice: " + ref.text());
    }
    for (const json& l : arr(j, "lines")) {
        Line line;
        line.kind = small_enum<LineKind>(l, "kind", static_cast<int>(LineKind::Yielded));
        line.field = field_ref_from(at(l, "field"));
        line.winner = str(l, "winner"), line.loser = str(l, "loser"), line.text = str(l, "text");
        line.certainty = small_enum<Certainty>(l, "certainty", static_cast<int>(Certainty::BestEffort));
        r.lines.push_back(std::move(line));
    }
    r.refused = refusals_from(at(j, "refused"));
    for (const json& e : arr(j, "added")) r.added.push_back(entry_ref_from(e));
    for (const json& e : arr(j, "removed")) r.removed.push_back(entry_ref_from(e));
    for (const json& d : arr(j, "definitions")) {
        EntryDefinition def;
        def.like = str(d, "like"), def.base = str(d, "base"), def.mod = str(d, "mod"), def.source = str(d, "source"), def.n = u32(d, "n");
        def.constructor_values = value_map_from(at(d, "constructorValues"));
        def.values = value_map_from(at(d, "values"));
        for (const json& t : arr(d, "traits")) {
            if (!t.is_string()) bad("a trait is not text");
            def.traits.insert(t.get<std::string>());
        }
        if (!r.definitions.emplace(entry_ref_from(at(d, "ref")), std::move(def)).second) bad("an entry defined twice");
    }
    for (const json& x : arr(j, "removals")) {
        EntryRemoval rem;
        rem.mod = str(x, "mod"), rem.source = str(x, "source"), rem.stage = small_enum<Stage>(x, "stage", 2), rem.n = u32(x, "n");
        rem.reason = str(x, "reason");
        if (!r.removals.emplace(entry_ref_from(at(x, "ref")), std::move(rem)).second) bad("an entry removed twice");
    }
    return r;
}

json old_json(const OldWrite& w) {
    return {{"kind", static_cast<int>(w.kind)}, {"mod", w.mod}, {"who", w.who}, {"field", field_ref_json(w.field)}, {"op", op_json(w.op)},
            {"list", static_cast<int>(w.list)}, {"listValues", values_json(w.list_values)}, {"front", w.front}, {"frontWhy", w.front_why}};
}
OldWrite old_from(const json& j) {
    OldWrite w;
    w.kind = small_enum<WriterKind>(j, "kind", static_cast<int>(WriterKind::Runtime));
    w.mod = str(j, "mod"), w.who = str(j, "who"), w.field = field_ref_from(at(j, "field")), w.op = op_from(at(j, "op"));
    w.list = small_enum<ListOp>(j, "list", static_cast<int>(ListOp::Replace));
    w.list_values = values_from(at(j, "listValues"));
    w.front = flag(j, "front"), w.front_why = str(j, "frontWhy");
    return w;
}

void spec_digest(std::string* out, const FieldSpec& f) {
    json j = {f.name, static_cast<int>(f.type), static_cast<int>(f.element), opt_json(f.min), opt_json(f.max), f.max_items, f.enum_values,
              f.read_only, static_cast<int>(f.applies), f.ref, static_cast<int>(f.ops), f.fixed_length, f.length_field, f.length_offset, f.optional};
    *out += j.dump() + "\n";
    for (const FieldSpec& leaf : f.element_fields) spec_digest(out, leaf);
}

}  // namespace

std::string schema_digest(const Schema& schema) {
    std::string s = "format " + std::to_string(schema.format) + "\n";
    for (const auto& [name, reg] : schema.registries) {
        s += json({name, reg.version, reg.add, reg.remove, reg.raw, reg.edits_per_call}).dump() + "\n";
        for (const auto& [fname, f] : reg.fields) spec_digest(&s, f);
        for (const Migration& m : reg.migrations) s += json({m.from, m.to, m.ids, m.fields}).dump() + "\n";
    }
    return sha_hex(s);
}

json plan_json(const Plan& p) {
    json old = json::array();
    for (const OldWrite& w : p.old) old.push_back(old_json(w));
    json places = json::object();
    for (const auto& [k, v] : p.places) places[k] = json::array({v.first, v.second});
    return {{"old", old}, {"result", result_json(p.result)}, {"saveRefused", refusals_json(p.save_refused)}, {"places", places}};
}

bool plan_in(const json& j, const Schema& schema, Plan* out, std::string* why) {
    try {
        Plan p;
        for (const json& w : arr(j, "old")) p.old.push_back(old_from(w));
        p.result = result_from(at(j, "result"), schema);
        p.save_refused = refusals_from(at(j, "saveRefused"));
        const json& places = at(j, "places");
        if (!places.is_object()) bad("places is not an object");
        for (auto it = places.begin(); it != places.end(); ++it) {
            const json& v = it.value();
            if (!v.is_array() || v.size() != 2 || !v[0].is_string() || !v[1].is_string()) bad("a place is not [key, type]");
            p.places[it.key()] = {v[0].get<std::string>(), v[1].get<std::string>()};
        }
        *out = std::move(p);
        return true;
    } catch (const Bad& b) {
        return *why = b.why, false;
    } catch (const std::exception& e) {
        return *why = e.what(), false;
    }
}

std::string file_of(const std::string& key) { return std::string(kDir) + "/" + key.substr(0, 32) + ".json"; }

std::string entry_text(const std::string& key, const json& parts, const Plan& p) {
    const json plan = plan_json(p);
    const std::string body = plan.dump();
    return json{{"format", kFormat}, {"key", key}, {"parts", parts}, {"check", sha_hex(body)}, {"plan", plan}}.dump();
}

bool read_entry(const std::string& text, const std::string& key, const Schema& schema, Plan* out, std::string* why) {
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) return *why = "it is not JSON (cut short or damaged)", false;
    if (j.value("format", std::string()) != kFormat) return *why = "another format", false;
    if (j.value("key", std::string()) != key) return *why = "it is another start's plan", false;
    if (!j.contains("plan") || !j.contains("check") || !j["check"].is_string()) return *why = "it has no plan", false;
    if (sha_hex(j["plan"].dump()) != j["check"].get<std::string>()) return *why = "its plan does not match its digest (changed after Kiln wrote it)", false;
    return plan_in(j["plan"], schema, out, why);
}

std::vector<Kept> read_index(const std::string& text) {
    std::vector<Kept> out;
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", std::string()) != kFormat || !j.contains("kept") || !j["kept"].is_array()) return out;
    for (const json& k : j["kept"]) {
        if (!k.is_object() || !k.contains("key") || !k["key"].is_string() || k["key"].get<std::string>().size() != 64 || !k.contains("bytes") ||
            !k["bytes"].is_number_unsigned())
            continue;
        out.push_back({k["key"].get<std::string>(), k.value("parts", json::object()), k["bytes"].get<size_t>()});
    }
    return out;
}

std::string index_text(const std::vector<Kept>& kept) {
    json a = json::array();
    for (const Kept& k : kept) a.push_back({{"key", k.key}, {"parts", k.parts}, {"bytes", k.bytes}});
    return json{{"format", kFormat}, {"kept", a}}.dump(1);
}

void keep(std::vector<Kept> kept, const Kept& fresh, std::vector<Kept>* out, std::vector<std::string>* gone) {
    out->clear();
    gone->clear();
    size_t bytes = 0;
    auto take = [&](const Kept& k) {
        if (out->size() < kKeep && k.bytes <= kMaxBytes / 2 && bytes + k.bytes <= kMaxBytes) {
            out->push_back(k);
            bytes += k.bytes;
        } else {
            gone->push_back(k.key);
        }
    };
    take(fresh);
    for (const Kept& k : kept)
        if (k.key != fresh.key) take(k);
}

std::string what_differs(const json& now, const std::vector<Kept>& kept) {
    if (kept.empty() || !kept.front().parts.is_object() || !now.is_object()) return "";
    static const std::pair<const char*, const char*> kWords[] = {
        {"inputs", "the mods' registry edits (data sections, batches before the stage) or their order"},
        {"old", "the older paths' boot documents"},
        {"base", "the game data the stage read"},
        {"archive", "the archive writer's packages named on the game data"},
        {"regmap", "the regmap"},
        {"exe", "the game build"},
        {"build", "Kiln's build"},
        {"kiln", "Kiln's version"},
        {"schema", "the registries' schema"},
        {"fronts", "the front-end candidates"},
    };
    const json& was = kept.front().parts;
    std::string out;
    for (const auto& [k, words] : kWords)
        if (now.value(k, json()) != was.value(k, json())) out += (out.empty() ? "" : ", ") + std::string(words);
    for (auto it = now.begin(); it != now.end(); ++it) {  // any other part (a later format's)
        bool named = false;
        for (const auto& [k, words] : kWords) named = named || it.key() == k;
        if (!named && it.value() != was.value(it.key(), json())) out += (out.empty() ? "" : ", ") + it.key();
    }
    return out.empty() ? "the same parts as the newest kept plan, which is no longer there" : out;
}

}  // namespace kc::registry::plan_cache
