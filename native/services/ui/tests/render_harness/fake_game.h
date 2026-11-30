// SPDX-License-Identifier: MIT
// The render harness's stand-in for the game: kiln.types (a reflection made of the types along the UI configuration's
// fields Kiln reads), kiln.assets (the UI configuration, the UI font resource, texture resources and content blobs, with
// texture_rgba decoding them the way kiln.assets does: native/services/assets/texture_rgba.h), kiln.audio (records what
// would play), and the game UI system's canvas fields (kiln.ui.theme's scale reads them through sigdb constants).
//
// Two sources:
//  - the local game (game_ui_data.py wrote what kiln.ui would read at run time into a folder outside the tree: the bundle,
//    the reflection layout of its fields, the texture resources and their pixel blobs, the font resource and its fonts);
//  - placeholders when the game is not there (CI): a synthetic configuration with the same field paths, neutral grey
//    procedural art of the same kind (frames, stones, white masks) and the system's serif faces as the "game" fonts.
// Nothing here is the game's data: the harness only reads what the extractor put outside the tree.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "assets/texture_rgba.h"
#include "kiln_api.h"
#include "services/kiln_assets.h"
#include "services/kiln_audio.h"
#include "services/kiln_types.h"

namespace harness {

inline bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return !out.empty();
}

constexpr uint32_t fnv1a(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}
constexpr uint32_t kBundleType = fnv1a("keen::FbUiBundle");
constexpr uint32_t kFontType = fnv1a("keen::UiFontResource");
constexpr uint32_t kTexType = 0xf9e86997u;

// ---- a fake reflection ----
struct FType;
struct FField {
    std::string name;
    const FType* type;
    uint64_t offset;
};
struct FType {
    std::string name;
    uint32_t size = 0, hash = 0;
    uint8_t kind = KILN_TYPE_STRUCT;
    std::vector<FField> fields;
};

struct Game {
    std::vector<std::unique_ptr<FType>> types;
    std::vector<uint8_t> bundle, fonts;
    std::map<std::string, std::vector<uint8_t>> textures;  // 32 hex digits of the GUID's bytes -> UiTextureResource
    std::map<std::string, std::vector<uint8_t>> blobs;     // "size-h0-h1-h2" (hex) -> bytes
    std::string blob_dir;                                  // or read lazily from here
    std::string source;                                    // "game" or "placeholders"
    struct Play {
        uint8_t cue[16];
        uint32_t scene;
    };
    std::vector<Play> plays;
    // the game UI system's fields the theme reads (sigdb constants point into this block)
    struct System {
        uint8_t pad[0x30];
        float canvas_w, canvas_h;     // +0x30, +0x34
        float vx, vy, vw, vh;         // +0x38..+0x44
        float ppu;                    // +0x48
        uint8_t tail[0x40];
    } sys{};

    FType* type(const std::string& name) {
        for (auto& t : types)
            if (t->name == name) return t.get();
        types.push_back(std::make_unique<FType>());
        types.back()->name = name;
        return types.back().get();
    }
};

inline Game& G() {
    static Game g;
    return g;
}

inline std::string hex16(const uint8_t* b) {
    char s[33];
    for (int i = 0; i < 16; ++i) std::snprintf(s + i * 2, 3, "%02x", b[i]);
    return s;
}
inline std::string blob_name(const KilnContentHash& h) {
    char s[64];
    std::snprintf(s, sizeof s, "%x-%x-%x-%x", h.size, h.hash0, h.hash1, h.hash2);
    return s;
}

inline bool blob(const KilnContentHash& h, std::vector<uint8_t>& out) {
    Game& g = G();
    auto it = g.blobs.find(blob_name(h));
    if (it != g.blobs.end()) {
        out = it->second;
        return true;
    }
    if (g.blob_dir.empty() || !read_file(g.blob_dir + "/" + blob_name(h) + ".bin", out)) return false;
    return out.size() == h.size;
}

// ---- kiln.types ----
inline const KilnType* KILN_CALL ty_by_name(KilnStr n) {
    const std::string s(n.ptr, n.len);
    for (auto& t : G().types)
        if (t->name == s && t->size) return reinterpret_cast<const KilnType*>(t.get());
    return nullptr;
}
inline KilnResult KILN_CALL ty_info(const KilnType* type, KilnTypeInfo* out) {
    const auto* t = reinterpret_cast<const FType*>(type);
    if (!t || !out) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    std::memset(out, 0, sizeof *out);
    out->size = size;
    out->name = out->qualified_name = KilnStr{t->name.data(), t->name.size()};
    out->type_size = t->size;
    out->kind = t->kind;
    out->hash = t->hash;
    out->field_count = static_cast<uint32_t>(t->fields.size());
    return KILN_OK;
}
inline KilnResult KILN_CALL ty_field(const KilnType* type, uint32_t i, KilnTypeField* out) {
    const auto* t = reinterpret_cast<const FType*>(type);
    if (!t || !out || i >= t->fields.size()) return KILN_ERR_NOT_FOUND;
    out->name = KilnStr{t->fields[i].name.data(), t->fields[i].name.size()};
    out->type = reinterpret_cast<const KilnType*>(t->fields[i].type);
    out->offset = t->fields[i].offset;
    return KILN_OK;
}

// ---- kiln.assets ----
inline KilnResult KILN_CALL a_list(uint32_t type, KilnAssetKey* out, size_t cap, size_t* n) {
    const Game& g = G();
    const bool have = (type == kBundleType && !g.bundle.empty()) || (type == kFontType && !g.fonts.empty());
    if (n) *n = have ? 1 : 0;
    if (have && out && cap) {
        std::memset(out, 0, sizeof *out);
        out->type = type;
    }
    return KILN_OK;
}
inline KilnResult KILN_CALL a_read(const KilnAssetKey* key, void* buf, size_t cap, size_t* len) {
    const Game& g = G();
    const std::vector<uint8_t>* r = nullptr;
    if (key && key->type == kBundleType && !g.bundle.empty()) r = &g.bundle;
    else if (key && key->type == kFontType && !g.fonts.empty()) r = &g.fonts;
    else if (key && key->type == kTexType) {
        auto it = g.textures.find(hex16(key->guid));
        if (it != g.textures.end()) r = &it->second;
    }
    if (!r) return KILN_ERR_NOT_FOUND;
    if (len) *len = r->size();
    if (!buf || cap < r->size()) return KILN_ERR_BUFFER_TOO_SMALL;
    std::memcpy(buf, r->data(), r->size());
    return KILN_OK;
}
inline KilnResult KILN_CALL a_blob(const KilnContentHash* h, void* buf, size_t cap, size_t* len) {
    std::vector<uint8_t> b;
    if (!h || !blob(*h, b)) return KILN_ERR_NOT_FOUND;
    if (len) *len = b.size();
    if (!buf || cap < b.size()) return KILN_ERR_BUFFER_TOO_SMALL;
    std::memcpy(buf, b.data(), b.size());
    return KILN_OK;
}
// kiln.assets' texture_rgba (assets.cpp t_tex_rgba), over the harness's resources and blobs
inline KilnResult KILN_CALL a_tex(const KilnAssetKey* k, uint32_t min_side, uint8_t* rgba, size_t cap, uint32_t* out_w, uint32_t* out_h) {
    namespace tex = ka::tex;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!k || (cap && !rgba)) return KILN_ERR_INVALID_ARGUMENT;
    auto it = G().textures.find(hex16(k->guid));
    if (k->type != kTexType || it == G().textures.end()) return KILN_ERR_NOT_FOUND;
    tex::Desc d;
    if (!tex::describe(k->type, it->second.data(), it->second.size(), &d) || !tex::supported(d.format)) return KILN_ERR_INVALID_ARGUMENT;
    uint32_t lw = 0, lh = 0, ow = 0, oh = 0;
    const uint32_t level = tex::pick_level(d, min_side);
    const size_t at = tex::level_offset(d, level, &lw, &lh), need = tex::level_bytes(d.format, lw, lh);
    tex::fit_size(lw, lh, min_side, &ow, &oh);
    if (out_w) *out_w = ow;
    if (out_h) *out_h = oh;
    if (!rgba || cap < static_cast<size_t>(ow) * oh * 4) return KILN_ERR_BUFFER_TOO_SMALL;
    KilnContentHash h;
    std::memcpy(&h, d.hash, 16);
    std::vector<uint8_t> b;
    if (!blob(h, b) || b.size() < at + need) return KILN_ERR_NOT_FOUND;
    if (ow == lw && oh == lh) return tex::decode(d.format, lw, lh, b.data() + at, b.size() - at, rgba) ? KILN_OK : KILN_ERR_NOT_FOUND;
    std::vector<uint8_t> level_px(static_cast<size_t>(lw) * lh * 4);
    if (!tex::decode(d.format, lw, lh, b.data() + at, b.size() - at, level_px.data())) return KILN_ERR_NOT_FOUND;
    tex::downscale_box(level_px.data(), lw, lh, rgba, ow, oh);
    return KILN_OK;
}

// ---- kiln.audio ----
inline KilnSound KILN_CALL au_play(KilnOwner, const KilnAudioPlay* r) {
    if (!r || r->size < sizeof(KilnAudioPlay)) return 0;
    Game::Play p{};
    std::memcpy(p.cue, r->cue, 16);
    p.scene = r->scene;
    G().plays.push_back(p);
    return static_cast<KilnSound>(G().plays.size());
}

// ---- the game: from game_ui_data.py's folder ----
inline bool load_game(const std::string& dir) {
    Game& g = G();
    std::ifstream f(dir + "/layout.txt");
    if (!f || !read_file(dir + "/bundle.bin", g.bundle)) return false;
    std::string line;
    while (std::getline(f, line)) {
        char a[512], b[256], c[512];
        unsigned long long n1 = 0, n2 = 0;
        unsigned kind = 0;
        if (std::sscanf(line.c_str(), "type %511s %llu %llx %u", a, &n1, &n2, &kind) == 4) {
            FType* t = g.type(a);
            t->size = static_cast<uint32_t>(n1);
            t->hash = static_cast<uint32_t>(n2);
            t->kind = static_cast<uint8_t>(kind);
        } else if (std::sscanf(line.c_str(), "field %511s %255s %llx %511s", a, b, &n1, c) == 4) {
            g.type(a)->fields.push_back({b, g.type(c), n1});
        } else if (std::sscanf(line.c_str(), "texture %511s", a) == 1) {
            std::vector<uint8_t> r;
            if (read_file(dir + "/res/" + a + ".bin", r)) g.textures[a] = r;
        }
    }
    read_file(dir + "/fonts.bin", g.fonts);
    g.blob_dir = dir + "/blobs";
    g.source = "game";
    return !g.types.empty();
}

// ---- placeholders: a synthetic configuration with the same paths ----
struct Art {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    float border[4] = {0, 0, 0, 0};
};

inline void put_resource_texture(const uint8_t guid[16], const Art& a) {
    Game& g = G();
    KilnContentHash h{static_cast<uint32_t>(a.rgba.size()), fnv1a(hex16(guid).c_str()), 0x7e57u, 1};
    std::vector<uint8_t> res(56, 0);
    std::memcpy(res.data(), &h, 16);
    std::memcpy(res.data() + 0x28, &a.w, 4);
    std::memcpy(res.data() + 0x2c, &a.h, 4);
    res[0x31] = 37;  // R8G8B8A8_unorm
    res[0x32] = 1;
    g.textures[hex16(guid)] = res;
    g.blobs[blob_name(h)] = a.rgba;
}

// Adds a field path to the synthetic reflection: each segment a struct of its own, the leaf of `leaf` type at `offset`.
inline void put_path(const std::string& path, FType* leaf, uint64_t offset) {
    Game& g = G();
    FType* cur = g.type("keen::FbUiBundle");
    std::string prefix = "keen::FbUiBundle";
    size_t at = 0;
    for (;;) {
        const size_t dot = path.find('.', at);
        const std::string seg = path.substr(at, dot == std::string::npos ? std::string::npos : dot - at);
        if (dot == std::string::npos) {
            cur->fields.push_back({seg, leaf, offset});
            return;
        }
        prefix += "." + seg;
        FType* next = nullptr;
        for (auto& f : cur->fields)
            if (f.name == seg) next = const_cast<FType*>(f.type);
        if (!next) {
            next = g.type("fake::" + prefix);
            next->size = 8;
            next->kind = KILN_TYPE_STRUCT;
            cur->fields.push_back({seg, next, 0});  // every struct at offset 0: the leaves carry absolute offsets
        }
        cur = next;
        at = dot + 1;
    }
}

}  // namespace harness
