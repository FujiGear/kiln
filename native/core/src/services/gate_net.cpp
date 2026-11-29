// SPDX-License-Identifier: MIT
// The Gate in multiplayer, the pure part (gate_net.h): requests, the client's outbox, per-peer view updates, the client's
// view store.
// gate: exempt kiln record (Kiln's own channel payloads; no game memory)
#include "gate_net.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "nlohmann/json.hpp"

namespace kiln::gate_net {
namespace {
using json = nlohmann::json;

json value_json(const KilnContentValue& v) {
    switch (v.type) {
        case KILN_CV_BOOL: return json(v.i != 0);
        case KILN_CV_INT: return json(v.i);
        case KILN_CV_FLOAT: return std::isfinite(v.f) ? json(v.f) : json(nullptr);
        case KILN_CV_TIME: return json{{"time", v.f}};
        default: return json(nullptr);
    }
}
bool value_of(const json& j, KilnContentValue& v) {
    v = KilnContentValue{};
    if (j.is_null()) return true;
    if (j.is_boolean()) {
        v.type = KILN_CV_BOOL;
        v.i = j.get<bool>() ? 1 : 0;
        v.f = static_cast<double>(v.i);
        return true;
    }
    if (j.is_number_integer()) {
        if (j.is_number_unsigned() && j.get<uint64_t>() > static_cast<uint64_t>(INT64_MAX)) return false;
        v.type = KILN_CV_INT;
        v.i = j.get<int64_t>();
        v.f = static_cast<double>(v.i);
        return true;
    }
    if (j.is_number_float()) {
        const double f = j.get<double>();
        if (!std::isfinite(f)) return false;
        v.type = KILN_CV_FLOAT;
        v.f = f;
        return true;
    }
    if (j.is_object() && j.size() == 1 && j.contains("time") && j["time"].is_number()) {
        const double f = j["time"].get<double>();
        if (!std::isfinite(f) || std::fabs(f) > 9.2e9) return false;
        v.type = KILN_CV_TIME;
        v.f = f;
        v.i = static_cast<int64_t>(std::llround(f * 1e9));
        return true;
    }
    return false;  // a GUID or anything else: never from a client
}

bool plain_id(const std::string& s) {  // a mod id: lower case letters, digits, '-', '_', '.', ':'
    if (s.empty()) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':')) return false;
    return true;
}
bool printable(const std::string& s) {
    for (const unsigned char c : s)
        if (c < 0x20 || c == 0x7f) return false;
    return true;
}

json key_json(const Key& k) { return json::array({k.kind, k.a, k.b}); }
bool key_of(const json& j, Key& k) {
    if (!j.is_array() || j.size() != 3 || !j[0].is_number_unsigned() || !j[1].is_number_unsigned() || !j[2].is_number_unsigned())
        return false;
    k.kind = static_cast<uint32_t>(j[0].get<uint64_t>());
    k.a = j[1].get<uint64_t>();
    k.b = j[2].get<uint64_t>();
    return true;
}

// The view entries are written directly (a world with 10,000 holds rebuilds them whenever a hold changes): the same
// members entry_json has, in the order r, f, k, h.
void put_str(std::string& o, std::string_view v) {
    o += '"';
    for (const char ch : v) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            o += '\\';
            o += ch;
        } else if (c < 0x20) {
            static const char* d = "0123456789abcdef";
            o += "\\u00";
            o += d[c >> 4];
            o += d[c & 15];
        } else {
            o += ch;
        }
    }
    o += '"';
}
template <class T>
void put_num(std::string& o, T v) {
    char b[40];
    const auto r = std::to_chars(b, b + sizeof b, v);
    o.append(b, r.ptr);
}
void put_value(std::string& o, const KilnContentValue& v) {
    switch (v.type) {
        case KILN_CV_BOOL: o += v.i != 0 ? "true" : "false"; return;
        case KILN_CV_INT: put_num(o, v.i); return;
        case KILN_CV_FLOAT:
        case KILN_CV_TIME: {
            if (!std::isfinite(v.f)) {
                o += "null";
                return;
            }
            if (v.type == KILN_CV_TIME) o += "{\"time\":";
            const size_t at = o.size();
            put_num(o, v.f);
            if (o.find_first_of(".eE", at) == std::string::npos) o += ".0";
            if (v.type == KILN_CV_TIME) o += '}';
            return;
        }
        default: o += "null";
    }
}
void put_key(std::string& o, const Key& k) {
    o += '[';
    put_num(o, k.kind);
    o += ',';
    put_num(o, k.a);
    o += ',';
    put_num(o, k.b);
    o += ']';
}
std::string entry_text(const Entry& e) {
    std::string o = "{\"r\":";
    put_str(o, e.registry);
    o += ",\"f\":";
    put_str(o, e.field);
    o += ",\"k\":";
    put_key(o, e.key);
    o += ",\"h\":[";
    for (size_t i = 0; i < e.holds.size(); ++i) {
        const Hold& h = e.holds[i];
        if (i) o += ',';
        o += "{\"m\":";
        put_str(o, h.mod);
        if (!h.label.empty() && h.label != h.mod) {
            o += ",\"l\":";
            put_str(o, h.label);
        }
        o += ",\"k\":";
        put_num(o, h.kind);
        o += ",\"g\":";
        put_num(o, h.generation);
        if (h.kind == KILN_GATE_PIN || h.kind == KILN_GATE_MIN || h.kind == KILN_GATE_RANGE) {
            o += ",\"lo\":";
            put_value(o, h.lo);
        }
        if (h.kind == KILN_GATE_MAX || h.kind == KILN_GATE_RANGE) {
            o += ",\"hi\":";
            put_value(o, h.hi);
        }
        o += '}';
    }
    o += "]}";
    return o;
}
std::string gone_text(const Entry& e) {
    std::string o = "{\"r\":";
    put_str(o, e.registry);
    o += ",\"f\":";
    put_str(o, e.field);
    o += ",\"k\":";
    put_key(o, e.key);
    o += '}';
    return o;
}

[[maybe_unused]] json entry_json(const Entry& e) {
    json holds = json::array();
    for (const Hold& h : e.holds) {
        json o{{"m", h.mod}, {"k", h.kind}, {"g", h.generation}};
        if (!h.label.empty() && h.label != h.mod) o["l"] = h.label;
        if (h.kind == KILN_GATE_PIN || h.kind == KILN_GATE_MIN || h.kind == KILN_GATE_RANGE) o["lo"] = value_json(h.lo);
        if (h.kind == KILN_GATE_MAX || h.kind == KILN_GATE_RANGE) o["hi"] = value_json(h.hi);
        holds.push_back(std::move(o));
    }
    return json{{"r", e.registry}, {"f", e.field}, {"k", key_json(e.key)}, {"h", std::move(holds)}};
}
}  // namespace

std::string entry_id(const std::string& registry, const std::string& field, const Key& key) {
    return registry + '\n' + field + '\n' + std::to_string(key.kind) + ':' + std::to_string(key.a) + '.' + std::to_string(key.b);
}

// ---- requests ----
std::string_view utf8_prefix(std::string_view text, size_t limit) {
    if (text.size() <= limit) return text;
    while (limit > 0 && (static_cast<unsigned char>(text[limit]) & 0xc0) == 0x80) --limit;
    return text.substr(0, limit);
}

std::string encode_request(const Request& r) {
    json o{{"v", kVersion}, {"ticket", r.ticket}, {"ref", r.ref}, {"kind", r.kind}, {"op", r.op},
           {"value", value_json(r.value)}, {"removal", r.removal}, {"flags", r.flags}, {"mod", r.mod}};
    if (!r.json.empty()) o["json"] = r.json;
    if (!r.source.empty()) o["source"] = r.source;
    return o.dump();
}

bool decode_request(std::string_view text, Request& out, std::string& why) {
    out = Request{};
    if (text.size() > kMaxRequestBytes) return why = "gate:request: larger than " + std::to_string(kMaxRequestBytes) + " bytes", false;
    const json o = json::parse(text, nullptr, false);
    if (o.is_discarded() || !o.is_object()) return why = "gate:request: not a JSON object", false;
    auto u = [&](const char* k, uint64_t& v, bool required) {
        if (!o.contains(k)) return !required;
        if (!o[k].is_number_unsigned()) return false;
        v = o[k].get<uint64_t>();
        return true;
    };
    auto s = [&](const char* k, std::string& v, size_t cap, bool required) {
        if (!o.contains(k)) return !required;
        if (!o[k].is_string()) return false;
        v = o[k].get<std::string>();
        return v.size() <= cap;
    };
    uint64_t version = 0, kind = 0, op = 0, removal = 0, flags = 0;
    if (!u("v", version, true) || version != kVersion) return why = "gate:request: not version 1", false;
    if (!u("ticket", out.ticket, true) || out.ticket == 0) return why = "gate:request: no ticket", false;
    if (!s("ref", out.ref, kMaxRefBytes, true) || out.ref.empty() || !printable(out.ref)) return why = "gate:request: bad ref", false;
    if (!s("mod", out.mod, kMaxModBytes, true) || !plain_id(out.mod)) return why = "gate:request: bad mod id", false;
    if (!s("source", out.source, kMaxSourceBytes, false) || !printable(out.source)) return why = "gate:request: bad source", false;
    if (!s("json", out.json, kMaxJsonBytes, false)) return why = "gate:request: json too large", false;
    if (!u("kind", kind, true) || !u("op", op, false) || !u("removal", removal, false) || !u("flags", flags, false))
        return why = "gate:request: bad member", false;
    // A client asks for once writes and actions. Raw writes and patches never come from another machine, nor writes applied
    // at once (KILN_GATE_NOW).
    if (kind != KILN_GATE_ONCE && kind != KILN_GATE_ACTION) return why = "gate:request: a client may ask for once writes and actions only", false;
    if (op > KILN_GATE_OP_MUL) return why = "gate:request: bad op", false;
    if (removal > KILN_GATE_REMOVAL_KEEP) return why = "gate:request: bad removal", false;
    if (flags & ~static_cast<uint64_t>(KILN_GATE_SESSION | KILN_GATE_VERIFY)) return why = "gate:request: bad flags", false;
    out.kind = static_cast<uint32_t>(kind);
    out.op = static_cast<uint32_t>(op);
    out.removal = static_cast<uint32_t>(removal);
    out.flags = static_cast<uint32_t>(flags);
    if (o.contains("value") && !value_of(o["value"], out.value)) return why = "gate:request: bad value", false;
    if (out.kind == KILN_GATE_ACTION && out.json.empty()) return why = "gate:request: an action without arguments", false;
    return true;
}

bool Outbox::push(Request r) {
    if (q_.size() >= kOutboxLimit) return false;
    q_.push_back(std::move(r));
    return true;
}
std::vector<Request> Outbox::take() {
    std::vector<Request> out(std::make_move_iterator(q_.begin()), std::make_move_iterator(q_.end()));
    q_.clear();
    return out;
}

// ---- views: the server ----
void Views::update(std::vector<Entry> entries) {
    ++version_;
    cached_.clear();
    by_key_.clear();
    for (const Entry& e : entries) {
        if (e.holds.empty()) continue;
        Cached c;
        c.id = entry_id(e.registry, e.field, e.key);
        c.text = entry_text(e);
        c.gone = gone_text(e);
        by_key_[e.key].push_back(cached_.size());
        cached_.push_back(std::move(c));
    }
}

std::vector<Key> Views::keys() const {
    std::vector<Key> out;
    out.reserve(by_key_.size());
    for (const auto& [k, list] : by_key_) out.push_back(k);
    return out;
}

size_t Views::waiting(uint32_t peer) const {
    auto it = peers_.find(peer);
    return it == peers_.end() ? 0 : it->second.waiting;
}

void Views::forget(uint32_t peer) { peers_.erase(peer); }

std::string Views::next(uint32_t peer, const std::vector<Key>& interest, size_t budget, bool reset) {
    Peer& p = peers_[peer];
    // nothing moved since its last pass (the holds, its interest set) and nothing waits for room: nothing to do. The usual
    // pass is this one, and it must cost next to nothing (every 250 ms, every peer)
    uint64_t ih = 1469598103934665603ull;
    for (const Key& k : interest) ih = (ih ^ (k.a * 0x9E3779B97F4A7C15ull + k.b * 31 + k.kind)) * 1099511628211ull;
    if (!reset && p.waiting == 0 && p.version == version_ && p.interest == ih) return "";
    p.version = version_;
    p.interest = ih;
    if (reset) p.sent.clear();
    // what the peer should hold now: the entries of the keys in its interest set (looked up, never a walk of the world)
    std::map<std::string, const Cached*> desired;
    for (const Key& k : interest)
        if (auto it = by_key_.find(k); it != by_key_.end())
            for (const size_t i : it->second) desired.emplace(cached_[i].id, &cached_[i]);
    std::string gone, set;
    size_t n_gone = 0, n_set = 0, left = 0;
    std::vector<std::pair<std::string, const Cached*>> sent_now;  // entry id -> what was sent (null: gone)
    size_t used = 96;  // the header
    // removals first: they never wait behind values
    for (const auto& [id, was] : p.sent) {
        if (desired.count(id)) continue;
        const size_t n = was.gone.size() + 1;
        if (used + n > budget && (n_gone || n_set)) {
            ++left;
            continue;
        }
        used += n;
        if (n_gone++) gone += ',';
        gone += was.gone;
        sent_now.emplace_back(id, nullptr);
    }
    for (const auto& [id, c] : desired) {
        if (auto it = p.sent.find(id); it != p.sent.end() && it->second.text == c->text) continue;
        const size_t n = c->text.size() + 1;
        if ((used + n > budget && (n_gone || n_set)) || n_gone + n_set >= kMaxUpdateEntries) {
            ++left;  // waits: the next update sends its state then (the newest one)
            continue;
        }
        used += n;
        if (n_set++) set += ',';
        set += c->text;
        sent_now.emplace_back(id, c);
    }
    p.waiting = left;
    if (!n_gone && !n_set && !reset) return "";
    for (const auto& [id, c] : sent_now) {
        if (!c) p.sent.erase(id);
        else p.sent[id] = Sent{c->text, c->gone};
    }
    const uint32_t prev = reset ? 0 : p.seq;
    p.seq = next_seq_++;
    if (next_seq_ == 0) next_seq_ = 1;
    std::string o = "{\"v\":" + std::to_string(kVersion) + ",\"seq\":" + std::to_string(p.seq) + ",\"prev\":" + std::to_string(prev) +
                    ",\"reset\":" + (reset ? "true" : "false");
    if (n_gone) o += ",\"gone\":[" + gone + "]";
    if (n_set) o += ",\"set\":[" + set + "]";
    o += "}";
    return o;
}

// ---- views: the client ----
void ViewStore::clear(std::vector<Entry>& changed) {
    for (auto& [id, e] : entries_) changed.push_back(Entry{e.registry, e.field, e.key, {}});
    entries_.clear();
    last_ = 0;
}

bool ViewStore::apply(std::string_view update, std::vector<Entry>& changed, std::string& why) {
    if (update.size() > kJoinSnapshotBytes * 4) return why = "gate:view: an update over 256 KiB", false;
    const json o = json::parse(update, nullptr, false);
    if (o.is_discarded() || !o.is_object()) return why = "gate:view: not a JSON object", false;
    if (!o.contains("v") || o["v"] != kVersion || !o.contains("seq") || !o["seq"].is_number_unsigned() || !o.contains("prev") ||
        !o["prev"].is_number_unsigned())
        return why = "gate:view: no version 1 header", false;
    const bool reset = o.contains("reset") && o["reset"].is_boolean() && o["reset"].get<bool>();
    const uint32_t seq = static_cast<uint32_t>(o["seq"].get<uint64_t>()), prev = static_cast<uint32_t>(o["prev"].get<uint64_t>());
    if (seq == 0) return why = "gate:view: update number 0", false;
    if (!reset && prev != last_) return why = "gate:view: update " + std::to_string(seq) + " follows " + std::to_string(prev) +
                                             ", this game took " + std::to_string(last_) + " last",
                                      false;
    // read everything first: a malformed update changes nothing
    std::vector<Entry> gone, set;
    auto read_key = [](const json& item, Entry& e) {
        return item.is_object() && item.contains("r") && item["r"].is_string() && item.contains("f") && item["f"].is_string() &&
               item.contains("k") && key_of(item["k"], e.key) && (e.registry = item["r"].get<std::string>(), e.field = item["f"].get<std::string>(), true) &&
               e.registry.size() <= 128 && e.field.size() <= 256;
    };
    size_t n = 0;
    if (o.contains("gone")) {
        if (!o["gone"].is_array()) return why = "gate:view: bad gone list", false;
        for (const json& g : o["gone"]) {
            Entry e;
            if (!read_key(g, e) || ++n > kMaxUpdateEntries) return why = "gate:view: bad gone entry", false;
            gone.push_back(std::move(e));
        }
    }
    if (o.contains("set")) {
        if (!o["set"].is_array()) return why = "gate:view: bad set list", false;
        for (const json& s : o["set"]) {
            Entry e;
            if (!read_key(s, e) || ++n > kMaxUpdateEntries || !s.contains("h") || !s["h"].is_array() || s["h"].size() > 256)
                return why = "gate:view: bad entry", false;
            for (const json& h : s["h"]) {
                Hold x;
                if (!h.is_object() || !h.contains("m") || !h["m"].is_string() || !h.contains("k") || !h["k"].is_number_unsigned())
                    return why = "gate:view: bad hold", false;
                x.mod = h["m"].get<std::string>();
                x.label = h.contains("l") && h["l"].is_string() ? h["l"].get<std::string>() : x.mod;
                x.kind = static_cast<uint32_t>(h["k"].get<uint64_t>());
                x.generation = h.contains("g") && h["g"].is_number_unsigned() ? static_cast<uint32_t>(h["g"].get<uint64_t>()) : 0;
                if (x.kind < KILN_GATE_PIN || x.kind > KILN_GATE_RANGE || x.mod.size() > kMaxModBytes ||
                    (h.contains("lo") && !value_of(h["lo"], x.lo)) || (h.contains("hi") && !value_of(h["hi"], x.hi)))
                    return why = "gate:view: bad hold", false;
                e.holds.push_back(std::move(x));
            }
            set.push_back(std::move(e));
        }
    }
    if (reset) clear(changed);
    for (Entry& e : gone) {
        const std::string id = entry_id(e.registry, e.field, e.key);
        if (entries_.erase(id)) changed.push_back(Entry{e.registry, e.field, e.key, {}});
    }
    for (Entry& e : set) {
        changed.push_back(e);
        entries_[entry_id(e.registry, e.field, e.key)] = std::move(e);
    }
    last_ = seq;
    return true;
}

}  // namespace kiln::gate_net
