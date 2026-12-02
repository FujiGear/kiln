// SPDX-License-Identifier: MIT
// kiln.content registry stage: the lab's registry proof producer, its native half (proof.h).
#include "proof.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../../../core/src/services/boot_gamedata.h"
#include "boot_hooks.h"
#include "live_conv.h"
#include "limits.h"

namespace kc::registry::proof {

namespace {

std::string sha_of(const std::string& s) { return kiln::boot_gd::hex_of(kiln::boot_gd::sha256(s)); }
std::string sha_of(const std::vector<uint8_t>& b) { return sha_of(std::string(b.begin(), b.end())); }

bool mapped(const map::Row& r) { return r.state != map::RowState::Unmapped && !r.paths.empty(); }

// A raw member value as the record's contract has it (regmap/README.md "Raw values"): a time member's nanoseconds (the
// reflection reads a keen::Time as seconds), everything else as read.
json raw_of(const map::Row& row, json m) {
    if (row.conv == "time" && m.is_number()) return static_cast<int64_t>(std::llround(m.get<double>() * 1e9));
    return m;
}

// "inputs[].count" -> ("inputs", "count"); a field of the entry -> ("", "")
std::pair<std::string, std::string> element_of(const std::string& field) {
    const size_t at = field.find("[].");
    if (at == std::string::npos) return {};
    return {field.substr(0, at), field.substr(at + 3)};
}

// The read-only rows (back-end none) of a registry without a boot row, from the base: read through the schema (a list field's
// first element) from the first of up to 64 entries that reads a value, raw by the base's members (a structured value is not
// one member: the SHA-256 of the entry's resource, as the live suite gives it). An entry whose raw view cannot be read is passed
// over; no entry that reads: no sample (kilnctl: unproven, never an error).
// refs_only (G11): only the read-only references, of a registry whose other rows the boot generation samples
void read_only(model::Model& m, model::Source& src, const Env& e, const map::RegistryMap& reg, const RegistrySpec& rs, json* samples,
               bool refs_only = false) {
    std::string why;
    const std::vector<model::Entry>* es = m.entries(reg.registry, &why);
    if (!es) return;
    for (const auto& [f, row] : reg.rows) {
        if (!mapped(row) || row.backend != map::Backend::None || !rs.field(f)) continue;
        if (refs_only && row.conv != "ref" && row.conv != "refList" && row.conv != "knowledgeKind") continue;
        if (!not_applicable(reg, rs, f, e.side).empty()) continue;  // run() names it in notApplicable
        const auto [list, leaf] = element_of(f);
        const std::string field = list.empty() ? f : list;
        const auto wit = reg.rows.find(field);
        if (wit == reg.rows.end() || wit->second.paths.empty()) continue;
        static const char* const kCompared[] = {"int", "float", "bool", "time", "enum", "flags", "optionalEnum", "flag", "hasComponent"};
        const bool compared = std::find(std::begin(kCompared), std::end(kCompared), row.conv) != std::end(kCompared);
        const bool prefer_true = rs.field(f)->type == FieldType::Bool;
        bool sampled = false;
        for (int pass = 0; pass < (prefer_true ? 2 : 1) && !sampled; ++pass) {
            for (size_t i = 0; i < es->size() && i < 64; ++i) {
                std::optional<Value> v = m.value(reg.registry, i, field, &why);
                if (v && !list.empty()) {
                    const Value* l = v->kind == Value::List && !v->list.empty() ? v->list[0].leaf(leaf) : nullptr;
                    v = l ? std::optional<Value>(*l) : std::nullopt;
                }
                if (!v) continue;
                json read = v->to_json();
                if (read.is_null() || (read.is_array() && read.empty())) continue;
                if (prefer_true && read.is_boolean() && read.get<bool>() != (pass == 0)) continue;
                const model::Entry& en = (*es)[i];
                std::vector<uint8_t> bytes;
                const std::string sha = e.bytes && e.bytes(en.place.key, &bytes, &why) ? sha_of(bytes) : std::string();
                json raw = json::array();
                bool all = true;
                for (const std::string& p : row.paths) {
                    json mv;
                    std::string w;
                    if (!compared) {
                        all = all && !sha.empty();
                        raw.push_back("resource:" + sha);
                    }
                    else if (row.conv == "hasComponent") raw.push_back(src.member(en.place, p, &mv, &w));  // whether it holds the component
                    else if (src.member(en.place, list.empty() ? p : wit->second.paths[0] + "[0]." + p, &mv, &w) && !mv.is_null()) raw.push_back(raw_of(row, mv));
                    else all = false;
                }
                if (!all) continue;
                json s = {{"field", reg.registry + "." + f}, {"entry", en.id}, {"element", list.empty() ? json(nullptr) : json(0)}, {"read", read},
                          {"rawBefore", raw}};
                if (!sha.empty()) s["bytesBefore"] = sha;
                samples->push_back(std::move(s));
                sampled = true;
                break;
            }
        }
    }
}

json roundtrip_doc(const Env& e, const std::string& generation, const std::string& digest, json samples, json not_here) {
    json doc = {{"format", 1}, {"kind", "registry-roundtrip"}, {"side", e.side}, {"exeSha256", e.exe_sha256}, {"generation", generation},
                {"regmapDigest", digest}, {"samples", std::move(samples)}};
    if (!not_here.empty()) doc["notApplicable"] = std::move(not_here);
    return doc;
}

}  // namespace

bool requested(const Env& e) {
    if (e.exists) return e.exists(kRequest);
    return e.read_data && e.read_data(kRequest).has_value();
}

std::string regmap_digest(std::vector<std::pair<std::string, std::string>> files) {
    std::sort(files.begin(), files.end());
    std::string text;
    for (const auto& [name, bytes] : files) text += name + "\n" + sha_of(bytes) + "\n";
    return sha_of(text);
}

std::optional<Value> probe_for(const FieldSpec& spec, const Value& v) {
    auto moved = [&](double x, bool whole) -> std::optional<Value> {
        const double up = whole ? x + 1 : (x == 0 ? 1.0 : x * 1.25), down = whole ? x - 1 : x * 0.75;
        auto fits = [&](double y) { return std::isfinite(y) && (!whole || (y >= -0x1p63 && y < 0x1p63 && std::trunc(y) == y)) && y != x && (!spec.min || y >= *spec.min) && (!spec.max || y <= *spec.max); };
        const double y = fits(up) ? up : fits(down) ? down : NAN;
        if (std::isnan(y)) return std::nullopt;
        return whole ? Value::integer(static_cast<int64_t>(y)) : Value::number(y);
    };
    switch (spec.type) {
        case FieldType::Int: return v.numeric() ? moved(v.as_double(), true) : std::nullopt;
        case FieldType::Float: return v.numeric() ? moved(v.as_double(), false) : std::nullopt;
        case FieldType::Bool: return v.kind == Value::Bool ? std::optional<Value>(Value::boolean(!v.b)) : std::nullopt;
        case FieldType::Enum:
            for (const std::string& n : spec.enum_values)
                if (n != v.t) return Value::text(n);
            return std::nullopt;
        case FieldType::List: {
            if (v.kind != Value::List || v.list.empty()) return std::nullopt;
            Value out = v;
            Value& first = out.list[0];
            if (spec.element == FieldType::Struct) {
                for (size_t k = 0; k < first.keys.size(); ++k) {
                    const FieldSpec* leaf = spec.element_field(first.keys[k]);
                    if (!leaf || !first.list[k].numeric()) continue;
                    if (auto p = probe_for(*leaf, first.list[k])) {
                        first.list[k] = *p;
                        return out;
                    }
                }
                return std::nullopt;
            }
            FieldSpec el = spec;  // a list's min/max are its numbers'
            el.type = spec.element;
            auto p = probe_for(el, first);
            if (!p) return std::nullopt;
            first = *p;
            return out;
        }
        default: return std::nullopt;
    }
}

std::string not_applicable(const map::RegistryMap& reg, const RegistrySpec& rs, const std::string& field, const std::string& side) {
    const map::EntrySource& s = reg.entries;
    const bool source = side_available(s.side, side) &&
                        (s.kind != map::EntryKind::Arrays ||
                         std::any_of(s.sources.begin(), s.sources.end(), [&](const map::EntrySource& one) { return side_available(one.side, side); }));
    // the model's words for the same skip (model.cpp Model::entries, Model::value)
    if (!source) return side == "server" ? "client-only: not on this side" : "server-only: not on this side";
    const auto [list, leaf] = element_of(field);
    for (const std::string& f : {field, list}) {
        const FieldSpec* spec = f.empty() ? nullptr : rs.field(f);
        if (spec && !side_available(spec->side, side)) return spec->side + "-only: not on this side";
    }
    return {};
}

bool disagreement(const std::string& why) {
    return why.find("is not a scalar member") != std::string::npos || why.find("no such member") != std::string::npos ||
           why.find("has no member") != std::string::npos;
}

// A balance family is virtual: its read classifies flags via the knowledge query DB and its writes are on the
// knowledge resource. Probe all matching members (and ensure non-members did not change), on scratch bytes only.
json reward_family_sample(model::Model& m, const Env& e, const map::RegMap& rm, const RegistrySpec& rs,
                          const std::string& field, const map::Row& family, std::string* why) {
    const auto km = rm.registries.find("knowledge");
    const auto* spec = rs.field(field);
    const auto* rewards = m.entries("knowledge", why);
    if (km == rm.registries.end() || !spec || !rewards || rewards->empty() || !e.bytes) return nullptr;
    const auto amount = km->second.rows.find("skillPoints");
    if (amount == km->second.rows.end() || amount->second.paths.size() != 1) return nullptr;
    const auto& first = rewards->front().place;
    std::vector<uint8_t> before;
    if (!e.bytes(first.key, &before, why)) return nullptr;
    const auto base = m.value("balance", 0, field, why);
    if (!base) return nullptr;
    const auto probe = probe_for(*spec, *base);
    if (!probe) return nullptr;
    stage::BootResource rb;
    rb.key = first.key; rb.type = first.type; rb.side = e.side;
    const FieldRef control{"balance", "game:balance", field};
    ChainRow row;
    row.kind = WriterKind::Registry;
    row.op.set = true; row.op.value = *probe;
    struct Member { std::string path; json original; bool wanted; };
    std::vector<Member> trace;
    for (size_t i = 0; i < rewards->size(); ++i) {
        const auto& en = (*rewards)[i];
        if (en.place.element < 0 || static_cast<size_t>(en.place.element) != i || std::memcmp(&en.place.key, &first.key, sizeof first.key)) return nullptr;
        const auto kind = m.value("knowledge", i, "kind", why);
        if (!kind || kind->kind != Value::Text) return nullptr;
        const std::string path = km->second.entries.array + "[" + std::to_string(i) + "]." + amount->second.paths.front();
        json raw;
        if (!model::bytes_member(before.data(), before.size(), first.type, path, &raw, why)) return nullptr;
        const bool want = kind->t == family.config;
        trace.push_back({path, std::move(raw), want});
        rb.reward_roster.push_back(en.num);
        if (want) rb.fields.push_back({control, &km->second, &amount->second, *spec, {row}, en.place.element, true,
                                      {"knowledge", en.id, "skillPoints"}, en.num});
    }
    const auto representative = std::find_if(trace.begin(), trace.end(), [](const auto& x) { return x.wanted; });
    if (representative == trace.end() || representative->original != base->to_json()) return nullptr;
    const std::string hashes = sha_of(before);
    json sample = {{"field", control.registry + "." + control.field}, {"entry", control.id}, {"element", nullptr},
                   {"read", base->to_json()}, {"rawBefore", json::array({representative->original})}, {"probe", probe->to_json()},
                   {"bytesBefore", hashes}, {"virtualCoverage", {{"classification", "knowledge query action name/flag ID"},
                    {"resource", first.type}, {"rewardMembers", rb.fields.size()}, {"untouchedMembers", trace.size() - rb.fields.size()}}}};
    auto copy = before;
    std::vector<stage::BootOutcome> outcomes;
    std::vector<std::string> notes;
    boothook::write(rb.key, rb.type, &copy, rb, &outcomes, &notes);
    if (outcomes.size() != rb.fields.size() + 1 || !std::all_of(outcomes.begin(), outcomes.end(), [](const auto& o) { return o.ok; })) {
        sample["error"] = "the virtual family write did not reach every member";
        return sample;
    }
    for (const auto& member : trace) {
        json raw;
        if (!model::bytes_member(copy.data(), copy.size(), first.type, member.path, &raw, why) ||
            raw != (member.wanted ? probe->to_json() : member.original)) {
            sample["error"] = "the virtual family probe changed the wrong amount at " + member.path;
            return sample;
        }
        if (&member == &*representative) sample["rawAfter"] = json::array({raw});
    }
    sample["readBack"] = outcomes.front().written.to_json();
    // Boot reverts by removing the edit and composing a new unmodified copy, as boot_sample does.
    copy = before;
    for (auto& f : rb.fields) f.rows.clear();
    outcomes.clear();
    sample["reverted"] = boothook::write(rb.key, rb.type, &copy, rb, &outcomes, &notes) == 0 && copy == before;
    sample["bytesAfter"] = sha_of(copy);
    return sample;
}

json boot_sample(const map::RegistryMap& reg, const RegistrySpec& rs, const std::string& field, const std::string& id, const KilnAssetKey& key,
                 const std::string& type, const std::vector<uint8_t>& base, int32_t entry_element, const std::string& side) {
    json s = {{"field", reg.registry + "." + field}, {"entry", id}, {"element", nullptr}};
    // client-only step 3: the stage's rule (side_available): a field of the other process is not applicable here, never a sample
    if (std::string why = not_applicable(reg, rs, field, side); !why.empty()) {
        s["notApplicable"] = why;
        return s;
    }
    // G4: an array entry (entries kind array) is one element of its resource's list: its paths are the element's
    const std::string at = entry_element >= 0 ? reg.entries.array + "[" + std::to_string(entry_element) + "]." : std::string();
    auto missing = [&](const std::string&) -> json { return nullptr; };
    const auto rit = reg.rows.find(field);
    if (rit == reg.rows.end() || !mapped(rit->second)) return missing("the field has no mapped row");
    const map::Row& row = rit->second;
    const auto [list, leaf] = element_of(field);
    const std::string written = list.empty() ? field : list;  // the field the boot back-end writes (a list for its elements)
    const auto wit = reg.rows.find(written);
    const FieldSpec* wspec = rs.field(written);
    const FieldSpec* spec = rs.field(field);
    if (wit == reg.rows.end() || wit->second.paths.empty() || !wspec || !spec) return missing("the schema or the regmap has no " + written);
    const map::Row& wrow = wit->second;
    if (!list.empty()) s["element"] = 0;
    auto whole = [&](const std::vector<uint8_t>& b, std::string* why) {
        model::MemberFn get = [&](const std::string& path, json* out, std::string* w) { return model::bytes_member(b.data(), b.size(), type, at + path, out, w); };
        return model::decode(reg, wrow, *wspec, get, {}, {}, why);
    };
    auto value = [&](const std::optional<Value>& w, std::string* why) -> std::optional<Value> {
        if (!w || list.empty()) return w;
        if (w->kind != Value::List || w->list.empty()) return *why = "the list is empty", std::nullopt;
        const Value* l = w->list[0].leaf(leaf);
        if (!l) return *why = "its first element has no " + leaf, std::nullopt;
        return *l;
    };
    auto raw = [&](const std::vector<uint8_t>& b) {
        json a = json::array();
        for (const std::string& p : row.paths) {
            const std::string path = at + (list.empty() ? p : wrow.paths.at(0) + "[0]." + p);
            json m;
            std::string w;
            const bool there = model::bytes_member(b.data(), b.size(), type, path, &m, &w);
            if (row.conv == "hasComponent") a.push_back(there);  // dev.32 R3c: whether the template holds the component
            else a.push_back(there ? raw_of(row, std::move(m)) : json(nullptr));
        }
        return a;
    };
    std::string why;
    const std::optional<Value> wbefore = whole(base, &why);
    const std::optional<Value> before = value(wbefore, &why);
    if (!before) return missing("read through the schema: " + why);
    s["read"] = before->to_json();
    s["rawBefore"] = raw(base);
    s["bytesBefore"] = sha_of(base);
    if (row.backend != map::Backend::Boot || spec->read_only) return s;  // a read-only field: read, never written
    // the probe, as the whole written field (a list keeps its other elements)
    std::optional<Value> probe = probe_for(*spec, *before);
    if (!probe) return missing("no probe value for this kind of field");
    Value wprobe = *probe;
    if (!list.empty()) {
        wprobe = *wbefore;
        Value& first = wprobe.list[0];
        for (size_t k = 0; k < first.keys.size(); ++k)
            if (first.keys[k] == leaf) first.list[k] = *probe;
    }
    s["probe"] = probe->to_json();
    ChainRow set;
    set.kind = WriterKind::Registry;
    set.mod = set.who = "registry-proof";
    set.source = "lab proof";
    set.op.set = true;
    set.op.value = wprobe;
    stage::BootResource rb;
    rb.key = key, rb.type = type;
    rb.fields.push_back({FieldRef{reg.registry, id, written}, &reg, &wrow, *wspec, {set}, entry_element});
    std::vector<uint8_t> copy = base;
    std::vector<stage::BootOutcome> out;
    std::vector<std::string> notes;
    boothook::write(key, type, &copy, rb, &out, &notes);
    if (out.size() != 1 || !out[0].ok) {
        if (copy == base && out.size() == 1 && disagreement(out[0].why)) {
            s["error"] = "the boot back-end refused the probe: " + out[0].why;  // the mapping disagrees with the build
            return s;
        }
        if (copy == base) return missing("the boot back-end refused this entry's probe");
        s["error"] = "the boot back-end changed bytes but did not finish the probe";
        return s;
    }
    const std::optional<Value> after = value(whole(copy, &why), &why);
    s["readBack"] = after ? after->to_json() : json(nullptr);
    s["rawAfter"] = raw(copy);
    // A fresh generation composed without the probe: a no-op on untouched base bytes, NOT a live revert.
    // This only demonstrates that composing no rows preserves the base; the successful write/read above is the proof.
    std::vector<uint8_t> again = base;
    rb.fields[0].rows.clear();
    out.clear();
    boothook::write(key, type, &again, rb, &out, &notes);
    s["reverted"] = out.size() == 1 && out[0].ok;
    s["bytesAfter"] = sha_of(again);
    return s;
}

// ---- the offline client proof ----
bool client_local(const FieldSpec& f) { return f.side == "client" && f.joined_client == "localOnly"; }

namespace {
// A boot row, or a live row whose conversion is lifted out of its binder (live_conv.h): the rows the offline proof can prove.
bool offline_route(const map::Row& row, const std::string& field) {
    if (row.backend == map::Backend::Boot) return true;
    return row.backend == map::Backend::Live && liveconv::offline(row.conv) && field.find("[]") == std::string::npos;
}

// The byte spans copy differs from base in ([offset, length]; a longer copy: the bytes added behind the base's).
json diff_spans(const std::vector<uint8_t>& base, const std::vector<uint8_t>& copy) {
    json touched = json::array();
    const size_t end = std::max(copy.size(), base.size());
    const auto differs = [&](size_t k) { return k >= base.size() || k >= copy.size() || copy[k] != base[k]; };
    for (size_t i = 0; i < end;) {
        if (!differs(i)) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < end && differs(j)) ++j;
        touched.push_back(json::array({i, j - i}));
        i = j;
    }
    return touched;
}

// F1 (client-only step 3): a client-local live row through its conversion lifted out of the live binder (live_conv.h): at the
// member the binder writes, its offset and size from the client's reflected layout, read through the schema (the model, as the
// registry reads the game's value) and by the binder's own reader, the probe's bytes put over the base by the binder's conversion
// (the base's bytes below, the game's original the base's too), read back by the binder's reader and the model, then the value
// read first put back by the same conversion over the written bytes (the game's original: the base's). An entry where the probe
// changes no byte gives no evidence (null: the next entry). Not covered here: the stage's mapping gate, the store's layering and
// compare-before-write, and the game's runtime registry that names the entry (regmap/README.md).
json live_sample(const map::RegistryMap& reg, const map::Row& row, const FieldSpec& spec, const std::string& type, const std::vector<uint8_t>& base,
                 const std::string& at, json s) {
    s["backend"] = "live";
    if (row.conv != "unlock") return nullptr;  // offline_route names the lifted conversions only
    if (row.paths.size() != 1 || row.paths[0] != liveconv::kUnlockMember) {
        s["error"] = std::string("the row's path is not the member the live binder writes (") + liveconv::kUnlockMember + ")";
        return s;
    }
    size_t off = 0, n = 0;
    std::string why;
    if (!model::bytes_span(base.data(), base.size(), type, at + liveconv::kUnlockMember, &off, &n, &why)) {
        s["error"] = "the field's members cannot be located in the resource: " + why;
        return s;
    }
    if (n == 0 || n > liveconv::kMaxBytes) {
        s["error"] = "the member is no slot the live back-end writes (" + std::to_string(n) + " bytes)";
        return s;
    }
    auto read = [&](const std::vector<uint8_t>& b, std::string* w) {
        model::MemberFn get = [&](const std::string& path, json* out, std::string* e) { return model::bytes_member(b.data(), b.size(), type, at + path, out, e); };
        return model::decode(reg, row, spec, get, {}, {}, w, "client");
    };
    auto raw = [&](const std::vector<uint8_t>& b) {
        json m;
        std::string w;
        return json::array({model::bytes_member(b.data(), b.size(), type, at + row.paths[0], &m, &w) ? raw_of(row, std::move(m)) : json(nullptr)});
    };
    const std::optional<Value> before = read(base, &why);
    if (!before) return nullptr;
    if (liveconv::unlock_value(base.data() + off, n) != *before) {
        s["error"] = "the live binder reads " + liveconv::unlock_value(base.data() + off, n).text_of() + " where the model reads " + before->text_of();
        return s;
    }
    const std::optional<Value> probe = probe_for(spec, *before);
    if (!probe) return nullptr;
    std::vector<uint8_t> copy = base;
    uint8_t out[liveconv::kMaxBytes] = {};
    if (!liveconv::unlock_bytes(*probe, base.data() + off, base.data() + off, n, out, &why)) {
        s["error"] = "the live conversion refused the probe: " + why;
        return s;
    }
    std::memcpy(copy.data() + off, out, n);
    const json touched = diff_spans(base, copy);
    if (touched.empty()) return nullptr;  // this entry holds the probe's bytes already: no evidence here
    s["read"] = before->to_json();
    s["rawBefore"] = raw(base);
    s["bytesBefore"] = sha_of(base);
    s["allowed"] = json::array({json::array({off, n})});
    s["probe"] = probe->to_json();
    s["readBack"] = liveconv::unlock_value(copy.data() + off, n).to_json();  // the binder's own reader (its live field)
    const std::optional<Value> model_after = read(copy, &why);
    if (!model_after || *model_after != *probe)
        s["error"] = "after the live write the model reads " + (model_after ? model_after->text_of() : std::string("nothing")) + ", not the probe";
    s["rawAfter"] = raw(copy);
    s["touched"] = touched;
    std::vector<uint8_t> again = copy;
    const bool back = liveconv::unlock_bytes(*before, copy.data() + off, base.data() + off, n, out, &why);
    if (back) std::memcpy(again.data() + off, out, n);
    s["reverted"] = back && again == base;
    s["bytesAfter"] = sha_of(again);
    return s;
}
}  // namespace

std::vector<std::string> client_offline_rows(const map::RegMap& rm, const Schema& schema) {
    std::vector<std::string> out;
    for (const auto& [name, reg] : rm.registries) {
        const RegistrySpec* rs = schema.registry(name);
        const map::EntryKind k = reg.entries.kind;
        if (!rs || (k != map::EntryKind::Single && k != map::EntryKind::Resource && k != map::EntryKind::Array)) continue;
        for (const auto& [f, row] : reg.rows) {
            const FieldSpec* spec = rs->field(f);
            const auto [list, leaf] = element_of(f);
            const FieldSpec* parent = list.empty() ? nullptr : rs->field(list);
            if (!mapped(row) || !offline_route(row, f) || !spec || spec->read_only || !client_local(*spec) || (parent && !client_local(*parent)) ||
                !not_applicable(reg, *rs, f, "client").empty())
                continue;
            out.push_back(name + "." + f);
        }
    }
    return out;
}

json client_offline_sample(const map::RegistryMap& reg, const RegistrySpec& rs, const std::string& field, const std::string& id, const KilnAssetKey& key,
                        const std::string& type, const std::vector<uint8_t>& base, int32_t entry_element) {
    json s = {{"field", reg.registry + "." + field}, {"entry", id}, {"element", nullptr}, {"provenance", kClientOffline}};
    const std::string at = entry_element >= 0 ? reg.entries.array + "[" + std::to_string(entry_element) + "]." : std::string();
    const auto rit = reg.rows.find(field);
    const auto [list, leaf] = element_of(field);
    const std::string written = list.empty() ? field : list;
    const auto wit = reg.rows.find(written);
    const FieldSpec* spec = rs.field(field);
    const FieldSpec* wspec = rs.field(written);
    // only a client-local boot row, or live row with a lifted conversion, of the client (a shared row is the server lab's, mirrored;
    // never proven here)
    if (rit == reg.rows.end() || !mapped(rit->second) || !offline_route(rit->second, field) || wit == reg.rows.end() || wit->second.paths.empty() ||
        !spec || !wspec || spec->read_only || !client_local(*spec) || !client_local(*wspec) || !not_applicable(reg, rs, field, "client").empty())
        return nullptr;
    if (rit->second.backend == map::Backend::Live) return live_sample(reg, rit->second, *spec, type, base, at, s);
    s["backend"] = "boot";
    const map::Row& row = rit->second;
    const map::Row& wrow = wit->second;
    if (!list.empty()) s["element"] = 0;
    auto whole = [&](const std::vector<uint8_t>& b, std::string* why) {
        model::MemberFn get = [&](const std::string& path, json* out, std::string* w) { return model::bytes_member(b.data(), b.size(), type, at + path, out, w); };
        return model::decode(reg, wrow, *wspec, get, {}, {}, why, "client");
    };
    auto value = [&](const std::optional<Value>& w, std::string* why) -> std::optional<Value> {
        if (!w || list.empty()) return w;
        if (w->kind != Value::List || w->list.empty()) return *why = "the list is empty", std::nullopt;
        const Value* l = w->list[0].leaf(leaf);
        if (!l) return *why = "its first element has no " + leaf, std::nullopt;
        return *l;
    };
    auto raw = [&](const std::vector<uint8_t>& b) {
        json a = json::array();
        for (const std::string& p : row.paths) {
            json m;
            std::string w;
            const bool there = model::bytes_member(b.data(), b.size(), type, at + (list.empty() ? p : wrow.paths.at(0) + "[0]." + p), &m, &w);
            a.push_back(there ? raw_of(row, std::move(m)) : json(nullptr));
        }
        return a;
    };
    std::string why;
    const std::optional<Value> wbefore = whole(base, &why);
    const std::optional<Value> before = value(wbefore, &why);
    if (!before) return nullptr;
    // the bytes the field may change: its members (a list: its element 0; a list's leaf: its members in element 0)
    json allowed = json::array();
    std::vector<std::string> places;
    if (!list.empty())
        for (const std::string& p : row.paths) places.push_back(at + wrow.paths[0] + "[0]." + p);
    else if (row.conv == "list")
        places.push_back(at + row.paths[0] + "[0]");
    else
        for (const std::string& p : row.paths) places.push_back(at + p);
    for (const std::string& p : places) {
        size_t off = 0, n = 0;
        std::string w;
        if (!model::bytes_span(base.data(), base.size(), type, p, &off, &n, &w)) {
            s["error"] = "the field's members cannot be located in the resource: " + w;
            return s;
        }
        allowed.push_back(json::array({off, n}));
    }
    s["read"] = before->to_json();
    s["rawBefore"] = raw(base);
    s["bytesBefore"] = sha_of(base);
    s["allowed"] = allowed;
    std::optional<Value> probe = probe_for(*spec, *before);
    if (!probe) return nullptr;
    auto as_written = [&](const Value& v) {
        if (list.empty()) return v;
        Value w = *wbefore;
        Value& first = w.list[0];
        for (size_t k = 0; k < first.keys.size(); ++k)
            if (first.keys[k] == leaf) first.list[k] = v;
        return w;
    };
    s["probe"] = probe->to_json();
    auto write = [&](std::vector<uint8_t>* copy, const Value& v, std::vector<stage::BootOutcome>* out) {
        ChainRow set;
        set.kind = WriterKind::Registry;
        set.mod = set.who = "registry-client-offline-proof";
        set.source = "client offline proof";
        set.op.set = true;
        set.op.value = v;
        stage::BootResource rb;
        rb.key = key, rb.type = type, rb.side = "client";
        rb.fields.push_back({FieldRef{reg.registry, id, written}, &reg, &wrow, *wspec, {set}, entry_element});
        std::vector<std::string> notes;
        out->clear();
        boothook::write(key, type, copy, rb, out, &notes);
        return out->size() == 1 && out->front().ok;
    };
    std::vector<uint8_t> copy = base;
    std::vector<stage::BootOutcome> out;
    if (!write(&copy, as_written(*probe), &out)) {
        if (copy == base && out.size() == 1 && disagreement(out[0].why)) {
            s["error"] = "the boot back-end refused the probe: " + out[0].why;
            return s;
        }
        if (copy == base) return nullptr;
        s["error"] = "the boot back-end changed bytes but did not finish the probe";
        return s;
    }
    const std::optional<Value> after = value(whole(copy, &why), &why);
    s["readBack"] = after ? after->to_json() : json(nullptr);
    s["rawAfter"] = raw(copy);
    // the bytes the probe changed (a longer copy: the bytes it added behind the base's)
    s["touched"] = diff_spans(base, copy);
    if (s["touched"].empty()) return nullptr;  // a representational no-op is no evidence: try the next entry
    // a real revert: the value read first, written back by the same writer
    std::vector<uint8_t> again = copy;
    const bool back = write(&again, *wbefore, &out);
    s["reverted"] = back && again == base;
    s["bytesAfter"] = sha_of(again);
    return s;
}

json client_offline(const ClientOfflineEnv& e) {
    json doc = {{"format", 1}, {"kind", "registry-client-offline"}, {"side", "client"}};
    for (const auto& [k, v] : e.identity.items()) doc[k] = v;
    json samples = json::array(), unsampled = json::object();
    auto log = [&](int level, const std::string& line) {
        if (e.log) e.log(level, "registry client offline proof: " + line);
    };
    if (!e.model || !e.regmap || !e.schema || !e.bytes) {
        doc["samples"] = samples, doc["unsampled"] = unsampled;
        return doc;
    }
    for (const std::string& q : client_offline_rows(*e.regmap, *e.schema)) {
        const size_t dot = q.find('.');
        const std::string name = q.substr(0, dot), f = q.substr(dot + 1);
        const map::RegistryMap& reg = e.regmap->registries.at(name);
        const RegistrySpec& rs = *e.schema->registry(name);
        std::string why;
        const std::vector<model::Entry>* es = e.model->entries(name, &why);
        json sample;
        if (!es || es->empty()) why = "no entry to sample (" + why + ")";
        else if (reg.entries.kind == map::EntryKind::Array && reg.entries.array.empty()) why = "the registry's array member is not named";
        else
            for (size_t i = 0; i < es->size() && i < 64 && sample.is_null(); ++i) {
                const model::Entry& en = (*es)[i];
                std::vector<uint8_t> bytes;
                std::string w;
                if (!e.bytes(en.place.key, &bytes, &w)) {
                    why = "the entry's resource cannot be read (" + w + ")";
                    continue;
                }
                sample = client_offline_sample(reg, rs, f, en.id, en.place.key, en.place.type, bytes, reg.entries.kind == map::EntryKind::Array ? en.place.element : -1);
                if (sample.is_null()) why = "no readable value or representable probe for any entry";
            }
        if (sample.is_null()) {
            unsampled[q] = why;
            log(1, q + ": not proven (" + why + ")");
        } else {
            samples.push_back(std::move(sample));
        }
    }
    doc["samples"] = std::move(samples);
    doc["unsampled"] = std::move(unsampled);
    return doc;
}

// A hooks registry's row (limits.h, entries kind hooks, back-end hook): its value is in no resource, so the sample is the game's
// own code: `read` the game's value (from its code), `probe` the value the producer gives Kiln's hook for a moment (no registry
// layer), `readBack` and `rawAfter` what the game's function answers then (called: the gift getter as it is, the altar limit over
// a scratch table whose levels hold 255, so the cap decides), `rawBefore` and the revert the same before and after the probe; the
// "bytes" are the answer's digest. A hook value this build does not have gives no sample (unproven, never an error).
json hook_sample(const map::RegistryMap& reg, const RegistrySpec& rs, const std::string& field, const std::string& id, std::string* why) {
    const auto rit = reg.rows.find(field);
    const FieldSpec* spec = rs.field(field);
    if (rit == reg.rows.end() || !mapped(rit->second) || !spec) return *why = "the field has no mapped row", nullptr;
    const std::string name = rit->second.paths[0];
    json base;
    if (!limits::base_value(name, &base, why)) return nullptr;
    const Value before = spec->type == FieldType::Int ? Value::integer(base.get<int64_t>()) : Value::number(base.get<double>());
    auto answer = [&]() -> std::optional<double> { return limits::game_answer(name, 255, why); };
    auto as_value = [&](double v) { return spec->type == FieldType::Int ? Value::integer(static_cast<int64_t>(std::llround(v))).to_json() : json(v); };
    const auto rb = answer();
    if (!rb) return nullptr;
    json s = {{"field", reg.registry + "." + field}, {"entry", id}, {"element", nullptr}, {"read", before.to_json()}, {"rawBefore", json::array({as_value(*rb)})},
              {"bytesBefore", sha_of("answer " + std::to_string(*rb))}};
    if (spec->read_only) return s;
    const std::optional<Value> probe = probe_for(*spec, before);
    if (!probe) return *why = "no probe value for this kind of field", nullptr;
    s["probe"] = probe->to_json();
    if (!limits::probe_set(name, probe->as_double(), why)) return nullptr;  // the hook could not go in: no evidence
    const auto ra = answer();
    limits::probe_clear(name);
    const auto rr = answer();
    s["readBack"] = ra ? as_value(*ra) : json(nullptr);
    s["rawAfter"] = json::array({ra ? as_value(*ra) : json(nullptr)});
    s["reverted"] = rr.has_value() && *rr == *rb;
    s["bytesAfter"] = sha_of("answer " + (rr ? std::to_string(*rr) : std::string("none")));
    return s;
}

std::vector<std::string> run(const Env& e) {
    std::vector<std::string> written;
    if (!requested(e)) return written;
    auto log = [&](int level, const std::string& line) {
        if (e.log) e.log(level, "registry proof: " + line);
    };
    map::RegMap rm;
    std::vector<std::string> errs;
    if (!e.schema || !e.regmap || !e.regmap(&rm, &errs)) {
        log(2, "the regmap cannot be read; nothing written");
        return written;
    }
    std::string why;
    std::unique_ptr<model::Source> src = e.source ? e.source(&why) : nullptr;
    if (!src) {
        log(2, "no base to read (" + why + "); nothing written");
        return written;
    }
    const std::string digest = regmap_digest(e.common_files ? e.common_files() : std::vector<std::pair<std::string, std::string>>{});
    model::Model m(*src, rm, *e.schema);
    auto put = [&](const std::string& rel, const json& doc) {
        if (e.write_data && e.write_data(rel, doc.dump())) written.push_back(rel);
        else log(2, "could not write " + rel);
    };
    // the boot generation, in memory
    json samples = json::array(), not_here = json::object(), unsampled = json::object();
    // client-only step 3: a row of the other process (its source or its field) is named, never sampled (kilnctl judges each
    // side's applicable rows); the rest of its registry is sampled as before
    auto here = [&](const map::RegistryMap& reg, const RegistrySpec& rs, const std::string& f) {
        const std::string w = not_applicable(reg, rs, f, e.side);
        if (w.empty()) return true;
        if (!not_here.contains(reg.registry + "." + f)) log(0, reg.registry + "." + f + ": not applicable here (" + w + ")");
        not_here[reg.registry + "." + f] = w;
        return false;
    };
    for (const auto& [name, reg] : rm.registries) {
        const RegistrySpec* rs = e.schema->registry(name);
        if (!rs) continue;
        for (const auto& [f, row] : reg.rows) {
            if (!mapped(row) || !here(reg, *rs, f) || row.conv != "knowledgeRewards") continue;
            std::string why;
            json s = reward_family_sample(m, e, rm, *rs, f, row, &why);
            if (s.is_null()) unsampled[name + "." + f] = "no complete knowledge family could be read for a scratch write" +
                                                         (why.empty() ? std::string() : ": " + why);
            else samples.push_back(std::move(s));
        }
        const bool boot = std::any_of(reg.rows.begin(), reg.rows.end(), [&](const auto& r) {
            return mapped(r.second) && r.second.backend == map::Backend::Boot && !not_here.contains(name + "." + r.first);
        });
        if (reg.entries.kind == map::EntryKind::Hooks) {
            const std::vector<model::Entry>* es = m.entries(name, &why);
            const std::string id = es && !es->empty() ? (*es)[0].id : "game:" + reg.entries.unnamed;
            for (const auto& [f, row] : reg.rows) {
                if (!mapped(row) || not_here.contains(name + "." + f)) continue;
                std::string w;
                json sample = hook_sample(reg, *rs, f, id, &w);
                if (sample.is_null()) log(1, name + "." + f + ": unproven (" + w + ")");
                else samples.push_back(std::move(sample));
            }
            continue;
        }
        if (!boot) {
            read_only(m, *src, e, reg, *rs, &samples);
            continue;
        }
        // G11: a read-only reference reads its entry's Kiln id from the base, where the id table resolves it; the boot copy has none
        read_only(m, *src, e, reg, *rs, &samples, true);
        auto each = [&](auto fn) {
            for (const auto& [f, row] : reg.rows)
                if (mapped(row) && !not_here.contains(name + "." + f) && row.conv != "knowledgeRewards" && row.conv != "knowledgeKind" &&
                    (row.backend == map::Backend::Boot || (row.backend == map::Backend::None && row.conv != "ref" && row.conv != "refList")))
                    fn(f);
        };
        const std::vector<model::Entry>* es = m.entries(name, &why);
        std::vector<uint8_t> base;
        std::string err;
        if (!es || es->empty()) err = "no entry to sample (" + why + ")";
        else if (reg.entries.kind == map::EntryKind::Arrays) err = "boot fields of a kind arrays registry are not sampled";  // no restart field
        else if (reg.entries.kind == map::EntryKind::Array && reg.entries.array.empty()) err = "the registry's array member is not named";
        else if (!e.bytes || !e.bytes((*es)[0].place.key, &base, &why)) err = "the entry's resource cannot be read (" + why + ")";
        if (!err.empty()) {
            log(1, name + ": unproven (" + err + ")");
            continue;
        }
        // each field on the first entry that gives a sample (dev.32 R3c, storage: a probe the entry refuses, as a well refuses
        // crafting stock, goes on to the next entry); a read-only bool prefers an entry that reads true (P13: not zero padding)
        each([&](const std::string& f) {
            const FieldSpec* spec = rs->field(f);
            const bool prefer_true = spec && spec->read_only && spec->type == FieldType::Bool;
            json sample;
            std::vector<uint8_t> bytes;
            for (int pass = 0; pass < (prefer_true ? 2 : 1) && sample.is_null(); ++pass)
                for (size_t i = 0; i < es->size() && sample.is_null(); ++i) {
                    const model::Entry& en = (*es)[i];
                    std::string w;
                    if (i == 0) bytes = base;
                    else if (!e.bytes(en.place.key, &bytes, &w)) continue;
                    json s = boot_sample(reg, *rs, f, en.id, en.place.key, en.place.type, bytes,
                                         reg.entries.kind == map::EntryKind::Array ? en.place.element : -1, e.side);
                    if (s.is_null() || (prefer_true && pass == 0 && s.value("read", json()) != true)) continue;
                    sample = std::move(s);
                }
            if (sample.is_null()) log(1, name + "." + f + ": unproven (no readable value or representable probe for any entry)");
            else samples.push_back(std::move(sample));
        });
    }
    json boot_doc = roundtrip_doc(e, "boot", digest, std::move(samples), std::move(not_here));
    if (!unsampled.empty()) boot_doc["unsampled"] = std::move(unsampled);
    put("proof/roundtrip-" + e.side + "-boot.json", boot_doc);
    // every entry of every registry through the schema, from the base
    json regs = json::object();
    for (const auto& [name, reg] : rm.registries) {
        if (!e.schema->registry(name)) continue;
        const std::vector<model::Entry>* es = m.entries(name, &why);
        if (!es) {
            log(1, name + ": its entries cannot be read (" + why + ")");
            continue;
        }
        json entries = json::object();
        for (size_t i = 0; i < es->size(); ++i) {
            json fields = json::object();
            for (const auto& [f, row] : reg.rows) {
                if (!mapped(row) || f.find("[]") != std::string::npos) continue;  // a list's elements are in its value
                std::string w;
                if (auto v = m.value(name, i, f, &w)) fields[f] = v->to_json();
            }
            entries[(*es)[i].id] = std::move(fields);
        }
        regs[name] = std::move(entries);
    }
    put("proof/values-" + e.side + ".json",
        json{{"format", 1}, {"kind", "registry-values"}, {"side", e.side}, {"exeSha256", e.exe_sha256},
             {"gameBuild", rm.has_build ? rm.build.game_build : std::string()}, {"regmapDigest", digest},
             {"base", {{"origin", src->name()}, {"writer", e.writer}}}, {"registries", std::move(regs)}});
    m.release();
    log(0, "wrote " + std::to_string(written.size()) + " file(s) under content/registry/proof (lab only)");
    return written;
}

}  // namespace kc::registry::proof
