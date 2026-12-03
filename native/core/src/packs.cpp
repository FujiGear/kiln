// SPDX-License-Identifier: MIT
// gate: exempt kiln record (Kiln's own pack files under <game>/kiln/packs: never game memory)
// Data-only build packs: which installed pack, if any, stands in for the release's data of the running exe (packs.h,
// docs/kiln/build-packs.md). Reads files under <game>/kiln/packs only; never writes, never fetches.
#include "packs.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>
#include <vector>

#include "common.h"
#include "log.h"
#include "native_mods_semver.h"
#include "nlohmann/json.hpp"
#include "services/boot_gamedata.h"  // header-only SHA-256 (kiln::boot_gd::sha256, hex_of)

namespace kiln::packs {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

constexpr uintmax_t kSmallMax = 1u << 20;   // installed.json, kiln-pack.json
constexpr uintmax_t kFileMax = 16u << 20;   // one file of a pack (buildpack.py MAX_FILE)
constexpr size_t kFilesMax = 64;            // files of a pack (buildpack.py MAX_FILES)
constexpr size_t kFoldersMax = 64;          // pack folders looked at

Selection g_active;

bool hex64(std::string_view s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) || (c >= 'a' && c <= 'f'); });
}
bool id_ok(std::string_view s) {
    if (s.empty() || s.size() > 96 || !std::isalnum(static_cast<unsigned char>(s[0]))) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '_' || c == '-'; });
}
bool created_ok(std::string_view s) {  // YYYY-MM-DDTHH:MM:SSZ
    static constexpr std::string_view shape = "dddd-dd-ddTdd:dd:ddZ";
    if (s.size() != shape.size()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (shape[i] == 'd' ? !std::isdigit(static_cast<unsigned char>(s[i])) : s[i] != shape[i]) return false;
    return true;
}
// The whole file when it is a regular file of at most `max` bytes.
bool read_small(const fs::path& p, uintmax_t max, std::string* out) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > max || ec) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return out->size() <= max;
}
std::string text_of(const json& o, const char* key) {
    const auto it = o.find(key);
    return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
}
// "+YYYYMMDD.<git>" -> "YYYYMMDD", else empty
std::string stamp_day(std::string_view stamp) {
    if (stamp.size() < 10 || stamp[0] != '+' || stamp[9] != '.') return {};
    const std::string_view d = stamp.substr(1, 8);
    return std::all_of(d.begin(), d.end(), [](unsigned char c) { return std::isdigit(c); }) ? std::string(d) : std::string();
}
std::string created_day(std::string_view created) {  // checked by created_ok
    return std::string(created.substr(0, 4)) + std::string(created.substr(5, 2)) + std::string(created.substr(8, 2));
}

// JSON with every object's keys given once (JSON keeps the last of a key given twice: a pack never relies on which, so
// pr-q6's "a qualified name given twice qualifies nothing" can never be undone by a pack); discarded when not.
json parse_unique(const std::string& text) {
    std::vector<std::vector<std::string>> keys;
    bool twice = false;
    const json::parser_callback_t unique = [&](int, json::parse_event_t event, json& parsed) {
        if (event == json::parse_event_t::object_start) keys.emplace_back();
        else if (event == json::parse_event_t::object_end && !keys.empty()) keys.pop_back();
        else if (event == json::parse_event_t::key && !keys.empty() && parsed.is_string()) {
            auto& k = keys.back();
            const std::string name = parsed.get<std::string>();
            if (std::find(k.begin(), k.end(), name) != k.end()) twice = true;
            k.push_back(name);
        }
        return true;
    };
    json doc = json::parse(text, unique, false);
    return twice ? json(json::value_t::discarded) : doc;
}

struct Candidate {
    std::string id, created;
    fs::path dir;
};

// One installed pack for (side, sha): empty when it is valid, else why not (one line).
std::string check_pack(const fs::path& dir, const std::string& folder, const char* side, std::string_view sha,
                       const semver::Version& running, std::string_view running_text, const OverlayCheck& check_overlay,
                       Candidate* out) {
    if (!id_ok(folder)) return "the folder's name is no pack id";
    std::string text;
    if (!read_small(dir / "installed.json", kSmallMax, &text)) return "no installed.json (not installed by the launcher or kilnctl)";
    const json inst = json::parse(text, nullptr, false);
    const json* entry = inst.is_object() && inst.value("format", 0) == 1 && inst.contains("entry") && inst["entry"].is_object()
                            ? &inst["entry"] : nullptr;
    if (!entry) return "installed.json is not format 1 with the index entry";
    if (text_of(*entry, "id") != folder) return "installed.json's entry is for pack '" + text_of(*entry, "id") + "', not this folder";
    if (!entry->contains("withdrawn") || !(*entry)["withdrawn"].is_boolean()) return "installed.json's entry does not say whether it is withdrawn";
    if ((*entry)["withdrawn"].get<bool>()) {
        const std::string why = text_of(*entry, "reason");
        return "withdrawn" + (why.empty() ? std::string() : ": " + why);
    }
    const std::string want = text_of(*entry, "manifest_sha256");
    if (!hex64(want)) return "installed.json's entry has no manifest_sha256";
    std::string mtext;
    if (!read_small(dir / "kiln-pack.json", kSmallMax, &mtext)) return "no kiln-pack.json";
    if (boot_gd::hex_of(boot_gd::sha256(mtext)) != want)
        return "kiln-pack.json is not the manifest the index listed (changed after it was installed)";
    const json m = json::parse(mtext, nullptr, false);
    if (!m.is_object() || m.value("format", 0) != 1) return "kiln-pack.json is not format 1";
    if (text_of(m, "id") != folder) return "kiln-pack.json is for pack '" + text_of(m, "id") + "'";
    const std::string created = text_of(m, "created");
    if (!created_ok(created) || text_of(*entry, "created") != created) return "kiln-pack.json's created is not the entry's";
    const json& k = m.contains("kiln") && m["kiln"].is_object() ? m["kiln"] : json::object();
    const std::string lo = text_of(k, "min"), hi = text_of(k, "max");
    semver::Version vlo, vhi;
    if (!semver::parse(lo, &vlo) || !semver::parse(hi, &vhi) || !(*entry).contains("kiln") || (*entry)["kiln"] != k)
        return "kiln-pack.json's Kiln range is unreadable or not the entry's";
    if (semver::compare(running, vlo) < 0 || semver::compare(running, vhi) > 0)
        return "made for Kiln " + lo + " .. " + hi + "; this is Kiln " + std::string(running_text);
    bool listed = false;
    if (m.contains("builds") && m["builds"].is_array())
        for (const json& b : m["builds"])
            if (b.is_object() && text_of(b, "side") == side && text_of(b, "sha256") == sha) listed = true;
    if (!listed) return "not for this game build";
    if (!m.contains("files") || !m["files"].is_array() || m["files"].size() > kFilesMax) return "kiln-pack.json's files are not a list";
    std::map<std::string, std::pair<std::string, uintmax_t>> files;
    for (const json& f : m["files"]) {
        const std::string path = f.is_object() ? text_of(f, "path") : std::string();
        if (!allowed_path(path) || path == "kiln-pack.json") return "kiln-pack.json names a path a pack may not hold: " + path;
        if (!hex64(text_of(f, "sha256")) || !f.contains("size") || !f["size"].is_number_unsigned())
            return "kiln-pack.json's entry for " + path + " has no sha256 and size";
        files[path] = {text_of(f, "sha256"), f["size"].get<uintmax_t>()};
    }
    const std::string s = side, x(sha);
    const std::string record = "sigdb/builds/" + s + "/" + x + ".json";
    if (!files.count(record)) return "the pack has no record of this game build";
    // the files the core and its services read for this exe; the type dumps, alias tables and program catalogs are
    // read by nothing at runtime (they feed the compiled Kiln.Game variants)
    const std::string overlay = "sigdb/overlay/" + s + ".json";
    const std::string regmap = "regmap/" + s + "/" + x + ".json";
    const std::string prefixes[] = {record, overlay, regmap, "sigdb/engine/" + s + "/"};
    for (const auto& [path, want_file] : files) {
        const bool read = std::any_of(std::begin(prefixes), std::end(prefixes), [&](const std::string& p) {
            return p.back() == '/' ? path.rfind(p, 0) == 0 : path == p;
        });
        if (!read) continue;
        std::string bytes;
        if (want_file.second > kFileMax || !read_small(dir / fs::path(path), kFileMax, &bytes))
            return path + " is missing or too large";
        if (bytes.size() != want_file.second || boot_gd::hex_of(boot_gd::sha256(bytes)) != want_file.first)
            return path + " is not the file the manifest lists (changed after it was installed)";
        if (path == record || path == regmap) {
            const json r = parse_unique(bytes);
            if (!r.is_object()) return path + " is not JSON with each key given once";
            if (path == record && (text_of(r, "sha256") != sha || (r.contains("side") && text_of(r, "side") != s)))
                return "its record names another exe or side";
            // a pack's regmap record was proven elsewhere: it never says it was marked on this server (regmap.h rank)
            if (path == regmap && (text_of(r, "exeSha256") != sha || text_of(r, "side") != s || r.contains("markedLocally")))
                return "its regmap record names another exe or side, or says it was marked on this server";
        }
    }
    // a file the core or a service would read for this exe that the manifest does not list (put there by hand): the
    // installer writes listed files only, so the folder is not the pack it was
    std::error_code ec;
    for (const std::string& p : {overlay, regmap})
        if (!files.count(p) && fs::exists(dir / fs::path(p), ec)) return "it holds " + p + ", which its manifest does not list";
    for (auto it = fs::directory_iterator(dir / "sigdb" / "engine" / s, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string p = "sigdb/engine/" + s + "/" + to_utf8(it->path().filename().wstring());
        if (!files.count(p)) return "it holds " + p + ", which its manifest does not list";
    }
    if (files.count(overlay)) {
        std::string why;
        if (!check_overlay || !check_overlay(dir / fs::path(overlay), &why)) return "its definitions overlay does not load: " + why;
    }
    out->id = folder;
    out->created = created;
    out->dir = dir;
    return {};
}
}  // namespace

bool allowed_path(std::string_view rel) {
    if (rel == "kiln-pack.json") return true;
    const auto side_at = [&](size_t at, size_t* end) {
        for (std::string_view s : {std::string_view("server"), std::string_view("client")})
            if (rel.substr(at, s.size()) == s) return *end = at + s.size(), true;
        return false;
    };
    size_t at = 0;
    if (rel.rfind("sigdb/overlay/", 0) == 0) return side_at(14, &at) && rel.substr(at) == ".json";
    if (rel.rfind("sigdb/engine/", 0) == 0) {
        if (!side_at(13, &at) || rel.substr(at, 1) != "/") return false;
        const std::string_view n = rel.substr(at + 1);
        if (n.size() < 6 || n.size() > 17 || n.substr(n.size() - 5) != ".json" || n[0] == '0') return false;
        const std::string_view d = n.substr(0, n.size() - 5);
        return std::all_of(d.begin(), d.end(), [](unsigned char c) { return std::isdigit(c); });
    }
    std::string_view rest;
    for (std::string_view p : {std::string_view("sigdb/builds/"), std::string_view("sigdb/types/"), std::string_view("sigdb/typealias/"),
                               std::string_view("sigdb/programs/"), std::string_view("regmap/")})
        if (rel.rfind(p, 0) == 0) {
            if (!side_at(p.size(), &at) || rel.substr(at, 1) != "/") return false;
            rest = rel.substr(at + 1);
            return rest.size() == 69 && rest.substr(64) == ".json" && hex64(rest.substr(0, 64));
        }
    return false;
}

Selection select(const fs::path& kiln_dir, const fs::path& release_record, uint32_t side, std::string_view sha256,
                 std::string_view kiln_version, std::string_view kiln_build, const OverlayCheck& check_overlay) {
    Selection out;
    const char* side_text = side == KILN_SIDE_CLIENT ? "client" : "server";
    const fs::path root = kiln_dir / "packs";
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        out.reason = "no build packs are installed";
        return out;
    }
    semver::Version running;
    const bool version_ok = semver::parse(kiln_version, &running);
    std::vector<std::pair<std::string, fs::path>> folders;
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code dc;
        if (!it->is_directory(dc)) continue;
        const std::string name = to_utf8(it->path().filename().wstring());
        if (name.empty() || name[0] == '.') continue;  // the installer's work folders (.tmp-<id>, .old-<id>)
        folders.emplace_back(name, it->path());
    }
    std::sort(folders.begin(), folders.end());
    if (folders.size() > kFoldersMax) folders.resize(kFoldersMax);
    std::vector<Candidate> valid;
    for (const auto& [name, dir] : folders) {
        Candidate c;
        std::string why;
        try {
            why = version_ok ? check_pack(dir, name, side_text, sha256, running, kiln_version, check_overlay, &c)
                             : "this Kiln's version (" + std::string(kiln_version) + ") is no semantic version";
        } catch (const std::exception& e) {
            why = std::string("unreadable: ") + e.what();
        }
        if (why.empty()) valid.push_back(std::move(c));
        else out.skipped.push_back({name, std::move(why)});
    }
    if (valid.empty()) {
        out.reason = "no installed build pack is for this game build and this Kiln";
        return out;
    }
    std::sort(valid.begin(), valid.end(), [](const Candidate& a, const Candidate& b) {
        return a.created != b.created ? a.created > b.created : a.id > b.id;
    });
    const Candidate& best = valid.front();
    for (size_t i = 1; i < valid.size(); ++i) out.skipped.push_back({valid[i].id, "a newer pack (" + best.id + ") is for this game build"});
    // the release's own record of this exe: a verified one always wins
    std::string rec;
    if (fs::exists(release_record, ec)) {
        read_small(release_record, kFileMax, &rec);
        const json r = json::parse(rec, nullptr, false, true);
        // as build_verified reads it (a "verified" that is not a boolean is no verified record there either); never throws
        const auto v = r.is_object() ? r.find("verified") : r.end();
        const bool verified = r.is_object() && text_of(r, "sha256") == sha256 && v != r.end() && v->is_boolean() && v->get<bool>() &&
                              (!r.contains("side") || text_of(r, "side") == side_text);
        if (verified) {
            out.reason = "this Kiln's own record of this game build is verified; build pack " + best.id + " is not used";
            out.skipped.insert(out.skipped.begin(), {best.id, "this Kiln's own record of this game build is verified"});
            return out;
        }
        const std::string day = stamp_day(kiln_build);
        if (day.empty() || created_day(best.created) <= day) {
            out.reason = "this Kiln has its own (unverified) record of this game build and build pack " + best.id +
                         " is not newer than this Kiln (" + (day.empty() ? std::string("its build stamp has no date") : "built " + day) + ")";
            out.skipped.insert(out.skipped.begin(), {best.id, "not newer than this Kiln's own record of this game build"});
            return out;
        }
    }
    out.id = best.id;
    out.created = best.created;
    out.dir = best.dir;
    out.reason = rec.empty() && !fs::exists(release_record, ec)
                     ? "this Kiln has no record of this game build; build pack " + best.id + " (" + best.created + ") has one"
                     : "build pack " + best.id + " (" + best.created + ") is newer than this Kiln's unverified record of this game build";
    return out;
}

const Selection& active() { return g_active; }
void set_active(Selection s) { g_active = std::move(s); }

}  // namespace kiln::packs
