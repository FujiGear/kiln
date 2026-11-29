// SPDX-License-Identifier: MIT
// kiln.content registry stage: the game's bytes through its reflection (model_bytes.h).
#include "model_bytes.h"

#include <cstdio>

#include "../gamedata.h"

namespace kc::rbytes {

namespace {
constexpr int kDepth = 24;  // node_json depth of one member (a drop table's groups nest up to 8)

nlohmann::json plain(const gjson& g) {
    switch (g.type()) {
        case gjson::value_t::object: {
            nlohmann::json o = nlohmann::json::object();
            for (auto it = g.begin(); it != g.end(); ++it) o[it.key()] = plain(it.value());
            return o;
        }
        case gjson::value_t::array: {
            nlohmann::json a = nlohmann::json::array();
            for (const auto& x : g) a.push_back(plain(x));
            return a;
        }
        case gjson::value_t::string: return g.get<std::string>();
        case gjson::value_t::boolean: return g.get<bool>();
        case gjson::value_t::number_integer: return g.get<int64_t>();
        case gjson::value_t::number_unsigned: return g.get<uint64_t>();
        case gjson::value_t::number_float: return g.get<double>();
        default: return nullptr;
    }
}
gd::Node node_of(const Node& n) { return gd::Node{static_cast<const gd::TType*>(n.type), n.addr}; }

// Registry values are not dump summaries: byte arrays, including nested ones, are numbers, never "(N bytes)".
// Every byte read is guarded; buffer-backed nodes keep their owning span through member/element traversal.
bool contains(const Node& root, uintptr_t address, size_t count) {
    return root.size == 0 || (address >= root.begin && address - root.begin <= root.size && count <= root.size - (address - root.begin));
}
nlohmann::json json_of(const gd::Node& n, int depth, const Node& root, bool typed = false);
// dev.32 J1d: a struct as the object of its members and its qualified type ("$type"), a struct of one scalar too
nlohmann::json typed_object(const gd::Node& n, int depth, const Node& root) {
    const gd::TType* t = n.t ? n.t->resolved() : nullptr;
    if (!t || t->kind != gd::K_STRUCT || !contains(root, n.addr, t->size) || depth <= 0) return nullptr;
    if (t->name == "keen::impact::Configurations") {
        nlohmann::json o = json_of(gd::Node{t, n.addr}, depth, root, true);
        o["$type"] = t->name;
        return o;
    }
    nlohmann::json o = nlohmann::json::object();
    for (const gd::TField& f : t->fields) o[f.name] = json_of(gd::Node{f.type(), n.addr + f.offset}, depth - 1, root, true);
    o["$type"] = t->name;
    return o;
}

nlohmann::json json_of(const gd::Node& n, int depth, const Node& root, bool typed) {
    const gd::TType* t = n.t ? n.t->resolved() : nullptr;
    if (!t || !contains(root, n.addr, t->size)) return nullptr;
    if (typed && t->kind == gd::K_BLOBVAR) {  // dev.32 J1d: {"$type": <qualified>, members...}; an empty variant is null
        uint32_t hash = 0, size = 0;
        uintptr_t data = 0;
        if (!gd::blob_variant(n.addr, &hash, &data, &size) || !hash) return nullptr;
        const gd::TType* vt = gd::type_hash(hash);
        const gd::TType* vr = vt ? vt->resolved() : nullptr;
        if (!vr || vr->kind != gd::K_STRUCT || !data) return nullptr;
        return typed_object(gd::Node{vr, data}, depth - 1, root);
    }
    // a leaf first, as gd::node_json does: one-scalar structs (keen::ItemId, keen::HashKey32), GUIDs, enums read as values
    Field leaf;
    if (t->kind != gd::K_BLOBVAR && gd::leaf_of(n.t, &leaf)) return plain(gd::node_json(n, depth));
    if (t->kind == gd::K_ARRAY || t->kind == gd::K_BLOBARRAY) {
        const gd::TType* el = t->inner() ? t->inner()->resolved() : nullptr;
        if (!el || !el->size) return nullptr;
        uintptr_t data = n.addr;
        uint32_t count = t->count;
        if (t->kind == gd::K_BLOBARRAY && !gd::blob_array(n.addr, &data, &count)) return nullptr;
        if (count > 65536 || (count && (!data || count > SIZE_MAX / el->size || !contains(root, data, static_cast<size_t>(count) * el->size)))) return nullptr;
        nlohmann::json a = nlohmann::json::array();
        if (el->kind == gd::K_U8) {
            std::vector<uint8_t> bytes(count);
            if (count && !rd(data, bytes.data(), count)) return nullptr;
            for (uint8_t byte : bytes) a.push_back(byte);
        } else {
            if (depth <= 0) return nullptr;
            for (uint32_t i = 0; i < count; ++i) a.push_back(json_of(gd::Node{el, data + static_cast<size_t>(i) * el->size}, depth - 1, root, typed));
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
            o[key] = std::move(cell);
        }
        return o;
    }
    if (t->kind == gd::K_STRUCT) {
        if (depth <= 0) return nullptr;
        nlohmann::json o = nlohmann::json::object();
        for (const gd::TField& f : t->fields) o[f.name] = json_of(gd::Node{f.type(), n.addr + f.offset}, depth - 1, root, typed);
        return o;
    }
    return plain(gd::node_json(n, depth));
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

bool member(const Node& at, const std::string& path, nlohmann::json* out, std::string* why) {
    if (path.empty()) return *out = json_of(node_of(at), kDepth, at), true;
    std::vector<gd::Resolved> rs;
    std::string err;
    if (!gd::resolve(at.tmpl ? gd::Root::Template : gd::Root::Plain, node_of(at), path, &rs, &err) || rs.empty())
        return *why = err.empty() ? path + ": nothing there" : err, false;
    if (rs.size() == 1) return *out = json_of(rs[0].node, kDepth, at), true;
    nlohmann::json a = nlohmann::json::array();
    for (const gd::Resolved& r : rs) a.push_back(json_of(r.node, kDepth, at));
    *out = std::move(a);
    return true;
}

bool member_typed(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, bool object) {
    const auto typed = [&](const gd::Node& n) {
        const gd::TType* t = n.t ? n.t->resolved() : nullptr;
        if (object && t && t->kind == gd::K_STRUCT) return typed_object(n, kDepth, at);
        return json_of(n, kDepth, at, true);
    };
    if (path.empty()) return *out = typed(node_of(at)), true;
    std::vector<gd::Resolved> rs;
    std::string err;
    if (!gd::resolve(at.tmpl ? gd::Root::Template : gd::Root::Plain, node_of(at), path, &rs, &err) || rs.empty())
        return *why = err.empty() ? path + ": nothing there" : err, false;
    if (rs.size() == 1) return *out = typed(rs[0].node), true;
    nlohmann::json a = nlohmann::json::array();
    for (const gd::Resolved& r : rs) a.push_back(typed(r.node));
    *out = std::move(a);
    return true;
}

bool column(const Node& at, const std::string& list, const std::string& rest, nlohmann::json* out, std::string* why) {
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
    for (uint32_t i = 0; i < count; ++i) {
        gd::Node n{el, data + static_cast<size_t>(i) * el->size};
        if (mt) {
            if (!is_leaf) {
                a.push_back(json_of(gd::Node{mt, n.addr + off}, kDepth, at, true));
                continue;
            }
            uint8_t b[16] = {};  // as gd::node_json reads a leaf
            a.push_back(rd(n.addr + off + leaf.offset, b, leaf.bytes) ? plain(gd::leaf_json(leaf, b)) : nlohmann::json(nullptr));
            continue;
        }
        if (rest == "$type") {  // a variant element's kind: its qualified type
            uint32_t hash = 0, size = 0;
            uintptr_t d = 0;
            const gd::TType* vt = el->kind == gd::K_BLOBVAR && gd::blob_variant(n.addr, &hash, &d, &size) && hash ? gd::type_hash(hash) : nullptr;
            a.push_back(vt ? nlohmann::json(vt->name) : nlohmann::json(nullptr));
            continue;
        }
        bool ok = true;
        for (const std::string& seg : segs)
            if (!(ok = gd::member_node(n, seg, &n))) break;
        a.push_back(ok ? json_of(n, kDepth, at, true) : nlohmann::json(nullptr));  // the member's JSON as the whole list's element holds it
    }
    *out = std::move(a);
    return true;
}

bool identity(const std::string& name) { return gd::identity_field(name); }

}  // namespace kc::rbytes
