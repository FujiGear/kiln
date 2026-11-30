// SPDX-License-Identifier: MIT
// kiln.content registry stage: the game's bytes through its reflection (model_bytes.h).
#include "model_bytes.h"

#include <charconv>
#include <cstdio>
#include <cstring>

#include "../gamedata.h"

namespace kc::rbytes {

namespace {
constexpr int kDepth = 24;  // node_json depth of one member (a drop table's groups nest up to 8)

// Codex R3-03: the budget's charges (Budget): a scalar's compact text as json::dump writes it (a float its shortest digits, never
// more than dump's), a key's quotes and colon, a container's brackets and commas (a list's before its first element)
size_t scalar_text(const nlohmann::json& v) {
    char b[32];
    switch (v.type()) {
        case nlohmann::json::value_t::boolean: return v.get<bool>() ? 4 : 5;
        case nlohmann::json::value_t::number_integer: return static_cast<size_t>(std::to_chars(b, b + sizeof b, v.get<int64_t>()).ptr - b);
        case nlohmann::json::value_t::number_unsigned: return static_cast<size_t>(std::to_chars(b, b + sizeof b, v.get<uint64_t>()).ptr - b);
        case nlohmann::json::value_t::number_float: {
            const auto r = std::to_chars(b, b + sizeof b, v.get<double>());
            return r.ec == std::errc() ? static_cast<size_t>(r.ptr - b) : 1;
        }
        case nlohmann::json::value_t::string: return v.get_ref<const std::string&>().size() + 2;
        default: return 4;  // null
    }
}
size_t text_size(const nlohmann::json& v) {
    if (!v.is_object() && !v.is_array()) return scalar_text(v);
    size_t n = 2 + (v.empty() ? 0 : v.size() - 1);
    if (v.is_object())
        for (auto it = v.begin(); it != v.end(); ++it) n += it.key().size() + 3 + text_size(it.value());
    else
        for (const nlohmann::json& x : v) n += text_size(x);
    return n;
}
bool take(Budget* b, size_t n) { return !b || b->take(n); }
bool spent(const Budget* b) { return b && b->over; }
size_t brackets(size_t n) { return 2 + (n ? n - 1 : 0); }  // a container of n values: its brackets and commas
nlohmann::json null_of(Budget* b) {  // a null made ("null")
    take(b, 4);
    return nullptr;
}
bool over(const std::string& what, std::string* why) {
    *why = (what.empty() ? std::string("the value") : what) + ": the value is more than the answer may still take";
    return false;
}

nlohmann::json plain(const gjson& g, Budget* b = nullptr) {
    if (spent(b)) return nullptr;
    switch (g.type()) {
        case gjson::value_t::object: {
            nlohmann::json o = nlohmann::json::object();
            if (!take(b, brackets(g.size()))) return nullptr;
            for (auto it = g.begin(); it != g.end(); ++it) {
                if (!take(b, it.key().size() + 3)) return nullptr;
                o[it.key()] = plain(it.value(), b);
                if (spent(b)) return nullptr;
            }
            return o;
        }
        case gjson::value_t::array: {
            nlohmann::json a = nlohmann::json::array();
            if (!take(b, brackets(g.size()))) return nullptr;
            for (const auto& x : g) {
                a.push_back(plain(x, b));
                if (spent(b)) return nullptr;
            }
            return a;
        }
        default: break;
    }
    nlohmann::json v;
    switch (g.type()) {
        case gjson::value_t::string: v = g.get<std::string>(); break;
        case gjson::value_t::boolean: v = g.get<bool>(); break;
        case gjson::value_t::number_integer: v = g.get<int64_t>(); break;
        case gjson::value_t::number_unsigned: v = g.get<uint64_t>(); break;
        case gjson::value_t::number_float: v = g.get<double>(); break;
        default: break;
    }
    return take(b, scalar_text(v)) ? v : nlohmann::json(nullptr);
}
gd::Node node_of(const Node& n) { return gd::Node{static_cast<const gd::TType*>(n.type), n.addr}; }

// Registry values are not dump summaries: byte arrays, including nested ones, are numbers, never "(N bytes)".
// Every byte read is guarded; buffer-backed nodes keep their owning span through member/element traversal.
bool contains(const Node& root, uintptr_t address, size_t count) {
    return root.size == 0 || (address >= root.begin && address - root.begin <= root.size && count <= root.size - (address - root.begin));
}
nlohmann::json json_of(const gd::Node& n, int depth, const Node& root, bool typed = false, Budget* b = nullptr);
// dev.32 J1d: a struct as the object of its members and its qualified type ("$type"), a struct of one scalar too
nlohmann::json typed_object(const gd::Node& n, int depth, const Node& root, Budget* b) {
    const gd::TType* t = n.t ? n.t->resolved() : nullptr;
    if (!t || t->kind != gd::K_STRUCT || !contains(root, n.addr, t->size) || depth <= 0) return null_of(b);
    if (t->name == "keen::impact::Configurations") {
        nlohmann::json o = json_of(gd::Node{t, n.addr}, depth, root, true, b);
        if (spent(b) || !take(b, (o.empty() ? 0 : 1) + 8 + t->name.size() + 2)) return nullptr;  // ,"$type":"<name>"
        o["$type"] = t->name;
        return o;
    }
    nlohmann::json o = nlohmann::json::object();
    if (!take(b, brackets(t->fields.size() + 1) + 8 + t->name.size() + 2)) return nullptr;  // its members and "$type":"<name>"
    for (const gd::TField& f : t->fields) {
        if (!take(b, f.name.size() + 3)) return nullptr;
        o[f.name] = json_of(gd::Node{f.type(), n.addr + f.offset}, depth - 1, root, true, b);
        if (spent(b)) return nullptr;
    }
    o["$type"] = t->name;
    return o;
}

// Every value made is charged to b (Codex R3-03) as it is made: over it, nullptr from every level (the caller checks b->over).
nlohmann::json json_of(const gd::Node& n, int depth, const Node& root, bool typed, Budget* b) {
    if (spent(b)) return nullptr;
    const gd::TType* t = n.t ? n.t->resolved() : nullptr;
    if (!t || !contains(root, n.addr, t->size)) return null_of(b);
    if (typed && t->kind == gd::K_BLOBVAR) {  // dev.32 J1d: {"$type": <qualified>, members...}; an empty variant is null
        uint32_t hash = 0, size = 0;
        uintptr_t data = 0;
        const gd::TType* vt = gd::blob_variant(n.addr, &hash, &data, &size) && hash ? gd::type_hash(hash) : nullptr;
        const gd::TType* vr = vt ? vt->resolved() : nullptr;
        if (!vr || vr->kind != gd::K_STRUCT || !data) return null_of(b);
        return typed_object(gd::Node{vr, data}, depth - 1, root, b);
    }
    // a leaf first, as gd::node_json does: one-scalar structs (keen::ItemId, keen::HashKey32), GUIDs, enums read as values
    Field leaf;
    if (t->kind != gd::K_BLOBVAR && gd::leaf_of(n.t, &leaf)) return plain(gd::node_json(n, depth), b);
    if (t->kind == gd::K_ARRAY || t->kind == gd::K_BLOBARRAY) {
        const gd::TType* el = t->inner() ? t->inner()->resolved() : nullptr;
        if (!el || !el->size) return nullptr;
        uintptr_t data = n.addr;
        uint32_t count = t->count;
        if (t->kind == gd::K_BLOBARRAY && !gd::blob_array(n.addr, &data, &count)) return nullptr;
        if (count > 65536 || (count && (!data || count > SIZE_MAX / el->size || !contains(root, data, static_cast<size_t>(count) * el->size)))) return nullptr;
        if (el->kind != gd::K_U8 && depth <= 0) return null_of(b);
        if (!take(b, brackets(count))) return nullptr;  // a long list's commas alone may be more than the answer has left
        nlohmann::json a = nlohmann::json::array();
        if (el->kind == gd::K_U8) {
            std::vector<uint8_t> bytes(count);
            if (count && !rd(data, bytes.data(), count)) return nullptr;
            for (uint8_t byte : bytes) {
                if (!take(b, byte < 10 ? 1 : byte < 100 ? 2 : 3)) return nullptr;
                a.push_back(byte);
            }
        } else {
            for (uint32_t i = 0; i < count; ++i) {
                a.push_back(json_of(gd::Node{el, data + static_cast<size_t>(i) * el->size}, depth - 1, root, typed, b));
                if (spent(b)) return nullptr;
            }
        }
        return a;
    }
    if (t->kind == gd::K_STRUCT && t->name == "keen::impact::Configurations") {
        // dev.32 R2d (the raw map): every config by its id ("0x%08x"), never by a program's name for it (which differs per program
        // and needs the vocabulary): {"$config": <its type>, "value": ..., "$values": [an enum's names], "$scaled": true}
        nlohmann::json o = nlohmann::json::object();
        for (const gd::ConfigAt& c : gd::configs_at(gd::Node{t, n.addr})) {
            char key[16];
            std::snprintf(key, sizeof key, "0x%08x", static_cast<unsigned>(c.id));
            const gd::TField* vf = c.node.t->field("value");
            nlohmann::json cell = {{"$config", c.brief}};
            if (c.scaled) {
                nlohmann::json v = nlohmann::json::object();
                for (const char* k : {"value", "scaleFactor", "function", "source"})
                    if (const gd::TField* sf = c.node.t->field(k)) v[k] = plain(gd::node_json(gd::Node{sf->type(), c.node.addr + sf->offset}, depth - 1));
                cell["value"] = std::move(v), cell["$scaled"] = true;
            } else {
                cell["value"] = vf ? plain(gd::node_json(gd::Node{vf->type(), c.node.addr + vf->offset}, depth - 1)) : nlohmann::json();
                const gd::TType* vt = vf && vf->type() ? vf->type()->resolved() : nullptr;
                if (vt && vt->kind == gd::K_ENUM && vt->en) {
                    nlohmann::json names = nlohmann::json::array();
                    for (const auto& [name, value] : vt->en->values) names.push_back(name);
                    cell["$values"] = std::move(names);
                }
            }
            if (!take(b, (o.empty() ? 2 : 1) + std::strlen(key) + 3 + text_size(cell))) return nullptr;  // a config's few values, once made
            o[key] = std::move(cell);
        }
        return take(b, o.empty() ? 2 : 0) ? o : nullptr;
    }
    if (t->kind == gd::K_STRUCT) {
        if (depth <= 0) return null_of(b);
        if (!take(b, brackets(t->fields.size()))) return nullptr;
        nlohmann::json o = nlohmann::json::object();
        for (const gd::TField& f : t->fields) {
            if (!take(b, f.name.size() + 3)) return nullptr;
            o[f.name] = json_of(gd::Node{f.type(), n.addr + f.offset}, depth - 1, root, typed, b);
            if (spent(b)) return nullptr;
        }
        return o;
    }
    return plain(gd::node_json(n, depth), b);
}
}  // namespace

bool root(const void* data, size_t len, const std::string& type, Node* out, std::string* why) {
    const gd::TType* t = gd::type_named(type);
    const gd::TType* r = t ? t->resolved() : nullptr;
    if (!r || r->kind != gd::K_STRUCT) return *why = "this game build has no struct type " + type, false;
    if (len < r->size) return *why = "the resource is " + std::to_string(len) + " bytes, which is not a " + type, false;
    *out = Node{r, reinterpret_cast<uintptr_t>(data), reinterpret_cast<uintptr_t>(data), len, type == "keen::ecs::TemplateResource"};
    return true;
}

bool elements(const Node& at, const std::string& path, std::vector<Node>* out, std::string* why) {
    out->clear();
    std::vector<gd::Resolved> rs;
    std::string err;
    if (!gd::resolve(at.tmpl ? gd::Root::Template : gd::Root::Plain, node_of(at), path + "[*]", &rs, &err) && !err.empty()) return *why = err, false;
    for (const gd::Resolved& r : rs) out->push_back(Node{r.node.t, r.node.addr, at.begin, at.size, false});
    return true;
}

namespace {
// member's and member_typed's walk: the node at path, or several (a "[*]" path: a list of them), each made by one(node); Codex R3-03:
// over the budget, false and nothing kept
template <class One>
bool member_of(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, Budget* b, One one) {
    if (path.empty()) {
        nlohmann::json v = one(node_of(at));
        if (spent(b)) return over("the resource", why);
        return *out = std::move(v), true;
    }
    std::vector<gd::Resolved> rs;
    std::string err;
    if (!gd::resolve(at.tmpl ? gd::Root::Template : gd::Root::Plain, node_of(at), path, &rs, &err) || rs.empty())
        return *why = err.empty() ? path + ": nothing there" : err, false;
    nlohmann::json v;
    if (rs.size() == 1) {
        v = one(rs[0].node);
    } else if (take(b, brackets(rs.size()))) {
        v = nlohmann::json::array();
        for (const gd::Resolved& r : rs) {
            v.push_back(one(r.node));
            if (spent(b)) break;
        }
    }
    if (spent(b)) return over(path, why);
    *out = std::move(v);
    return true;
}
}  // namespace

bool member(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, Budget* budget) {
    return member_of(at, path, out, why, budget, [&](const gd::Node& n) { return json_of(n, kDepth, at, false, budget); });
}

bool member_typed(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, bool object, Budget* budget) {
    return member_of(at, path, out, why, budget, [&](const gd::Node& n) {
        const gd::TType* t = n.t ? n.t->resolved() : nullptr;
        if (object && t && t->kind == gd::K_STRUCT) return typed_object(n, kDepth, at, budget);
        return json_of(n, kDepth, at, true, budget);
    });
}

bool column(const Node& at, const std::string& list, const std::string& rest, nlohmann::json* out, std::string* why, Budget* budget) {
    std::vector<gd::Resolved> rs;
    std::string err;
    if (!gd::resolve(at.tmpl ? gd::Root::Template : gd::Root::Plain, node_of(at), list, &rs, &err) || rs.size() != 1)
        return *why = err.empty() ? list + ": nothing there" : err, false;
    const gd::TType* t = rs[0].node.t ? rs[0].node.t->resolved() : nullptr;
    if (!t || (t->kind != gd::K_ARRAY && t->kind != gd::K_BLOBARRAY)) return *why = list + " is not a list", false;
    const gd::TType* el = t->inner() ? t->inner()->resolved() : nullptr;
    if (!el || !el->size) return *why = list + ": its elements cannot be read", false;
    uintptr_t data = rs[0].node.addr;
    uint32_t count = t->count;
    if (t->kind == gd::K_BLOBARRAY && !gd::blob_array(rs[0].node.addr, &data, &count)) return *why = list + " is not readable", false;
    if (count > (1u << 20) || (count && (!data || count > SIZE_MAX / el->size || !contains(at, data, static_cast<size_t>(count) * el->size))))
        return *why = list + ": its elements are outside the resource", false;
    // Codex R3-03: the column's commas first (a million elements' are a megabyte), then each value as it is made: one longer than
    // the answer has left stops at the element that goes over, never decoded whole
    if (!take(budget, brackets(count))) return over(list, why);
    std::vector<std::string> segs;  // the member path below each element, once
    for (size_t start = 0; !rest.empty() && rest != "$type";) {
        const size_t dot = rest.find('.', start);
        segs.push_back(rest.substr(start, dot == std::string::npos ? std::string::npos : dot - start));
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    // the member below a struct element through struct members only is at one offset with one type in every element: found once,
    // and a leaf's decoder once (each element then reads its bytes; no type look-ups per element)
    const gd::TType* mt = nullptr;
    size_t off = 0;
    Field leaf;
    bool is_leaf = false;
    if (el->kind == gd::K_STRUCT && rest != "$type") {
        const gd::TType* cur = el;
        for (size_t k = 0; cur && k < segs.size(); ++k) {
            const gd::TType* r = cur->resolved();
            const gd::TField* f = r && r->kind == gd::K_STRUCT ? r->field(segs[k]) : nullptr;
            if (!f) {
                cur = nullptr;
                break;
            }
            off += f->offset, cur = f->type();
        }
        const gd::TType* r = cur ? cur->resolved() : nullptr;
        if (r && r->size <= el->size && off <= el->size - r->size) {
            mt = cur;
            is_leaf = r->kind != gd::K_BLOBVAR && gd::leaf_of(mt, &leaf) && leaf.bytes <= 16;
        }
    }
    nlohmann::json a = nlohmann::json::array();
    a.get_ref<nlohmann::json::array_t&>().reserve(count);
    for (uint32_t i = 0; i < count && !spent(budget); ++i) {
        gd::Node n{el, data + static_cast<size_t>(i) * el->size};
        if (mt) {
            if (!is_leaf) {
                a.push_back(json_of(gd::Node{mt, n.addr + off}, kDepth, at, true, budget));
                continue;
            }
            uint8_t b[16] = {};  // as gd::node_json reads a leaf
            a.push_back(rd(n.addr + off + leaf.offset, b, leaf.bytes) ? plain(gd::leaf_json(leaf, b), budget) : null_of(budget));
            continue;
        }
        if (rest == "$type") {  // a variant element's kind: its qualified type
            uint32_t hash = 0, size = 0;
            uintptr_t d = 0;
            const gd::TType* vt = el->kind == gd::K_BLOBVAR && gd::blob_variant(n.addr, &hash, &d, &size) && hash ? gd::type_hash(hash) : nullptr;
            a.push_back(vt && take(budget, vt->name.size() + 2) ? nlohmann::json(vt->name) : null_of(vt ? nullptr : budget));
            continue;
        }
        bool ok = true;
        for (const std::string& seg : segs)
            if (!(ok = gd::member_node(n, seg, &n))) break;
        a.push_back(ok ? json_of(n, kDepth, at, true, budget) : null_of(budget));  // the member's JSON as the whole list's element holds it
    }
    if (spent(budget)) return over(list, why);
    *out = std::move(a);
    return true;
}

bool identity(const std::string& name) { return gd::identity_field(name); }

}  // namespace kc::rbytes
