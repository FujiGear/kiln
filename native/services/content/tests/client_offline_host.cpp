// SPDX-License-Identifier: MIT
// The offline client proof's host harness (client_offline_host.h): the reflection dump as the game's types, a byte view over
// the copied resources, the request's identities checked, then proof.cpp's client_offline over Kiln's own model and boot writer.
#include "client_offline_host.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

#include "../gamedata.h"
#include "../../../core/src/services/boot_gamedata.h"
#include "../registry/model.h"
#include "../registry/proof.h"
#include "../registry/regmap.h"

namespace kc {
bool guid_parse(const std::string& s, uint8_t out[16]);
namespace gd {
std::map<std::string, const TType*>& named();   // registry_model_fakes.cpp: the host's type table
std::map<uint32_t, const TType*>& hashed();
}  // namespace gd
}  // namespace kc

namespace kc::registry::clientoffline {

namespace {
namespace fs = std::filesystem;

std::optional<std::string> read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string sha_of(const std::string& b) { return kiln::boot_gd::hex_of(kiln::boot_gd::sha256(b)); }

// "keen::ecs::LifeTime" -> "LifeTime"; a template keeps its arguments (gamedata_types.cpp brief_of)
std::string brief_of(const std::string& q) {
    const size_t lt = q.find('<');
    const size_t end = lt == std::string::npos ? q.size() : lt;
    const size_t c = q.rfind("::", end);
    return c == std::string::npos ? q : q.substr(c + 2);
}

uintptr_t rec_of(const gd::TType* t) { return reinterpret_cast<uintptr_t>(t); }

std::string key_hex(const KilnAssetKey& k) { return kiln::boot_view::hex_bytes(&k, sizeof k); }

// The copied resources, served as kiln.assets serves the live bytes (model.h live_source): by key, listed by type hash in the
// request's (the archive's) order. Nothing else is there.
class Copies final : public kiln::boot_view::BaseView {
   public:
    void add(const KilnAssetKey& k, std::string bytes) {
        by_type_[k.type].push_back(k);
        bytes_[key_hex(k)] = std::move(bytes);
    }
    bool list(uint32_t type, std::vector<KilnAssetKey>* out) const {
        const auto it = by_type_.find(type);
        *out = it == by_type_.end() ? std::vector<KilnAssetKey>{} : it->second;
        return true;
    }
    const char* source() const override { return "client-offline"; }
    bool ready(std::string*) override { return true; }
    std::string digest() override {
        std::string all;
        for (const auto& [k, b] : bytes_) all += k + sha_of(b);
        return sha_of(all);
    }
    KilnResult tree(std::string_view, size_t, size_t, uint64_t, std::string*, size_t*, size_t*, std::string* why) override {
        *why = "the client offline proof reads the copied bytes only";
        return KILN_ERR_UNAVAILABLE;
    }
    KilnResult bytes(const KilnAssetKey& key, size_t max, std::string* out, std::string* why) override {
        const auto it = bytes_.find(key_hex(key));
        if (it == bytes_.end()) return *why = "not among the copied resources", KILN_ERR_NOT_FOUND;
        if (it->second.size() > max) return *why = "the copied resource is larger than a read takes", KILN_ERR_UNAVAILABLE;
        *out = it->second;
        return KILN_OK;
    }
    void release() override {}

   private:
    std::map<uint32_t, std::vector<KilnAssetKey>> by_type_;
    std::map<std::string, std::string> bytes_;
};

std::string text(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
}  // namespace

bool load_types(const json& dump, std::string* why) {
    if (!dump.is_object() || !dump.contains("types") || !dump["types"].is_array()) return *why = "not a reflection dump (no types)", false;
    static std::deque<gd::TType> store;  // the types live as long as the harness (gd::TType's records are their addresses)
    std::map<std::string, gd::TType*> by;
    std::map<std::string, const json*> doc;
    for (const json& t : dump["types"]) {
        if (!t.is_object() || text(t, "name").empty()) return *why = "a type of the dump has no name", false;
        gd::TType& x = store.emplace_back();
        x.name = text(t, "name");
        x.brief = brief_of(x.name);
        x.kind = t.value("kind", 0u) & 0xFF;
        x.size = t.value("size", 0u);
        x.count = t.value("count", 0u);
        x.hash = t.contains("hash") && t["hash"].is_number_unsigned() ? t["hash"].get<uint32_t>() : kiln::boot_gd::fnv1a32(x.name);
        x.rec = rec_of(&x);
        by[x.name] = &x;
        doc[x.name] = &t;
    }
    auto find = [&](const json& t, const char* k) -> gd::TType* {
        const auto it = by.find(text(t, k));
        return it == by.end() ? nullptr : it->second;
    };
    for (const auto& [name, x] : by) {
        const json& t = *doc[name];
        const gd::TType* in = find(t, "inner");
        x->inner_rec = rec_of(in);
        if (x->kind == gd::K_ENUM) {
            x->en = std::make_shared<EnumInfo>();
            x->en->type = name;
            for (const json& v : t.value("values", json::array()))
                if (v.is_object() && v.contains("value") && v["value"].is_number())
                    x->en->values.emplace_back(text(v, "name"), v["value"].is_number_unsigned() ? static_cast<int64_t>(v["value"].get<uint64_t>()) : v["value"].get<int64_t>());
        }
    }
    for (const auto& [name, x] : by) {
        const json& t = *doc[name];
        if (x->kind >= gd::K_BM8 && x->kind <= gd::K_BM64)
            if (const gd::TType* in = find(t, "inner"); in && in->kind == gd::K_ENUM) x->en = in->en;
        if (x->kind == gd::K_STRUCT) {
            // the base chain's fields first, as the game's records give them (gamedata_types.cpp load): a base is the struct's inner
            std::vector<const json*> chain{&t};
            for (const gd::TType* b = find(t, "inner"); b && b->kind == gd::K_STRUCT && chain.size() < 16; b = find(*doc[b->name], "inner"))
                chain.push_back(doc[b->name]);
            for (auto it = chain.rbegin(); it != chain.rend(); ++it)
                for (const json& f : (*it)->value("fields", json::array()))
                    if (f.is_object()) x->fields.push_back({text(f, "name"), rec_of(find(f, "type")), f.value("offset", 0u)});
        }
        gd::named()[name] = x;
        gd::hashed()[x->hash] = x;
    }
    return true;
}

json run_request(const json& req, const Schema& schema, std::string* why) {
    if (!req.is_object() || req.value("format", 0) != 1 || text(req, "kind") != "registry-client-offline-request")
        return *why = "not a client offline request of format 1", nullptr;
    if (text(req, "side") != "client") return *why = "a client offline proof is the game client's (side client)", nullptr;
    const std::string exe = text(req, "exeSha256"), digest = text(req, "regmapDigest");
    if (exe.size() != 64 || digest.size() != 64) return *why = "the request names no client exe and regmap/common (exeSha256, regmapDigest)", nullptr;
    // the client exe's reflected layouts
    const auto refl = read_file(text(req, "refl"));
    if (!refl) return *why = "the reflection dump " + text(req, "refl") + " cannot be read", nullptr;
    const json dump = json::parse(*refl, nullptr, false);
    if (text(dump, "exe_sha256") != exe)
        return *why = "the reflection dump is of exe " + text(dump, "exe_sha256").substr(0, 12) + ", not the client exe " + exe.substr(0, 12), nullptr;
    if (!load_types(dump, why)) return nullptr;
    // the mapping the proof is of: its regmap/common, by its digest
    std::vector<std::pair<std::string, std::string>> files;
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(text(req, "regmap"), ec))
        if (f.is_regular_file() && f.path().extension() == ".json")
            if (auto t = read_file(f.path())) files.emplace_back(f.path().filename().string(), std::move(*t));
    if (ec) return *why = "the regmap folder " + text(req, "regmap") + " cannot be read", nullptr;
    if (proof::regmap_digest(files) != digest)
        return *why = "the regmap folder is not the regmap/common " + digest.substr(0, 12) + " the proof is of (its digest is " +
                      proof::regmap_digest(files).substr(0, 12) + ")", nullptr;
    map::RegMap rm;
    std::vector<std::string> errs;
    std::sort(files.begin(), files.end());
    for (const auto& [name, t] : files) {
        map::RegistryMap reg;
        const json d = json::parse(t, nullptr, false);
        if (!map::load_common(d, &reg, &errs)) return *why = name + " is not a regmap file: " + (errs.empty() ? std::string("?") : errs.back()), nullptr;
        rm.registries[reg.registry] = std::move(reg);
    }
    if (!errs.empty()) return *why = "the regmap does not load whole: " + errs.front(), nullptr;
    rm.side = "client", rm.exe_sha256 = exe, rm.common_digest = digest;
    // the copied resources: each file's bytes are the resource the request names
    Copies view;
    json resources = json::array();
    for (const json& r : req.value("resources", json::array())) {
        const std::string file = text(r, "file"), type = text(r, "type"), sha = text(r, "sha256");
        auto bytes = read_file(file);
        if (!bytes) return *why = file + " cannot be read", nullptr;
        if (sha_of(*bytes) != sha) return *why = file + ": its bytes are not the copied resource's (sha256 " + sha.substr(0, 12) + ")", nullptr;
        KilnAssetKey k{};
        if (!kc::guid_parse(text(r, "guid"), k.guid) || type.empty()) return *why = "a resource names no GUID and type", nullptr;
        k.type = kiln::boot_gd::fnv1a32(type), k.part = r.value("part", 0u);
        view.add(k, std::move(*bytes));
        resources.push_back({{"guid", text(r, "guid")}, {"type", type}, {"part", k.part}, {"sha256", sha}});
    }
    auto src = model::live_source(view, [&view](uint32_t type, std::vector<KilnAssetKey>* out) { return view.list(type, out); });
    model::Model m(*src, rm, schema);
    proof::ClientOfflineEnv e;
    e.model = &m, e.regmap = &rm, e.schema = &schema;
    e.bytes = [&view](const KilnAssetKey& k, std::vector<uint8_t>* out, std::string* w) {
        std::string b;
        if (view.bytes(k, SIZE_MAX, &b, w) != KILN_OK) return false;
        out->assign(b.begin(), b.end());
        return true;
    };
    e.identity = {{"exeSha256", exe}, {"regmapDigest", digest}, {"archive", req.value("archive", json::object())}, {"reflSha256", sha_of(*refl)},
                  {"resources", std::move(resources)}};
    json out = proof::client_offline(e);
    m.release();
    return out;
}

}  // namespace kc::registry::clientoffline
