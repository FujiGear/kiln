// SPDX-License-Identifier: MIT
// kiln.settings: the game's own ranges, what a setting can store, and the bounds Kiln widens for mods' values (bounds.h).
#include "bounds.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>

#include "nlohmann/json.hpp"
#include "services/kiln_registry.h"

namespace kset {

namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string num(double v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// "<setting>.min" / "<setting>.max": the setting's part and the bound, or false
bool split_field(const std::string& f, std::string* setting, std::string* bound) {
    const size_t dot = f.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= f.size()) return false;
    *setting = f.substr(0, dot);
    *bound = f.substr(dot + 1);
    if (*bound != "min" && *bound != "max") return false;
    for (char c : *setting)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    return true;
}

}  // namespace

std::map<std::string, RegistryBound> registry_bounds(const std::string& report) {
    std::map<std::string, RegistryBound> out;
    const nlohmann::json doc = nlohmann::json::parse(report, nullptr, false);
    if (!doc.is_object() || !doc.contains("fields") || !doc["fields"].is_array()) return out;
    for (const nlohmann::json& row : doc["fields"]) {
        if (!row.is_object() || row.value("raw", false)) continue;
        const nlohmann::json* reg = row.contains("registry") ? &row["registry"] : nullptr;
        const nlohmann::json* id = row.contains("id") ? &row["id"] : nullptr;
        const nlohmann::json* field = row.contains("field") ? &row["field"] : nullptr;
        if (!reg || !reg->is_string() || *reg != "difficulty" || !id || !id->is_string() || *id != "game:difficulty" || !field || !field->is_string())
            continue;
        std::string setting, bound;
        if (!split_field(field->get<std::string>(), &setting, &bound)) continue;
        setting = lower(setting);
        if (!row.contains("result") || !row["result"].is_number()) continue;
        const double v = row["result"].get<double>();
        if (!std::isfinite(v)) continue;
        const std::string by = row.contains("winner") && row["winner"].is_string() ? row["winner"].get<std::string>() : std::string();
        // the game's own: the last writer that is not one of kiln.settings' layers, else the base
        std::optional<double> game;
        bool layered = false;
        if (row.contains("writers") && row["writers"].is_array())
            for (const nlohmann::json& w : row["writers"]) {
                if (!w.is_object()) continue;
                const bool ours = w.contains("source") && w["source"].is_string() && w["source"].get<std::string>() == kLayerSource;
                layered = layered || ours;
                if (!ours && w.contains("value") && w["value"].is_number() && std::isfinite(w["value"].get<double>())) game = w["value"].get<double>();
            }
        if (!game && row.contains("base") && row["base"].is_object() && row["base"].contains("value") && row["base"]["value"].is_number())
            game = row["base"]["value"].get<double>();
        if (!game || !layered) game = v;  // no layer of kiln.settings decided it: the result is the game's own
        RegistryBound& b = out[setting];
        (bound == "min" ? b.min : b.max) = v;
        (bound == "min" ? b.min_by : b.max_by) = by;
        (bound == "min" ? b.game_min : b.game_max) = *game;
    }
    return out;
}

std::vector<std::string> overridden_widenings(const std::string& report) {
    std::vector<std::string> out;
    const nlohmann::json doc = nlohmann::json::parse(report, nullptr, false);
    if (!doc.is_object() || !doc.contains("fields") || !doc["fields"].is_array()) return out;
    for (const nlohmann::json& row : doc["fields"]) {
        if (!row.is_object() || !row.contains("registry") || row["registry"] != "difficulty" || !row.contains("field") || !row["field"].is_string() ||
            !row.contains("writers") || !row["writers"].is_array() || !row.contains("result") || !row["result"].is_number())
            continue;
        const nlohmann::json& writers = row["writers"];
        size_t last_ours = writers.size();
        for (size_t i = 0; i < writers.size(); ++i)
            if (writers[i].is_object() && writers[i].contains("source") && writers[i]["source"] == kLayerSource) last_ours = i;
        if (last_ours == writers.size() || last_ours + 1 == writers.size()) continue;  // no layer of ours, or it decided
        const nlohmann::json& ours = writers[last_ours];
        if (!ours.contains("value") || !ours["value"].is_number()) continue;
        const double mine = ours["value"].get<double>(), result = row["result"].get<double>();
        const std::string field = row["field"].get<std::string>();
        const bool max = field.size() > 4 && field.compare(field.size() - 4, 4, ".max") == 0;
        const double slack = 1e-6 * std::fmax(1.0, std::fabs(mine));
        if (max ? result >= mine - slack : result <= mine + slack) continue;  // a later writer that still keeps the mod's value
        const std::string mod = ours.contains("mod") && ours["mod"].is_string() ? ours["mod"].get<std::string>() : std::string("a mod");
        const std::string by = row.contains("winner") && row["winner"].is_string() ? row["winner"].get<std::string>() : std::string("a later writer");
        out.push_back(field + ": " + mod + "'s " + num(mine) + ", then " + by + "'s " + num(result));
    }
    return out;
}

void effective_range(uint32_t kind, double cat_min, double cat_max, const RegistryBound* b, double* lo, double* hi, bool game) {
    *lo = cat_min;
    *hi = cat_max;
    if (!b) return;
    const double unit = kind == KILN_SETTING_DURATION ? 1e9 : 1.0;  // the registry's durations are seconds, kiln.settings' ns
    const std::optional<double>& bmin = game && b->game_min ? b->game_min : b->min;
    const std::optional<double>& bmax = game && b->game_max ? b->game_max : b->max;
    if (bmin) *lo = *bmin * unit;
    if (bmax) *hi = *bmax * unit;
    if (*lo <= *hi) return;
    // crossed: the registry's bound decides (where both are the registry's, the max: the game keeps a value at most there)
    if (bmax) *lo = *hi;
    else *hi = *lo;
}

int64_t float_integer(double value) {
    if (!std::isfinite(value)) return 0;
    constexpr int64_t lo = std::numeric_limits<int64_t>::min(), hi = std::numeric_limits<int64_t>::max();
    if (value <= static_cast<double>(lo)) return lo;
    // double(hi) rounds to 2^63, which is not representable by int64.
    if (value >= static_cast<double>(hi)) return hi;
    return static_cast<int64_t>(value);
}

bool storable(const std::string& name, uint32_t kind, uint32_t width, bool is_signed, const KilnSettingValue& in, KilnSettingValue* out,
              std::string* why) {
    *out = KilnSettingValue{};
    out->kind = kind;
    if (in.kind > KILN_SETTING_DURATION) return *why = name + ": unknown value kind", false;
    const bool given_float = in.kind == KILN_SETTING_FLOAT || (in.kind == 0 && kind == KILN_SETTING_FLOAT);
    if (kind == KILN_SETTING_FLOAT) {
        const double x = given_float ? in.number : static_cast<double>(in.integer);
        if (!std::isfinite(x))
            return *why = name + ": not a finite number (enshrouded_server.json and the registry's bounds are JSON, which has no NaN or infinity)",
                   false;
        if (std::fabs(x) > static_cast<double>(FLT_MAX)) return *why = name + ": " + num(x) + " is beyond what the game's float32 holds", false;
        out->number = x;
        out->integer = float_integer(x);
        return true;
    }
    int64_t i = in.integer;
    if (given_float) {
        // a whole number given as a double (SET's Admin.changeSettings, a native caller): any one the game's 64-bit count holds
        // (SET-NOLIMITS; it was refused above 9e15 as "needs a whole number", as Kiln.Settings did before its review)
        const double x = in.number;
        if (!std::isfinite(x)) return *why = name + ": not a finite number", false;
        if (x != std::floor(x)) return *why = name + ": needs a whole number", false;
        if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0))
            return *why = name + ": " + num(x) + " is beyond what the game's 64-bit " +
                          (kind == KILN_SETTING_DURATION ? "nanosecond count holds" : "whole number holds"),
                   false;
        i = static_cast<int64_t>(x);
    }
    out->integer = i;
    out->number = static_cast<double>(i);
    switch (kind) {
        case KILN_SETTING_BOOL:
            if (i != 0 && i != 1) return *why = name + ": on or off (1 or 0)", false;
            return true;
        case KILN_SETTING_INT: {
            if (width == 0 || width >= 8) return true;  // 64 bits: any whole number
            const double bits = static_cast<double>(width * 8);
            const double lo = is_signed ? -std::ldexp(1.0, static_cast<int>(bits) - 1) : 0.0;
            const double hi = is_signed ? std::ldexp(1.0, static_cast<int>(bits) - 1) - 1 : std::ldexp(1.0, static_cast<int>(bits)) - 1;
            if (static_cast<double>(i) < lo || static_cast<double>(i) > hi)
                return *why = name + ": " + std::to_string(i) + " does not fit the game's " + std::to_string(width * 8) + "-bit field (" + num(lo) +
                              " to " + num(hi) + ")",
                       false;
            return true;
        }
        default:  // DURATION: any 64-bit nanosecond count; ENUM: the caller checks the option
            return true;
    }
}

bool outside(uint32_t kind, double lo, double hi, const KilnSettingValue& v) {
    if (kind == KILN_SETTING_FLOAT) return v.number < lo - 1e-6 || v.number > hi + 1e-6;
    if (kind == KILN_SETTING_INT || kind == KILN_SETTING_DURATION)
        return static_cast<double>(v.integer) < lo || static_cast<double>(v.integer) > hi;
    return false;
}

std::optional<Widening> widening(const std::string& setting, uint32_t kind, double lo, double hi, const KilnSettingValue& v) {
    if (!outside(kind, lo, hi, v)) return std::nullopt;
    const double x = kind == KILN_SETTING_FLOAT      ? v.number
                     : kind == KILN_SETTING_DURATION ? static_cast<double>(v.integer) / 1e9
                                                     : static_cast<double>(v.integer);
    const double above = kind == KILN_SETTING_FLOAT ? v.number : static_cast<double>(v.integer);
    Widening w;
    w.raise = above > hi;
    w.field = setting + (w.raise ? ".max" : ".min");
    w.value = x;
    return w;
}

Store parse_store(const std::string& text) { return read_store(text).value_or(Store{}); }

std::optional<Store> read_store(const std::string& text) {
    Store out;
    const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false, true);
    if (!doc.is_object() || !doc.contains("format") || !doc["format"].is_number_integer() || doc["format"].get<int64_t>() != 1 ||
        !doc.contains("mods") || !doc["mods"].is_object())
        return std::nullopt;
    const std::string set = kSetOwnerPrefix, emf = kEmfOwnerPrefix;
    // prefix: "" for the Kiln mods' "mods", kiln-set/ for "set", emf: for "emf" (G5b)
    auto take = [&](const nlohmann::json& section, const std::string& prefix) {
        for (const auto& [name, fields] : section.items()) {
            if (name.empty() || !fields.is_object()) continue;
            // a "mods" row named like a SET mod's or an EMF package's key is none of theirs (those are in "set" / "emf"), nor a
            // Kiln mod's
            if (prefix.empty() && (name.compare(0, set.size(), set) == 0 || name.compare(0, emf.size(), emf) == 0)) continue;
            const std::string mod = prefix.empty() ? name : prefix + lower(name);
            for (const auto& [field, value] : fields.items()) {
                std::string setting, bound;
                if (!split_field(field, &setting, &bound) || !value.is_number() || !std::isfinite(value.get<double>())) continue;
                out[mod][field] = value.get<double>();
            }
        }
    };
    take(doc["mods"], "");
    // SET-NOLIMITS: the SET mods' widenings, by folder (kiln-set submits them); a "set" that is not an object is left out
    if (doc.contains("set") && doc["set"].is_object()) take(doc["set"], set);
    // G5b: the EMF packages' widenings, by package (kiln-emf submits them); an "emf" that is not an object is left out
    if (doc.contains("emf") && doc["emf"].is_object()) take(doc["emf"], emf);
    for (auto it = out.begin(); it != out.end();) it = it->second.empty() ? out.erase(it) : std::next(it);
    return out;
}

std::string store_json(const Store& store) {
    const std::string prefix = kSetOwnerPrefix, emf_prefix = kEmfOwnerPrefix;
    nlohmann::json mods = nlohmann::json::object(), set = nlohmann::json::object(), emf = nlohmann::json::object();
    for (const auto& [mod, fields] : store) {
        nlohmann::json f = nlohmann::json::object();
        for (const auto& [field, value] : fields) f[field] = value;
        if (mod.compare(0, prefix.size(), prefix) == 0) set[mod.substr(prefix.size())] = std::move(f);  // a SET mod's, by folder
        else if (mod.compare(0, emf_prefix.size(), emf_prefix) == 0) emf[mod.substr(emf_prefix.size())] = std::move(f);  // by package
        else mods[mod] = std::move(f);
    }
    nlohmann::json doc = {{"format", 1},
                          {"about", "kiln.settings: the difficulty bounds Kiln widens, per mod, for the values the mod set outside the game's own "
                                    "range, so the game keeps them at the next start (the registry's units: durations in seconds). Kiln.Host "
                                    "submits the Kiln mods' (\"mods\") at each start as the mod's layer in the difficulty registry, kiln-set the SET "
                                    "mods' (\"set\", by folder), kiln-emf the EMF packages' (\"emf\", by package), for the mods that are "
                                    "installed. docs/kiln/services/settings.md"},
                          {"mods", std::move(mods)}};
    if (!set.empty()) doc["set"] = std::move(set);
    if (!emf.empty()) doc["emf"] = std::move(emf);
    return doc.dump(2) + "\n";
}

bool note(Store& store, const std::string& mod, const std::string& setting, const std::optional<Widening>& w) {
    bool changed = false;
    auto it = store.find(mod);
    if (it != store.end()) {
        for (const char* b : {".min", ".max"}) {
            const std::string f = setting + b;
            auto at = it->second.find(f);
            if (at == it->second.end() || (w && w->field == f && at->second == w->value)) continue;
            it->second.erase(at);
            changed = true;
        }
    }
    if (w) {
        auto& fields = store[mod];
        auto at = fields.find(w->field);
        if (at == fields.end() || at->second != w->value) fields[w->field] = w->value, changed = true;
    } else if (it != store.end() && it->second.empty()) {
        store.erase(it);
    }
    return changed;
}

bool note_reset(Store& store, const std::string& mod, const std::string& setting, const std::optional<Widening>& w) {
    const auto it = store.find(mod);
    if (it == store.end() || (!it->second.count(setting + ".min") && !it->second.count(setting + ".max"))) return false;
    return note(store, mod, setting, w);
}

std::string store_key(const std::string& owner_id) {
    const std::string set = kSetOwnerPrefix, emf = kEmfOwnerPrefix;
    if (owner_id.size() > 4 && owner_id.compare(0, 4, "mod:") == 0) return lower(owner_id.substr(4));
    if (owner_id.size() > set.size() && owner_id.compare(0, set.size(), set) == 0) return lower(owner_id);
    // G5b: kiln-set's Gate sub-owner of a SET mod ("set:<folder>") keeps the store's key of its older owner id
    if (owner_id.size() > 4 && owner_id.compare(0, 4, "set:") == 0) return set + lower(owner_id.substr(4));
    if (owner_id.size() > emf.size() && owner_id.compare(0, emf.size(), emf) == 0) return lower(owner_id);
    return {};
}

std::string store_key_of_mod(const std::string& gate_mod) {
    if (gate_mod.empty() || gate_mod.rfind("kiln.", 0) == 0) return {};
    const size_t colon = gate_mod.find(':');
    if (colon == std::string::npos && gate_mod.find('/') == std::string::npos) return lower(gate_mod);  // a Kiln mod's manifest id
    return store_key(gate_mod);  // emf:<package>, set:<folder>, kiln-set/<folder>; any other prefix: ""
}

bool note_removed(Store& store, const std::string& gate_mod, const std::string& setting) {
    const std::string key = store_key_of_mod(gate_mod);
    if (key.empty()) return false;
    return note(store, key, setting, std::nullopt);
}

namespace {
bool mod_id_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'; }
}  // namespace

std::string set_layer_mod(const std::string& folder) {
    const std::string head = "kiln-set.", name = lower(folder);
    bool plain = !name.empty() && head.size() + name.size() <= 64;
    for (char c : name) plain = plain && mod_id_char(c);
    if (plain) return head + name;
    uint32_t h = 2166136261u;  // FNV-1a
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    char hash[16];
    std::snprintf(hash, sizeof hash, "-%08x", h);
    std::string part;
    for (char c : name) part += mod_id_char(c) ? c : '_';
    part.resize(std::min(part.size(), 64 - head.size() - 9));
    return head + part + hash;
}

namespace {
// set_layers / emf_layers: the installed mods' layers of one store section (prefix kiln-set/ or emf:)
std::vector<SetLayer> section_layers(const Store& store, const std::string& prefix, std::string (*layer_mod)(const std::string&),
                                     const std::vector<std::string>& installed, std::vector<std::string>* absent);
}  // namespace

std::vector<SetLayer> set_layers(const Store& store, const std::vector<std::string>& installed, std::vector<std::string>* absent) {
    return section_layers(store, kSetOwnerPrefix, &set_layer_mod, installed, absent);
}

std::string emf_layer_mod(const std::string& package) {
    const std::string name = lower(package);
    bool plain = !name.empty() && 9 + name.size() <= 64;
    for (char c : name) plain = plain && mod_id_char(c);
    if (plain) return "kiln-emf." + name;
    const std::string s = set_layer_mod(package);  // "kiln-set.<part>-<hash>": the same rule, another head
    return "kiln-emf." + s.substr(9);
}

std::vector<SetLayer> emf_layers(const Store& store, const std::vector<std::string>& installed, std::vector<std::string>* absent) {
    return section_layers(store, kEmfOwnerPrefix, &emf_layer_mod, installed, absent);
}

namespace {
std::vector<SetLayer> section_layers(const Store& store, const std::string& prefix, std::string (*layer_mod)(const std::string&),
                                     const std::vector<std::string>& installed, std::vector<std::string>* absent) {
    std::vector<SetLayer> out;
    std::vector<std::string> seen;
    for (const std::string& folder : installed) {
        const std::string key = prefix + lower(folder);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        const auto it = store.find(key);
        if (it == store.end()) continue;
        nlohmann::json edits = nlohmann::json::array();
        std::string named;
        for (const auto& [field, value] : it->second) {
            std::string setting, bound;
            if (!split_field(field, &setting, &bound) || !std::isfinite(value)) continue;
            const bool raise = bound == "max";
            nlohmann::json op = nlohmann::json::object();
            op[raise ? "min" : "max"] = value;
            op[raise ? "raiseOnly" : "lowerOnly"] = true;
            nlohmann::json select = nlohmann::json::object();
            select["id"] = "game:difficulty";
            nlohmann::json edit = nlohmann::json::object();
            edit["registry"] = "difficulty";
            edit["select"] = std::move(select);
            edit["field"] = field;
            edit["op"] = std::move(op);
            edits.push_back(std::move(edit));
            named += (named.empty() ? "" : ", ") + field + (raise ? " >= " : " <= ") + num(value);
        }
        if (edits.empty()) continue;
        SetLayer layer;
        layer.folder = folder;
        layer.mod = layer_mod(folder);
        nlohmann::json ir = nlohmann::json::object();
        ir["ir"] = 1;
        ir["mod"] = layer.mod;
        ir["stage"] = "final";
        ir["source"] = kLayerSource;
        ir["edits"] = std::move(edits);
        layer.ir = ir.dump();
        layer.fields = std::move(named);
        out.push_back(std::move(layer));
    }
    if (absent)
        for (const auto& [key, fields] : store)
            if (key.compare(0, prefix.size(), prefix) == 0 && std::find(seen.begin(), seen.end(), key) == seen.end())
                absent->push_back(key.substr(prefix.size()));
    return out;
}
}  // namespace

bool plausible_number(uint32_t kind, double kept_min, double kept_max, double max, const KilnSettingValue& v) {
    switch (kind) {
        // 0 to 1000, or what the game keeps at this start (its range with Kiln's layers for mods' values: a world's Custom value is
        // inside it once the game read the settings)
        case KILN_SETTING_FLOAT:
            return std::isfinite(v.number) && v.number >= std::fmin(0.0, kept_min) - 1e-6 &&
                   v.number <= std::fmax(1000.0, std::fmax(max, kept_max)) + 1e-6 * std::fmax(1.0, std::fabs(kept_max));
        // 1 ns to 10 days, or what the game keeps at this start (review of OWNER-CALLS: a mod's 0 or negative day, kept through its
        // lowered min, is a value the world holds)
        case KILN_SETTING_DURATION:
            return static_cast<double>(v.integer) >= std::fmin(1.0, kept_min) &&
                   static_cast<double>(v.integer) <= std::fmax(864000000000000.0, std::fmax(max, kept_max));
        default: return true;
    }
}

BoundsStep registry_bounds_step(bool status_ok, uint32_t phase, uint32_t flags, bool asked) {
    if (!status_ok) return BoundsStep::Skip;
    if (phase < KILN_REGISTRY_PHASE_START) return BoundsStep::Wait;  // the stage has not ended yet
    if (asked && (flags & KILN_REGISTRY_STATUS_PREPARING)) return BoundsStep::Wait;  // still being prepared: no read until it clears
    return BoundsStep::Read;
}

bool wait_for_prepared(bool refused, bool status_ok, uint32_t /*flags*/, bool /*asked*/) {
    // `refused` counts only fields whose mapping is available (or could not be checked). PREPARING clearing can
    // mean failure, not readiness: keep those pending so recovery cannot freeze the readme's defaults in place.
    return refused && status_ok;
}

bool schema_range(const std::string& schema, const std::string& registry, const std::string& field, double* lo, double* hi) {
    const nlohmann::json doc = nlohmann::json::parse(schema, nullptr, false);
    if (!doc.is_object() || !doc.contains("registries") || !doc["registries"].is_object()) return false;
    const nlohmann::json& regs = doc["registries"];
    if (!regs.contains(registry) || !regs[registry].is_object() || !regs[registry].contains("fields")) return false;
    const nlohmann::json& fields = regs[registry]["fields"];
    if (!fields.is_object() || !fields.contains(field) || !fields[field].is_object()) return false;
    const nlohmann::json& f = fields[field];
    if (!f.contains("min") || !f.contains("max") || !f["min"].is_number() || !f["max"].is_number()) return false;
    *lo = f["min"].get<double>();
    *hi = f["max"].get<double>();
    return true;
}

bool read_all(const std::function<KilnResult(char*, size_t, size_t*)>& fn, std::string* out, KilnResult* rc) {
    size_t len = 0;
    *rc = fn(nullptr, 0, &len);  // the size query: BUFFER_TOO_SMALL (or OK) with the whole length
    for (int i = 0; (*rc == KILN_OK || *rc == KILN_ERR_BUFFER_TOO_SMALL) && i < 8; ++i) {
        out->assign(len + 1, '\0');
        *rc = fn(out->data(), out->size(), &len);
        if (*rc == KILN_OK && len < out->size()) return out->resize(len), true;
    }
    if (*rc == KILN_OK) *rc = KILN_ERR_BUFFER_TOO_SMALL;  // it kept growing
    return false;
}

}  // namespace kset
