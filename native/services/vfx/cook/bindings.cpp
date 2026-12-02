// SPDX-License-Identifier: MIT
// gate: exempt offline cook (bytes of a GpcResource handed in: a file, a fixture, or kiln.assets' resident copy that boot.cpp reads)
// The particle modules' descriptor bindings per game build (vfxcook.h, "the modules' descriptor bindings"; docs/kiln/services/vfx-cook.md,
// "Binding layouts"). What each layout is comes from bindings.json, measured from each build's own vfx/vfx.gpc; nothing here names a
// build. The record layout of the gpc is the one the reflection fingerprint checks (keen::GpcResource, GpcDescriptorSetLayoutResource,
// GpcDescriptorSetBindingResource in expected_layouts()).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "vfxcook.h"

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc23-extensions"
#endif

namespace kvb {
namespace {

const unsigned char kData[] = {
#embed "bindings.json"
};

template <class T>
T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

std::string hex8(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", v);
    return b;
}

bool parse_hex8(const ojson& v, uint32_t* out) {
    if (!v.is_string()) return false;
    const std::string s = v.get<std::string>();
    if (s.size() != 8 || !std::all_of(s.begin(), s.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; })) return false;
    *out = static_cast<uint32_t>(std::stoul(s, nullptr, 16));
    return true;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// SPIR-V
constexpr uint32_t kMagic = 0x07230203, kOpDecorate = 71, kOpDecorationGroup = 73, kOpGroupDecorate = 74;
constexpr uint32_t kDecorationBinding = 33, kDecorationDescriptorSet = 34;

// Calls fn(word index of the instruction, opcode, word count) for each instruction. false: not whole SPIR-V.
template <class F>
bool each_instruction(const uint8_t* p, size_t size, F&& fn) {
    if (!p || size < 20 || size % 4 || rd<uint32_t>(p) != kMagic) return false;
    const size_t n = size / 4;
    for (size_t i = 5; i < n;) {
        const uint32_t w = rd<uint32_t>(p + i * 4), wc = w >> 16;
        if (wc == 0 || i + wc > n) return false;
        fn(i, w & 0xffff, wc);
        i += wc;
    }
    return true;
}

std::string known_list(const BindingLayouts& all) {
    std::string s;
    for (const BindingLayout& l : all.layouts) s += (s.empty() ? "" : ", ") + hex8(l.hash);
    return s.empty() ? "none" : s;
}

}  // namespace

// ---- the game's list ---------------------------------------------------------------------------------------------------------------

bool read_gpc_bindings(const uint8_t* gpc, size_t len, std::vector<GpcBinding>* out) {
    // GpcResource: descriptorSetLayouts BlobArray at +0x28. GpcDescriptorSetLayoutResource (28 B): debugName at +0, bindings at +0x0c.
    // GpcDescriptorSetBindingResource (24 B): debugName at +0, type u8 at +8, arraySizeOrBufferStride u32 at +0x10.
    // A BlobArray (and a string) is {i32 offset from the field itself, u32 count}.
    out->clear();
    if (!gpc) return false;
    auto arr = [&](size_t field, size_t stride, size_t* at, uint32_t* n) {
        if (field + 8 > len) return false;
        const int32_t rel = rd<int32_t>(gpc + field);
        *n = rd<uint32_t>(gpc + field + 4);
        if (*n == 0) {
            *at = 0;
            return true;
        }
        const int64_t a = static_cast<int64_t>(field) + rel;
        if (a < 0 || static_cast<uint64_t>(a) + uint64_t{*n} * stride > len) return false;
        *at = static_cast<size_t>(a);
        return true;
    };
    static constexpr char kName[] = "VfxUpdateDescriptorSetLayout";
    size_t layouts = 0;
    uint32_t nl = 0;
    if (!arr(0x28, 28, &layouts, &nl)) return false;
    for (uint32_t i = 0; i < nl; ++i) {
        const size_t l = layouts + size_t{i} * 28;
        size_t name = 0;
        uint32_t name_len = 0;
        if (!arr(l, 1, &name, &name_len)) return false;
        if (name_len != sizeof kName - 1 || std::memcmp(gpc + name, kName, name_len) != 0) continue;
        size_t b = 0;
        uint32_t nb = 0;
        if (!arr(l + 0x0c, 24, &b, &nb)) return false;
        std::vector<GpcBinding> list;
        list.reserve(nb);
        for (uint32_t k = 0; k < nb; ++k) {
            const size_t e = b + size_t{k} * 24;
            size_t en = 0;
            uint32_t el = 0;
            if (!arr(e, 1, &en, &el)) return false;
            list.push_back(GpcBinding{std::string(reinterpret_cast<const char*>(gpc + en), el), gpc[e + 8], rd<uint32_t>(gpc + e + 0x10)});
        }
        *out = std::move(list);
        return true;
    }
    return false;
}

uint32_t binding_hash(const std::vector<GpcBinding>& list) {
    uint32_t h = 0x811c9dc5u;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* c = static_cast<const uint8_t*>(p);
        for (size_t k = 0; k < n; ++k) h = (h ^ c[k]) * 0x01000193u;
    };
    for (const GpcBinding& b : list) {
        mix(b.name.data(), b.name.size());
        mix("\0", 1);
        mix(&b.type, 1);
        uint8_t s[4];
        std::memcpy(s, &b.stride, 4);  // little-endian, as the resource stores it
        mix(s, 4);
    }
    return h;
}

bool binding_hash_of_gpc(const uint8_t* gpc, size_t len, uint32_t* out, uint32_t* count) {
    std::vector<GpcBinding> list;
    if (!read_gpc_bindings(gpc, len, &list)) return false;
    *out = binding_hash(list);
    *count = static_cast<uint32_t>(list.size());
    return true;
}

// ---- bindings.json -----------------------------------------------------------------------------------------------------------------

const BindingLayout* BindingLayouts::find(uint32_t hash) const {
    for (const BindingLayout& l : layouts)
        if (l.hash == hash) return &l;
    return nullptr;
}

const BindingLayout* BindingLayouts::for_build(const std::string& exe_sha256, bool* listed) const {
    if (listed) *listed = false;
    if (const auto it = builds.find(lower(exe_sha256)); it != builds.end())
        if (const BindingLayout* l = find(it->second)) {
            if (listed) *listed = true;
            return l;
        }
    return layouts.empty() ? nullptr : &layouts.back();
}

bool parse_binding_layouts(const std::string& text, BindingLayouts* out, std::string* why) {
    *out = BindingLayouts{};
    BindingLayouts r;
    auto fail = [&](const std::string& w) {
        *why = w;
        return false;
    };
    ojson doc;
    try {
        doc = ojson::parse(text);
    } catch (const std::exception& e) {
        return fail(std::string("not JSON: ") + e.what());
    }
    if (!doc.is_object() || !doc.contains("format") || doc["format"] != 1) return fail("format is not 1");
    if (!doc.contains("madeFor") || !parse_hex8(doc["madeFor"], &r.made_for)) return fail("madeFor is not a hash of 8 hex digits");
    if (!doc.contains("slots") || !doc["slots"].is_object() || doc["slots"].empty()) return fail("no slots");
    for (const auto& [name, s] : doc["slots"].items()) {
        if (name.empty() || !s.is_object() || !s.contains("type") || !s["type"].is_number_unsigned() || s["type"].get<uint64_t>() > 255 ||
            !s.contains("stride") || !s["stride"].is_number_unsigned() || s["stride"].get<uint64_t>() > UINT32_MAX)
            return fail("slot " + name + ": needs a type (0..255) and a stride");
        r.slots.push_back(BindingSlot{name, static_cast<uint8_t>(s["type"].get<uint64_t>()), static_cast<uint32_t>(s["stride"].get<uint64_t>())});
    }
    if (!doc.contains("layouts") || !doc["layouts"].is_array() || doc["layouts"].empty()) return fail("no layouts");
    for (const ojson& l : doc["layouts"]) {
        BindingLayout L;
        if (!l.is_object() || !l.contains("hash") || !parse_hex8(l["hash"], &L.hash)) return fail("a layout without a hash of 8 hex digits");
        const std::string h = hex8(L.hash);
        if (r.find(L.hash)) return fail("layout " + h + " is listed twice");
        if (!l.contains("count") || !l["count"].is_number_unsigned() || l["count"].get<uint64_t>() == 0 || l["count"].get<uint64_t>() > 4096)
            return fail("layout " + h + ": count is not 1..4096");
        L.count = static_cast<uint32_t>(l["count"].get<uint64_t>());
        if (l.contains("seen") && l["seen"].is_string()) L.seen = l["seen"].get<std::string>();
        if (!l.contains("bindings") || !l["bindings"].is_object()) return fail("layout " + h + ": no bindings");
        std::set<uint32_t> taken;
        for (const BindingSlot& s : r.slots) {
            if (!l["bindings"].contains(s.name)) return fail("layout " + h + " does not say where slot " + s.name + " is");
            const ojson& v = l["bindings"][s.name];
            if (!v.is_number_unsigned() || v.get<uint64_t>() >= L.count)
                return fail("layout " + h + ": " + s.name + " is not a binding below its count " + std::to_string(L.count));
            const uint32_t at = static_cast<uint32_t>(v.get<uint64_t>());
            if (!taken.insert(at).second) return fail("layout " + h + ": two slots at binding " + std::to_string(at));
            L.bindings[s.name] = at;
        }
        if (l["bindings"].size() != r.slots.size()) return fail("layout " + h + " names a binding that is no slot");
        r.layouts.push_back(std::move(L));
    }
    if (!r.find(r.made_for)) return fail("madeFor " + hex8(r.made_for) + " is no listed layout");
    if (doc.contains("builds")) {
        if (!doc["builds"].is_array()) return fail("builds is not a list");
        for (const ojson& b : doc["builds"]) {
            uint32_t h = 0;
            if (!b.is_object() || !b.contains("exe") || !b["exe"].is_string()) return fail("a build without its exe's sha256");
            const std::string exe = lower(b["exe"].get<std::string>());
            if (exe.size() != 64 || !std::all_of(exe.begin(), exe.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
                return fail("build " + exe + ": exe is not a sha256");
            if (!b.contains("layout") || !parse_hex8(b["layout"], &h) || !r.find(h)) return fail("build " + exe + ": its layout is not listed");
            if (!r.builds.emplace(exe, h).second) return fail("build " + exe + " is listed twice");
        }
    }
    *out = std::move(r);
    return true;
}

namespace {
struct Committed {
    BindingLayouts layouts;
    std::string error;
    Committed() {
        if (!parse_binding_layouts(std::string(reinterpret_cast<const char*>(kData), sizeof kData), &layouts, &error))
            error = "cook/bindings.json: " + error;
    }
};
const Committed& committed() {
    static const Committed c;
    return c;
}
}  // namespace

const BindingLayouts& binding_layouts() { return committed().layouts; }
const std::string& binding_layouts_error() { return committed().error; }

// ---- the modules for a layout ----------------------------------------------------------------------------------------------------

std::vector<std::pair<uint32_t, uint32_t>> module_bindings(const uint8_t* spv, size_t size) {
    std::map<uint32_t, std::pair<int64_t, int64_t>> by_id;  // id -> (set, binding), -1 = not decorated
    each_instruction(spv, size, [&](size_t i, uint32_t op, uint32_t wc) {
        if (op != kOpDecorate || wc < 4) return;
        const uint32_t id = rd<uint32_t>(spv + (i + 1) * 4), dec = rd<uint32_t>(spv + (i + 2) * 4), v = rd<uint32_t>(spv + (i + 3) * 4);
        auto& e = by_id.try_emplace(id, std::pair<int64_t, int64_t>{-1, -1}).first->second;
        if (dec == kDecorationDescriptorSet) e.first = v;
        if (dec == kDecorationBinding) e.second = v;
    });
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (const auto& [id, sb] : by_id)
        if (sb.first >= 0 && sb.second >= 0) out.emplace_back(static_cast<uint32_t>(sb.first), static_cast<uint32_t>(sb.second));
    return out;
}

bool move_bindings(Bytes* spv, const std::map<uint32_t, uint32_t>& moves, const std::set<uint32_t>& slots, std::string* why) {
    std::set<uint32_t> set1;
    bool groups = false;
    const bool whole = each_instruction(spv->data(), spv->size(), [&](size_t i, uint32_t op, uint32_t wc) {
        groups = groups || op == kOpDecorationGroup || op == kOpGroupDecorate;
        if (op == kOpDecorate && wc >= 4 && rd<uint32_t>(spv->data() + (i + 2) * 4) == kDecorationDescriptorSet &&
            rd<uint32_t>(spv->data() + (i + 3) * 4) == 1)
            set1.insert(rd<uint32_t>(spv->data() + (i + 1) * 4));
    });
    if (!whole) {
        *why = "not whole SPIR-V";
        return false;
    }
    if (groups) {
        *why = "it has decoration groups";
        return false;
    }
    std::string bad;
    each_instruction(spv->data(), spv->size(), [&](size_t i, uint32_t op, uint32_t wc) {
        if (op != kOpDecorate || wc < 4 || rd<uint32_t>(spv->data() + (i + 2) * 4) != kDecorationBinding) return;
        if (!set1.count(rd<uint32_t>(spv->data() + (i + 1) * 4))) return;
        uint8_t* at = spv->data() + (i + 3) * 4;
        const uint32_t n = rd<uint32_t>(at);
        if (!slots.count(n)) {
            if (bad.empty()) bad = "it binds set 1 binding " + std::to_string(n) + ", which is no slot of bindings.json";
            return;
        }
        if (const auto it = moves.find(n); it != moves.end()) std::memcpy(at, &it->second, 4);
    });
    if (!bad.empty()) {
        *why = bad;
        return false;
    }
    return true;
}

ModuleInfo ModuleSet::starter(Module m) const {
    const int i = static_cast<int>(m);
    const ModuleInfo& c = starter_module(m);
    if (code[i].empty()) return c;
    return ModuleInfo{c.name, code[i].data(), code[i].size(), hash[i]};
}

bool ModuleSet::apply(Bytes* linked, std::string* why) const {
    if (moves.empty()) return true;
    return move_bindings(linked, moves, slots, why);
}

bool module_set_for(const BindingLayouts& all, const BindingLayout& layout, ModuleSet* out, std::string* why) {
    *out = ModuleSet{};
    const BindingLayout* made = all.find(all.made_for);
    if (!made) {
        *why = "the layout the modules were made for is not listed";
        return false;
    }
    ModuleSet s;
    s.layout = layout.hash;
    for (const auto& [name, from] : made->bindings) {
        s.slots.insert(from);
        const auto it = layout.bindings.find(name);
        if (it == layout.bindings.end()) {
            *why = "layout " + hex8(layout.hash) + " does not say where " + name + " is";
            return false;
        }
        if (it->second != from) s.moves[from] = it->second;
    }
    // every set-1 binding of every module Kiln serves must be a slot, or it could not be placed on another layout
    const ModuleInfo& hooked = linkable_sprite();
    for (const ModuleInfo* m : {&starter_module(Module::Emitter), &starter_module(Module::Sprite), &starter_module(Module::Light), &hooked})
        for (const auto& [set, binding] : module_bindings(m->data, m->size))
            if (set == 1 && !s.slots.count(binding)) {
                *why = std::string(m->name) + " binds set 1 binding " + std::to_string(binding) + ", which is no slot of bindings.json";
                return false;
            }
    if (!s.moves.empty())
        for (Module m : {Module::Emitter, Module::Sprite, Module::Light}) {
            const int i = static_cast<int>(m);
            const ModuleInfo& c = starter_module(m);
            s.code[i].assign(c.data, c.data + c.size);
            std::string w;
            if (!move_bindings(&s.code[i], s.moves, s.slots, &w) || !(w = check_module(s.code[i].data(), s.code[i].size())).empty()) {
                *why = std::string(c.name) + ": " + w;
                return false;
            }
            s.hash[i] = content_hash(s.code[i].data(), s.code[i].size());
        }
    *out = std::move(s);
    return true;
}

// ---- the late check ----------------------------------------------------------------------------------------------------------------

BindingCheck check_binding_list(const BindingLayouts& all, uint32_t built_for, const std::vector<GpcBinding>& list) {
    BindingCheck c;
    c.found = true;
    c.hash = binding_hash(list);
    c.count = static_cast<uint32_t>(list.size());
    c.layout = all.find(c.hash);
    const std::string h = hex8(c.hash);
    if (all.layouts.empty()) {
        c.why = "Kiln's list of binding layouts is missing (" + (binding_layouts_error().empty() ? std::string("empty") : binding_layouts_error()) + ")";
        return c;
    }
    if (!c.layout) {
        c.why = "hash " + h + ", " + std::to_string(c.count) + " bindings: no layout Kiln knows (it knows " + known_list(all) + ")";
        return c;
    }
    const BindingLayout* built = all.find(built_for ? built_for : all.made_for);
    if (!built) {
        c.why = "Kiln's modules were built for " + hex8(built_for) + ", which its list does not hold";
        return c;
    }
    if (built->bindings != c.layout->bindings) {
        c.why = "this game's layout is " + h + ", and Kiln built its particle modules for " + hex8(built->hash) +
                " at start: their bindings sit elsewhere on it (this game build is not in Kiln's list)";
        return c;
    }
    if (c.count != c.layout->count) {
        c.why = "layout " + h + " has " + std::to_string(c.count) + " bindings, Kiln's list says " + std::to_string(c.layout->count);
        return c;
    }
    for (const BindingSlot& s : all.slots) {
        const uint32_t at = c.layout->bindings.at(s.name);
        if (at >= list.size() || list[at].name != s.name || list[at].type != s.type || list[at].stride != s.stride) {
            c.why = "binding " + std::to_string(at) + " of layout " + h + " is not " + s.name + " as Kiln's list says";
            return c;
        }
    }
    c.ok = true;
    return c;
}

BindingCheck check_bindings(const BindingLayouts& all, uint32_t built_for, const uint8_t* gpc, size_t len) {
    std::vector<GpcBinding> list;
    if (!read_gpc_bindings(gpc, len, &list)) {
        BindingCheck c;
        c.why = "VfxUpdateDescriptorSetLayout's binding list could not be read from vfx/vfx.gpc";
        return c;
    }
    return check_binding_list(all, built_for, list);
}

}  // namespace kvb
