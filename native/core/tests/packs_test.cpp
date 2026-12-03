// SPDX-License-Identifier: MIT
// Host tests of the build-pack loader (packs.cpp select, docs/kiln/build-packs.md) and of the build record's source
// (config.cpp build_record_file: the active pack's record stands in for the release's): installed packs in fixture
// folders, each check that refuses one, and which data wins over the release's record.
//   native/core/tests/test-packs.sh
#include <windows.h>  // tests/stubs/windows.h

#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "../src/config.cpp"
#include "../src/packs.cpp"

namespace {
int g_fail = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (cond) {                                       \
            std::printf("PASS  ");                        \
        } else {                                          \
            std::printf("FAIL  ");                        \
            ++g_fail;                                     \
        }                                                 \
        std::printf(__VA_ARGS__);                         \
        std::printf("\n");                                \
    } while (0)
kiln::Paths t_paths;
std::vector<std::string> t_log;
bool logged(const std::string& s) {
    for (const auto& l : t_log)
        if (l.find(s) != std::string::npos) return true;
    return false;
}
}  // namespace

namespace kiln {
const Paths& paths() { return t_paths; }
std::string to_utf8(std::wstring_view w) { return std::string(w.begin(), w.end()); }
std::wstring to_wide(std::string_view s) { return std::wstring(s.begin(), s.end()); }
namespace log {
void set_level(int) {}
void writef(int, const char*, const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    t_log.emplace_back(buf);
}
}  // namespace log
}  // namespace kiln

namespace fs = std::filesystem;
using kiln::boot_gd::hex_of;
using kiln::boot_gd::sha256;

const std::string SHA(64, 'a');     // the running exe
const std::string OTHER(64, 'c');   // another exe
const char* VERSION = "0.2.0-dev.32.14";
const char* STAMP = "+20261203.8bfea76";

std::string hash(const std::string& s) { return hex_of(sha256(s)); }
void write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string record_text(const std::string& sha, const char* side, bool verified, const std::string& note) {
    return "{\"sha256\":\"" + sha + "\",\"side\":\"" + side + "\",\"record\":2,\"verified\":" + (verified ? "true" : "false") +
           ",\"note\":\"" + note + "\",\"holds\":[{\"feature\":\"x.held\",\"reason\":\"pack hold\"}]," +
           "\"qualified\":{\"items.tool_wear_debit\":{\"level\":\"lab\",\"date\":\"2026-12-03\",\"evidence\":\"lab\"}}}";
}
const std::string OVERLAY = R"({"format":1,"overlay":1,"side":"server","symbols":{}})";

struct Pack {
    std::string id = "0.2.0-dev.32.14_27094742_20261204T090000Z";
    std::string created = "2026-12-04T09:00:00Z";
    std::string kmin = "0.2.0-dev.32.14", kmax = "0.2.0-dev.32.14";
    std::string side = "server", exe = SHA;
    std::string record = record_text(SHA, "server", true, "verified by the pack");
    std::string regmap = "{\"regmap\":1,\"side\":\"server\",\"exeSha256\":\"" + SHA + "\",\"verified\":true,\"provenBy\":\"lab\"}";
    bool overlay = true;
    bool withdrawn = false;
    std::string extra_file;  // a files entry with this path (and no file)
};

// Installs `p` as the launcher would: its files, kiln-pack.json, installed.json with the index entry.
fs::path install(const fs::path& kiln, const Pack& p) {
    const fs::path dir = kiln / "packs" / p.id;
    std::string files = "[";
    auto add = [&](const std::string& rel, const std::string& text, const char* part) {
        write(dir / rel, text);
        if (files.size() > 1) files += ",";
        files += "{\"path\":\"" + rel + "\",\"part\":\"" + part + "\",\"side\":\"" + p.side + "\",\"sha256\":\"" + hash(text) +
                 "\",\"size\":" + std::to_string(text.size()) + "}";
    };
    add("sigdb/builds/" + p.side + "/" + p.exe + ".json", p.record, "record");
    if (p.overlay) add("sigdb/overlay/" + p.side + ".json", OVERLAY, "overlay");
    add("regmap/" + p.side + "/" + p.exe + ".json", p.regmap, "regmap");
    if (!p.extra_file.empty())
        files += std::string(files.size() > 1 ? "," : "") + "{\"path\":\"" + p.extra_file + "\",\"part\":\"record\",\"sha256\":\"" +
                 std::string(64, '0') + "\",\"size\":2}";
    files += "]";
    const std::string kiln_range = "{\"min\":\"" + p.kmin + "\",\"max\":\"" + p.kmax + "\"}";
    const std::string manifest = "{\"format\":1,\"id\":\"" + p.id + "\",\"created\":\"" + p.created + "\",\"kiln\":" + kiln_range +
                                 ",\"builds\":[{\"side\":\"" + p.side + "\",\"sha256\":\"" + p.exe + "\",\"verified\":true}],\"files\":" +
                                 files + "}";
    write(dir / "kiln-pack.json", manifest);
    write(dir / "installed.json",
          "{\"format\":1,\"installed\":\"2026-12-04T09:05:00Z\",\"index\":\"https://frostdev.io/kiln/downloads/packs/index.json\","
          "\"entry\":{\"id\":\"" + p.id + "\",\"file\":\"" + p.id + ".zip\",\"sha256\":\"" + std::string(64, '1') +
          "\",\"size\":10,\"manifest_sha256\":\"" + hash(manifest) + "\",\"created\":\"" + p.created + "\",\"kiln\":" + kiln_range +
          ",\"builds\":[{\"side\":\"" + p.side + "\",\"sha256\":\"" + p.exe + "\"}],\"withdrawn\":" + (p.withdrawn ? "true" : "false") +
          (p.withdrawn ? ",\"reason\":\"it held a wrong record\"" : "") + "}}");
    return dir;
}

struct Env {
    fs::path kiln;
    explicit Env(const fs::path& root, const char* name) : kiln(root / name / "kiln") {
        fs::remove_all(root / name);
        fs::create_directories(kiln);
        t_paths = {};
        t_paths.kiln = kiln;
        t_paths.sigdb = kiln / "sigdb";
        kiln::set_build_pack({});
    }
    fs::path release_record() const { return kiln / "sigdb" / "builds" / "server" / (SHA + ".json"); }
    kiln::packs::Selection select(const std::string& version = VERSION, const std::string& stamp = STAMP,
                                  bool overlay_ok = true) const {
        t_log.clear();
        return kiln::packs::select(kiln, release_record(), KILN_SIDE_SERVER, SHA, version, stamp,
                                   [overlay_ok](const fs::path& f, std::string* why) {
                                       if (!fs::exists(f)) return *why = "missing", false;
                                       if (!overlay_ok) *why = "pattern GG is not a byte pattern";
                                       return overlay_ok;
                                   });
    }
};

bool skipped(const kiln::packs::Selection& s, const std::string& needle) {
    for (const auto& k : s.skipped)
        if (k.reason.find(needle) != std::string::npos) return true;
    return false;
}

void selection(const fs::path& root) {
    {
        Env e(root, "none");
        const auto s = e.select();
        CHECK(!s.active() && s.skipped.empty(), "no packs folder: no pack (%s)", s.reason.c_str());
    }
    {
        Env e(root, "one");
        const fs::path dir = install(e.kiln, Pack{});
        const auto s = e.select();
        CHECK(s.active() && s.id == Pack{}.id && s.dir == dir && s.created == "2026-12-04T09:00:00Z",
              "a valid pack for the exe, no release record: active (%s)", s.reason.c_str());
        CHECK(kiln::packs::allowed_path("sigdb/builds/server/" + SHA + ".json") &&
                  kiln::packs::allowed_path("sigdb/overlay/client.json") && kiln::packs::allowed_path("sigdb/engine/server/27094742.json") &&
                  kiln::packs::allowed_path("regmap/client/" + SHA + ".json") && kiln::packs::allowed_path("kiln-pack.json") &&
                  !kiln::packs::allowed_path("../sigdb/builds/server/" + SHA + ".json") &&
                  !kiln::packs::allowed_path("sigdb/server.json") && !kiln::packs::allowed_path("services/kiln-x.dll") &&
                  !kiln::packs::allowed_path("sigdb/builds/server/" + SHA + ".JSON") && !kiln::packs::allowed_path("sigdb/engine/server/0.json"),
              "the paths a pack may hold: the same list as buildpack.py");
    }
    {
        Env e(root, "other-exe");
        Pack p;
        p.exe = OTHER;
        p.record = record_text(OTHER, "server", true, "x");
        install(e.kiln, p);
        const auto s = e.select();
        CHECK(!s.active() && skipped(s, "not for this game build"), "a pack for another exe: skipped (%s)", s.reason.c_str());
    }
    {
        Env e(root, "client-pack");
        Pack p;
        p.side = "client";
        p.record = record_text(SHA, "client", true, "x");
        install(e.kiln, p);
        CHECK(!e.select().active(), "a pack for the client exe of the same hash: not for a server");
    }
    {
        Env e(root, "version");
        install(e.kiln, Pack{});
        auto s = e.select("0.2.0-dev.32.15");
        CHECK(!s.active() && skipped(s, "0.2.0-dev.32.14 .. 0.2.0-dev.32.14") && skipped(s, "0.2.0-dev.32.15"),
              "a running Kiln above the range: skipped, naming the range (%s)", s.skipped.empty() ? "" : s.skipped[0].reason.c_str());
        CHECK(!e.select("0.2.0-dev.32.13").active() && !e.select("0.2.0-dev").active() && !e.select("not a version").active(),
              "below the range, a dev build's bare version, and an unreadable version: skipped");
    }
    {
        Env e(root, "withdrawn");
        Pack p;
        p.withdrawn = true;
        install(e.kiln, p);
        const auto s = e.select();
        CHECK(!s.active() && skipped(s, "withdrawn") && skipped(s, "it held a wrong record"),
              "a pack the index withdrew: skipped with the index's reason");
    }
    {
        Env e(root, "manifest-changed");
        const fs::path dir = install(e.kiln, Pack{});
        std::string m = read(dir / "kiln-pack.json");
        m.replace(m.find("2026-12-04T09:00:00Z"), 20, "2026-12-05T09:00:00Z");
        write(dir / "kiln-pack.json", m);
        CHECK(skipped(e.select(), "manifest") && !e.select().active(), "a manifest that is not the index entry's: skipped");
    }
    {
        Env e(root, "record-changed");
        const fs::path dir = install(e.kiln, Pack{});
        write(dir / "sigdb" / "builds" / "server" / (SHA + ".json"), record_text(SHA, "server", true, "edited by hand"));
        const auto s = e.select();
        CHECK(!s.active() && skipped(s, "sigdb/builds/server/" + SHA + ".json"), "a record that is not the manifest's: skipped");
    }
    {
        Env e(root, "overlay-missing");
        const fs::path dir = install(e.kiln, Pack{});
        fs::remove(dir / "sigdb" / "overlay" / "server.json");
        CHECK(!e.select().active(), "a file the manifest lists and the folder lacks: skipped");
    }
    {
        // pr-q6: a record that gives a qualified name (or "qualified") twice qualifies nothing on a release; a pack's is
        // not used at all (every JSON file a pack's exe reads has each key once)
        Env e(root, "twice");
        Pack p;
        p.record = "{\"sha256\":\"" + SHA + "\",\"side\":\"server\",\"record\":2,\"verified\":true,\"qualified\":{"
                   "\"a.b\":{\"level\":\"lab\"},\"a.b\":{\"level\":\"seen\"}}}";
        install(e.kiln, p);
        auto s = e.select();
        CHECK(!s.active() && skipped(s, "each key given once"), "a record with a qualified name given twice: skipped (%s)",
              s.skipped.empty() ? "" : s.skipped[0].reason.c_str());
        Env e2(root, "twice2");
        p = Pack{};
        p.record = "{\"sha256\":\"" + SHA + "\",\"side\":\"server\",\"record\":2,\"verified\":true,\"qualified\":{},\"qualified\":{}}";
        install(e2.kiln, p);
        CHECK(!e2.select().active(), "a record that gives qualified twice: skipped");
        // pr-b5: a pack's regmap record was proven elsewhere; one that says it was marked on this server is no pack's
        Env e3(root, "marked");
        p = Pack{};
        p.regmap = "{\"regmap\":1,\"side\":\"server\",\"exeSha256\":\"" + SHA + "\",\"verified\":true,\"provenBy\":\"lab\",\"markedLocally\":true}";
        install(e3.kiln, p);
        s = e3.select();
        CHECK(!s.active() && skipped(s, "marked on this server"), "a regmap record that says markedLocally: skipped");
        Env e4(root, "regmap-other");
        p = Pack{};
        p.regmap = "{\"regmap\":1,\"side\":\"server\",\"exeSha256\":\"" + OTHER + "\",\"verified\":true}";
        install(e4.kiln, p);
        CHECK(!e4.select().active(), "a regmap record of another exe: skipped");
    }
    {
        Env e(root, "unlisted");
        Pack p;
        p.overlay = false;
        const fs::path dir = install(e.kiln, p);
        CHECK(e.select().active(), "a pack without an overlay is valid");
        write(dir / "sigdb" / "overlay" / "server.json", OVERLAY);
        auto s = e.select();
        CHECK(!s.active() && skipped(s, "does not list"), "an overlay the manifest does not list (put there by hand): skipped");
        fs::remove(dir / "sigdb" / "overlay" / "server.json");
        write(dir / "sigdb" / "engine" / "server" / "27094742.json", "{}");
        CHECK(!e.select().active(), "an engine profile the manifest does not list: skipped");
    }
    {
        Env e(root, "overlay-bad");
        install(e.kiln, Pack{});
        const auto s = e.select(VERSION, STAMP, false);
        CHECK(!s.active() && skipped(s, "GG"), "an overlay sigdb would not load: skipped with its reason");
    }
    {
        Env e(root, "record-other");
        Pack p;
        p.record = record_text(OTHER, "server", true, "x");
        install(e.kiln, p);
        CHECK(!e.select().active(), "a record that names another exe: skipped");
    }
    {
        Env e(root, "path");
        Pack p;
        p.extra_file = "../../sigdb/builds/server/" + SHA + ".json";
        install(e.kiln, p);
        const auto s = e.select();
        CHECK(!s.active() && skipped(s, "path"), "a manifest naming a path outside the pack's list: skipped");
    }
    {
        Env e(root, "folder-name");
        const fs::path dir = install(e.kiln, Pack{});
        fs::rename(dir, e.kiln / "packs" / "renamed");
        fs::create_directories(e.kiln / "packs" / ".tmp-install");
        const auto s = e.select();
        CHECK(!s.active() && skipped(s, "folder") && s.skipped.size() == 1,
              "a folder whose name is not the pack's id: skipped; a dot folder (an install in progress) is not looked at");
    }
}

void precedence(const fs::path& root) {
    {
        Env e(root, "release-verified");
        install(e.kiln, Pack{});
        write(e.release_record(), record_text(SHA, "server", true, "release"));
        const auto s = e.select();
        CHECK(!s.active() && s.reason.find("verified") != std::string::npos,
              "the release's verified record of the exe wins over any pack (%s)", s.reason.c_str());
    }
    {
        Env e(root, "release-unverified-newer");
        install(e.kiln, Pack{});
        write(e.release_record(), record_text(SHA, "server", false, "candidate"));
        const auto s = e.select();
        CHECK(s.active(), "an unverified release record and a pack created on a later day than the build stamp: the pack (%s)",
              s.reason.c_str());
        CHECK(!e.select(VERSION, "+20261204.8bfea76").active(), "the same day as the stamp: the release's record");
        CHECK(!e.select(VERSION, "+20261205.8bfea76").active(), "a stamp after the pack: the release's record");
        CHECK(!e.select(VERSION, "+nogit.0123456789abcdef").active() && !e.select(VERSION, "").active(),
              "a stamp without a date: the release's record (never yields)");
    }
    {
        Env e(root, "release-unreadable");
        install(e.kiln, Pack{});
        write(e.release_record(), "{not json");
        CHECK(e.select().active(), "an unreadable release record counts as not verified (a newer pack is used)");
        // a "verified" that is no boolean: not verified, as build_verified reads it, and select() does not throw
        write(e.release_record(), "{\"sha256\":\"" + SHA + "\",\"side\":\"server\",\"verified\":\"yes\"}");
        bool threw = false;
        kiln::packs::Selection s;
        try {
            s = e.select();
        } catch (...) {
            threw = true;
        }
        CHECK(!threw && s.active(), "a release record whose verified is no boolean counts as not verified, without an exception");
        CHECK(!e.select(VERSION, "+20261204.8bfea76").active(), "... and still yields only to a pack of a later day");
    }
    {
        Env e(root, "newest");
        Pack a;
        install(e.kiln, a);
        Pack b;
        b.id = "0.2.0-dev.32.14_27094742_20261205T090000Z";
        b.created = "2026-12-05T09:00:00Z";
        install(e.kiln, b);
        Pack c;
        c.id = "0.2.0-dev.32.14_27094742_20261206T090000Z";
        c.created = "2026-12-06T09:00:00Z";
        c.kmin = c.kmax = "0.2.0-dev.32.15";
        install(e.kiln, c);
        const auto s = e.select();
        CHECK(s.active() && s.id == b.id && s.skipped.size() == 2, "of two valid packs the newest wins; the one for another Kiln is skipped (%s)",
              s.id.c_str());
    }
}

// The record the core reads (build_verified, build_holds, build_qualifications) is the active pack's.
void record_source(const fs::path& root) {
    Env e(root, "record-source");
    const fs::path dir = install(e.kiln, Pack{});
    std::string note;
    CHECK(!kiln::build_verified(KILN_SIDE_SERVER, SHA, &note) && note == "no build record", "no pack set: the release has no record");
    kiln::set_build_pack(dir);
    CHECK(kiln::build_record_file(KILN_SIDE_SERVER, SHA) == dir / "sigdb" / "builds" / "server" / (SHA + ".json"),
          "with a pack: the record file is the pack's");
    CHECK(kiln::build_verified(KILN_SIDE_SERVER, SHA, &note) && note == "verified by the pack", "the pack's record answers verified");
    const auto holds = kiln::build_holds(KILN_SIDE_SERVER, SHA);
    CHECK(holds.size() == 1 && holds[0].name == "x.held" && holds[0].reason == "pack hold", "the pack's holds");
    const auto q = kiln::build_qualifications(KILN_SIDE_SERVER, SHA);
    CHECK(q.size() == 1 && q[0].name == "items.tool_wear_debit" && q[0].level == "lab", "the pack's qualifications");
    CHECK(kiln::build_record_file(KILN_SIDE_CLIENT, SHA) == dir / "sigdb" / "builds" / "client" / (SHA + ".json"),
          "the pack's folder for either side (select only activates a pack of the running side)");
    kiln::set_build_pack({});
    CHECK(kiln::build_record_file(KILN_SIDE_SERVER, SHA) == e.release_record(), "no pack: the release's record file");
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const fs::path root = fs::path(argv[1]) / "packs-test";
    selection(root);
    precedence(root);
    record_source(root);
    fs::remove_all(root);
    std::printf("%s\n", g_fail ? "FAILED" : "all packs checks passed");
    return g_fail ? 1 : 0;
}
