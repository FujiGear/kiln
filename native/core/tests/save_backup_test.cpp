// SPDX-License-Identifier: MIT
// kiln.save_backup (src/save_backup.cpp as it is): the save backup at the first start of a game build Kiln has no verified
// record of, on fixture folders only (never a real save):
//   - the folders of a client (Steam accounts of every root once, the two local folders, Kiln's records) and of a server
//     (saveDirectory relative, absolute, missing), with kiln-manage's labels;
//   - the first start copies every file, byte for byte, into kiln-manage's backup format (the key set of
//     schema/fixtures/save-backup, each entry's size and SHA-256), Steam's remote/backup/, temp files and links left
//     out, and writes the build's marker; the next start of that build copies nothing;
//   - copy-only: every source file has the same bytes and modification time afterwards, and no source folder gains or
//     loses an entry, after a backup, a refusal and a failure alike;
//   - bounded: the size cap (no copy, a marker), too little free space (no copy, no marker: tried again), the newest N
//     kept (a manual backup, the markers, a folder that is not a backup and anything outside the folder never touched),
//     a partial copy of a crash cleaned up;
//   - a failure while copying and a file that changes meanwhile leave no partial copy and no marker (tried again);
//   - the backup folder inside a save folder (saveDirectory "."): never copied into itself;
//   - off (new_build_backup.enabled false): nothing;
//   - a kiln-manage restore holding the folder's .lock (Rust's File::try_lock: flock here): nothing listed or copied, no
//     marker (tried again); an app id of 0 (a non-Steam shortcut's SteamAppId) names no Steam folder.
//   native/core/tests/test-save-backup.sh
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "../src/save_backup.h"
#include "../src/services/boot_gamedata.h"
#include "nlohmann/json.hpp"

namespace fs = std::filesystem;
using nlohmann::json;
using namespace kiln::save_backup;

static int failures = 0, checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        ++checks;                                                                \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)
#define CHECK_MSG(cond, msg)                                                                                   \
    do {                                                                                                       \
        ++checks;                                                                                              \
        if (!(cond)) {                                                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); \
            ++failures;                                                                                        \
        }                                                                                                      \
    } while (0)

// ---- scaffolding ----
static fs::path g_scratch;
static fs::path g_fixture;

static std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string sha(const std::string& text) { return kiln::boot_gd::hex_of(kiln::boot_gd::sha256(text)); }
static fs::path fresh(const std::string& name) {
    const fs::path d = g_scratch / name;
    fs::remove_all(d);
    fs::create_directories(d / "kiln");
    return d;
}

// Every entry under `dir` (links as links): relative path -> "dir", "link", or the file's bytes and modification time.
using Snapshot = std::map<std::string, std::string>;
static Snapshot snapshot(const fs::path& dir) {
    Snapshot s;
    std::error_code ec;
    if (!fs::exists(fs::symlink_status(dir, ec))) return s;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::none, ec), end; it != end; it.increment(ec)) {
        const std::string rel = it->path().lexically_relative(dir).generic_string();
        const auto st = fs::symlink_status(it->path(), ec);
        if (fs::is_symlink(st)) s[rel] = "link";
        else if (fs::is_directory(st)) s[rel] = "dir";
        else {
            const auto t = fs::last_write_time(it->path(), ec).time_since_epoch().count();
            s[rel] = read(it->path()) + "@" + std::to_string(t);
        }
    }
    return s;
}

struct Log {
    std::vector<std::pair<Level, std::string>> lines;
    bool has(const std::string& s) const {
        for (const auto& l : lines)
            if (l.second.find(s) != std::string::npos) return true;
        return false;
    }
    std::string all() const {
        std::string out;
        for (const auto& l : lines) out += l.second + "\n";
        return out;
    }
};

static const std::string kSha1 = std::string(60, 'a') + "0001";
static const std::string kSha2 = std::string(60, 'b') + "0002";
static const std::string kSha3 = std::string(60, 'c') + "0003";
static const std::string kSha4 = std::string(60, 'd') + "0004";

static Env env_for(const fs::path& game, const std::vector<Folder>& folders, const std::string& exe, Log* log, const char* side = "client") {
    Env e;
    e.root = game / "kiln" / "backups" / "new-build";
    e.side = side;
    e.exe_sha256 = exe;
    e.kiln = "0.2.0-test";
    e.folders = folders;
    if (log) e.log = [log](Level l, const std::string& s) { log->lines.emplace_back(l, s); };
    return e;
}

static std::time_t g_now = 1796385600;  // 2026-12-04T12:00:00Z
static std::time_t fake_now() { return g_now; }
static uint64_t g_fake_free = uint64_t{1} << 50;
static uint64_t fake_free(const fs::path&) { return g_fake_free; }
static int g_fail_at = -1;     // the copy hook throws at this file (0-based), -1 never
static int g_change_at = -1;   // ... appends to the file it is about to copy
static int g_copied = 0;
static void copy_hook(const fs::path& src) {
    const int n = g_copied++;
    if (n == g_fail_at) throw std::runtime_error("injected read failure");
    if (n == g_change_at) std::ofstream(src, std::ios::binary | std::ios::app) << "more";
}
static void reset_hooks() {
    g_fail_at = g_change_at = -1;
    g_copied = 0;
    g_fake_free = uint64_t{1} << 50;
}

static std::vector<std::string> labels(const std::vector<Folder>& fs_) {
    std::vector<std::string> out;
    for (const auto& f : fs_) out.push_back(f.label);
    return out;
}
static const Folder* find(const std::vector<Folder>& fs_, const std::string& label) {
    for (const auto& f : fs_)
        if (f.label == label) return &f;
    return nullptr;
}
static std::vector<fs::path> backups_in(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root, ec))
        if (fs::is_regular_file(e.path() / "backup.json")) out.push_back(e.path());
    std::sort(out.begin(), out.end());
    return out;
}
static std::set<std::string> keys(const json& j) {
    std::set<std::string> out;
    for (const auto& [k, v] : j.items()) out.insert(k);
    return out;
}

// A client's game folder with two Steam roots (the same account in both: the first root's counts), the local folders and
// Kiln's records, plus things a backup leaves out.
struct Client {
    fs::path game, steam1, steam2, saved;
    std::vector<Folder> folders;
};
static Client client_fixture(const std::string& name) {
    Client c;
    c.game = fresh(name);
    const fs::path base = g_scratch / (name + "-outside");
    fs::remove_all(base);
    c.steam1 = base / "steam1";
    c.steam2 = base / "steam2";
    c.saved = base / "Saved Games";
    put(c.steam1 / "userdata" / "111" / "1203620" / "remote" / "world0.ksd", "world zero of 111");
    put(c.steam1 / "userdata" / "111" / "1203620" / "remote" / "character0.ksd", "char of 111");
    put(c.steam1 / "userdata" / "111" / "1203620" / "remote" / "backup" / "world0.ksd-1", "the game's own rolling copy");
    put(c.steam1 / "userdata" / "111" / "1203620" / "remote" / ".world0.ksd.kiln-tmp", "a half-written copy");
    put(c.steam1 / "userdata" / "111" / "999" / "remote" / "other.sav", "another game's save");
    put(c.steam1 / "userdata" / "notanid" / "1203620" / "remote" / "x.ksd", "not an account");
    put(c.steam2 / "userdata" / "111" / "1203620" / "remote" / "world0.ksd", "the same account in a second root");
    put(c.steam2 / "userdata" / "222" / "1203620" / "remote" / "world1.ksd", "world one of 222");
    put(c.saved / "keen games" / "Enshrouded" / "default" / "world2.ksd", "a local world");
    put(c.saved / "keen games" / "Enshrouded" / "settings.json", "{}");
    put(c.game / "kiln" / "data" / "characters" / "c1.json", "character sidecar");
    put(c.game / "kiln" / "data" / "characters" / "sub" / "skip.json", "not walked (top only)");
    put(c.game / "kiln" / "data" / "worlds" / "0a1b2c3d" / "manifests" / "7.json", "gen 7");
    put(c.game / "kiln" / "data" / "worlds" / "0a1b2c3d" / "blobs" / "ab" / "abcd", "blob");
    put(c.game / "kiln" / "data" / "worldtables" / "worlds" / "0a1b2c3d.json", "materials");
    put(c.game / "kiln" / "data" / "kiln.terrain" / "w" / "witness.bin", "witness");
    put(c.game / "kiln" / "data" / "other" / "not-a-world-record.json", "left out");
#ifndef _WIN32
    put(base / "elsewhere.ksd", "outside, reached through a link");
    fs::create_symlink(base / "elsewhere.ksd", c.steam1 / "userdata" / "111" / "1203620" / "remote" / "linked.ksd");
    fs::create_directory_symlink(base, c.game / "kiln" / "data" / "worlds" / "linked-dir");
#endif
    c.folders = client_folders(c.game, {c.steam1, c.steam2}, "1203620", c.saved);
    return c;
}
static Snapshot client_sources(const Client& c) {
    Snapshot s;
    for (const auto& [k, v] : snapshot(c.steam1)) s["steam1/" + k] = v;
    for (const auto& [k, v] : snapshot(c.steam2)) s["steam2/" + k] = v;
    for (const auto& [k, v] : snapshot(c.saved)) s["saved/" + k] = v;
    for (const auto& [k, v] : snapshot(c.game / "kiln" / "data")) s["data/" + k] = v;
    return s;
}

// ---- tests ----
static void test_rel_and_time() {
    CHECK(rel_ok("world0.ksd"));
    CHECK(rel_ok("default/world2.ksd"));
    CHECK(!rel_ok(""));
    CHECK(!rel_ok("/abs"));
    CHECK(!rel_ok("a//b"));
    CHECK(!rel_ok("a/./b"));
    CHECK(!rel_ok("../up"));
    CHECK(!rel_ok("a\\b"));
    CHECK(!rel_ok("c:x"));
    CHECK(!rel_ok("dot."));
    CHECK(!rel_ok("space /x"));
    CHECK(!rel_ok(std::string("nul\0x", 5)));
    CHECK(stamp(1796385600) == "20261204T120000Z");
    CHECK(rfc3339(1796385600) == "2026-12-04T12:00:00Z");
    CHECK(rfc3339(0) == "1970-01-01T00:00:00Z");
}

static void test_folders() {
    const Client c = client_fixture("folders");
    const auto l = labels(c.folders);
    const std::vector<std::string> want{"steam-111", "steam-222", "local", "kiln-characters", "kiln-worlds", "kiln-worldtables", "kiln-terrain"};
    CHECK_MSG(l == want, [&] { std::string s; for (auto& x : l) s += x + " "; return s; }());
    CHECK(find(c.folders, "steam-111")->path == (c.steam1 / "userdata" / "111" / "1203620" / "remote").lexically_normal());
    CHECK(!find(c.folders, "steam-111")->recursive);
    CHECK(find(c.folders, "local")->recursive);
    CHECK(find(c.folders, "local")->path == (c.saved / "keen games" / "Enshrouded").lexically_normal());
    CHECK(!find(c.folders, "kiln-characters")->recursive);
    CHECK(find(c.folders, "kiln-worlds")->recursive);
    CHECK(!find(c.folders, "kiln-worldtables")->recursive);
    CHECK(find(c.folders, "kiln-terrain")->recursive);
    // the second local folder when it is there; no app id: no Steam folder; no saved games: no local folder
    put(c.saved / "Enshrouded" / "x.ksd", "second local");
    const auto more = labels(client_folders(c.game, {c.steam1}, "1203620", c.saved));
    CHECK((more == std::vector<std::string>{"steam-111", "local", "local2", "kiln-characters", "kiln-worlds", "kiln-worldtables", "kiln-terrain"}));
    const auto none = labels(client_folders(c.game, {c.steam1}, "", {}));
    CHECK((none == std::vector<std::string>{"kiln-characters", "kiln-worlds", "kiln-worldtables", "kiln-terrain"}));
    CHECK(labels(client_folders(c.game, {c.steam1}, "../1203620", {})) == none);  // an app id is digits only
    put(c.steam1 / "userdata" / "111" / "0" / "remote" / "shortcut.sav", "not the game's");
    CHECK(labels(client_folders(c.game, {c.steam1}, "0", {})) == none);  // 0: a non-Steam shortcut's, no app
    CHECK(labels(client_folders(c.game, {c.steam1}, "000", {})) == none);
    fs::remove_all(c.steam1 / "userdata" / "111" / "0");

    // a server: default savegame, a relative and an absolute saveDirectory; all five folders listed (a restore puts back
    // one deleted since), the Kiln ones only copied when there
    const fs::path s = fresh("server-folders");
    auto f = server_folders(s);
    CHECK((labels(f) == std::vector<std::string>{"savegame", "kiln-worlds", "kiln-worldtables", "kiln-build-regions", "kiln-terrain"}));
    CHECK(f[0].path == (s / "savegame").lexically_normal() && f[0].recursive);
    CHECK(f[3].path == (s / "kiln" / "data" / "kiln.build" / "regions").lexically_normal() && !f[3].recursive);
    put(s / "enshrouded_server.json", R"({"saveDirectory": "./saves/main"})");
    CHECK(server_folders(s)[0].path == (s / "saves" / "main").lexically_normal());
    const fs::path abs = g_scratch / "abs-saves";
    put(s / "enshrouded_server.json", json{{"saveDirectory", abs.string()}}.dump());
    CHECK(server_folders(s)[0].path == abs.lexically_normal());
    put(s / "enshrouded_server.json", "{ not json");
    CHECK(server_folders(s)[0].path == (s / "savegame").lexically_normal());
}

static void test_first_start_copies_once() {
    reset_hooks();
    const Client c = client_fixture("first");
    const Snapshot before = client_sources(c);
    Log log;
    Env e = env_for(c.game, c.folders, kSha1, &log);
    const Result r = run(e);
    CHECK_MSG(r.outcome == Outcome::Made, log.all() + r.why);
    const auto made = backups_in(e.root);
    CHECK(made.size() == 1);
    if (made.size() != 1) return;
    CHECK(r.folder == made[0]);
    CHECK(made[0].filename() == "20261204T120000Z-aaaaaaaaaaaa");
    CHECK_MSG(client_sources(c) == before, "a source changed");

    // the manifest: kiln-manage's format, the fixture's keys
    const json m = json::parse(read(made[0] / "backup.json"));
    const json fx = json::parse(read(g_fixture / "client" / "20261204T120000Z-1a2b3c4d5e6f" / "backup.json"));
    CHECK_MSG(keys(m) == keys(fx), m.dump());
    CHECK(m["format"] == 1 && m["gameId"] == "client" && m["id"] == "20261204T120000Z-aaaaaaaaaaaa");
    CHECK(m["created"] == "2026-12-04T12:00:00Z" && m["reason"] == "launch" && m["newBuild"] == kSha1);
    CHECK(m["profileId"].is_null() && m["fingerprint"].is_null() && m["note"].is_null());
    std::map<std::string, std::string> want{
        {"steam-111/world0.ksd", "world zero of 111"},
        {"steam-111/character0.ksd", "char of 111"},
        {"steam-222/world1.ksd", "world one of 222"},
        {"local/default/world2.ksd", "a local world"},
        {"local/settings.json", "{}"},
        {"kiln-characters/c1.json", "character sidecar"},
        {"kiln-worlds/0a1b2c3d/manifests/7.json", "gen 7"},
        {"kiln-worlds/0a1b2c3d/blobs/ab/abcd", "blob"},
        {"kiln-worldtables/0a1b2c3d.json", "materials"},
        {"kiln-terrain/w/witness.bin", "witness"},
    };
    uint64_t bytes = 0;
    std::map<std::string, std::string> got;
    for (const auto& en : m["entries"]) {
        CHECK_MSG(keys(en) == keys(fx["entries"][0]), en.dump());
        const std::string key = en["dir"].get<std::string>() + "/" + en["rel"].get<std::string>();
        const std::string text = read(made[0] / en["dir"].get<std::string>() / en["rel"].get<std::string>());
        got[key] = text;
        CHECK_MSG(en["size"] == text.size() && en["sha256"] == sha(text), key);
        CHECK_MSG(rel_ok(en["rel"].get<std::string>()), key);
        bytes += text.size();
    }
    CHECK_MSG(got == want, m["entries"].dump());
    CHECK(m["files"] == want.size() && m["bytes"] == bytes);
    CHECK(r.files == want.size() && r.bytes == bytes);
    // entries sorted by folder order, then path (a stable manifest)
    CHECK(m["entries"][0]["dir"] == "steam-111");
    // the marker
    const json mk = json::parse(read(e.root / "builds" / (kSha1 + ".json")));
    CHECK(mk["format"] == 1 && mk["build"] == kSha1 && mk["side"] == "client" && mk["outcome"] == "made");
    CHECK(mk["backup"] == "20261204T120000Z-aaaaaaaaaaaa" && mk["kiln"] == "0.2.0-test");
    CHECK(log.has("20261204T120000Z-aaaaaaaaaaaa") && log.has("10 files"));
    CHECK(!fs::exists(made[0] / "steam-111" / "backup"));
    CHECK(!fs::exists(made[0] / "kiln-characters" / "sub"));

    // the next start of this build: nothing copied, the backup named
    g_now += 60;
    Log again;
    e.log = [&again](Level l, const std::string& s) { again.lines.emplace_back(l, s); };
    const Result r2 = run(e);
    CHECK(r2.outcome == Outcome::Done);
    CHECK(r2.folder == made[0]);
    CHECK(backups_in(e.root).size() == 1);
    CHECK(client_sources(c) == before);
}

static void test_keep_newest() {
    reset_hooks();
    const Client c = client_fixture("keep");
    Env e = env_for(c.game, c.folders, kSha1, nullptr);
    e.options.keep = 2;
    // things in the folder that are not its automatic backups, and one outside it
    put(e.root / "20200101T000000Z" / "backup.json", json{{"format", 1}, {"id", "20200101T000000Z"}, {"created", "2020-01-01T00:00:00Z"},
                                                          {"reason", "manual"}, {"entries", json::array()}}.dump());
    put(e.root / "notes" / "readme.txt", "the player's own folder");
    put(e.root / ".20200101T000000Z-x.partial" / "steam-111" / "world0.ksd", "a crash's partial copy");
    put(c.game / "kiln" / "backups" / "20261101-120000-before" / "backup.json", R"({"format":1,"name":"before"})");  // Kiln.Saves'
    const Snapshot outside = snapshot(c.game / "kiln" / "backups" / "20261101-120000-before");
    const Snapshot before = client_sources(c);
    std::vector<std::string> ids;
    for (const std::string& exe : {kSha1, kSha2, kSha3}) {
        g_now += 3600;
        e.exe_sha256 = exe;
        const Result r = run(e);
        CHECK(r.outcome == Outcome::Made);
        ids.push_back(r.folder.filename().string());
    }
    const auto left = backups_in(e.root);
    std::set<std::string> names;
    for (const auto& p : left) names.insert(p.filename().string());
    CHECK_MSG((names == std::set<std::string>{"20200101T000000Z", ids[1], ids[2]}), [&] { std::string s; for (auto& x : names) s += x + " "; return s; }());
    CHECK(fs::exists(e.root / "notes" / "readme.txt"));
    CHECK(!fs::exists(e.root / ".20200101T000000Z-x.partial"));
    for (const std::string& exe : {kSha1, kSha2, kSha3}) CHECK(fs::exists(e.root / "builds" / (exe + ".json")));
    CHECK(snapshot(c.game / "kiln" / "backups" / "20261101-120000-before") == outside);
    CHECK(client_sources(c) == before);
    // the oldest's build stays backed up once: its marker is kept, so its next start copies nothing
    e.exe_sha256 = kSha1;
    CHECK(run(e).outcome == Outcome::Done);
}

static void test_too_big_and_no_room() {
    reset_hooks();
    const Client c = client_fixture("bounds");
    const Snapshot before = client_sources(c);
    Log log;
    Env e = env_for(c.game, c.folders, kSha1, &log);
    e.options.max_bytes = 20;
    Result r = run(e);
    CHECK(r.outcome == Outcome::TooBig);
    CHECK(backups_in(e.root).empty());
    CHECK(r.bytes > 20 && r.files == 10);
    CHECK(log.has("max_mib"));
    CHECK(json::parse(read(e.root / "builds" / (kSha1 + ".json")))["outcome"] == "too-big");
    CHECK(run(e).outcome == Outcome::Done);  // said once; deleting the marker tries again

    e.exe_sha256 = kSha2;
    e.options.max_bytes = uint64_t{1} << 40;
    g_fake_free = 100;  // the copy plus 2 GiB must stay free
    r = run(e);
    CHECK(r.outcome == Outcome::NoRoom);
    CHECK(backups_in(e.root).empty());
    CHECK(!fs::exists(e.root / "builds" / (kSha2 + ".json")));
    CHECK(log.has("free"));
    g_fake_free = uint64_t{1} << 50;
    g_now += 10;
    CHECK(run(e).outcome == Outcome::Made);  // the next start tries again
    CHECK(client_sources(c) == before);
}

static void test_nothing_and_off() {
    reset_hooks();
    const fs::path game = fresh("empty");
    Env e = env_for(game, client_folders(game, {}, "1203620", {}), kSha1, nullptr);
    CHECK(run(e).outcome == Outcome::Nothing);
    CHECK(backups_in(e.root).empty());
    CHECK(json::parse(read(e.root / "builds" / (kSha1 + ".json")))["outcome"] == "nothing");
    CHECK(run(e).outcome == Outcome::Done);

    const Client c = client_fixture("off");
    Env off = env_for(c.game, c.folders, kSha1, nullptr);
    off.options.enabled = false;
    CHECK(run(off).outcome == Outcome::Off);
    CHECK(!fs::exists(off.root));
    // a bad exe hash names no marker: refused, nothing written
    Env bad = env_for(c.game, c.folders, "../../x", nullptr);
    CHECK(run(bad).outcome == Outcome::Failed);
    CHECK(!fs::exists(bad.root));
}

static void test_failures_leave_nothing() {
    const Client c = client_fixture("fail");
    const Snapshot before = client_sources(c);
    Log log;
    Env e = env_for(c.game, c.folders, kSha1, &log);
    reset_hooks();
    g_fail_at = 3;
    Result r = run(e);
    CHECK(r.outcome == Outcome::Failed);
    CHECK_MSG(r.why.find("injected read failure") != std::string::npos, r.why);
    CHECK(backups_in(e.root).empty());
    CHECK(!fs::exists(e.root / "builds" / (kSha1 + ".json")));
    {
        std::error_code ec;
        for (const auto& d : fs::directory_iterator(e.root, ec))
            CHECK_MSG(d.path().filename() == "builds" || d.path().filename() == ".lock", d.path().string());
    }
    CHECK(client_sources(c) == before);

    // a file that changes while it is copied: its size is not the one listed
    reset_hooks();
    g_change_at = 0;
    g_now += 10;
    r = run(e);
    CHECK(r.outcome == Outcome::Failed);
    CHECK_MSG(r.why.find("changed while") != std::string::npos, r.why);
    CHECK(backups_in(e.root).empty());
    CHECK(!fs::exists(e.root / "builds" / (kSha1 + ".json")));

    // a source path kiln-manage's restore would refuse: refused here too, before any copy
    reset_hooks();
    g_now += 10;
    std::vector<Folder> f = c.folders;
    const fs::path odd = g_scratch / "odd-names";
    put(odd / "trailing." , "x");
    f.push_back({"odd", odd, true});
    Env e2 = env_for(c.game, f, kSha1, nullptr);
    r = run(e2);
#ifndef _WIN32
    CHECK(r.outcome == Outcome::Failed);
    CHECK(backups_in(e.root).empty());
#endif
    // then a clean start makes it
    reset_hooks();
    g_now += 10;
    CHECK(run(e).outcome == Outcome::Made);
}

static void test_backup_folder_inside_a_save_folder() {
    reset_hooks();
    const fs::path game = fresh("inside");
    put(game / "enshrouded_server.json", R"({"saveDirectory": "."})");
    put(game / "3ad85aea", "the world");
    Env e = env_for(game, server_folders(game), kSha1, nullptr, "server");
    put(e.root / "old" / "backup.json", "{}");  // already in the backup folder: never copied
    Result r = run(e);
    CHECK(r.outcome == Outcome::Made);
    const json m = json::parse(read(r.folder / "backup.json"));
    bool saw_world = false;
    for (const auto& en : m["entries"]) {
        const std::string rel = en["rel"].get<std::string>();
        CHECK_MSG(rel.rfind("kiln/backups", 0) != 0, rel);
        saw_world = saw_world || (en["dir"] == "savegame" && rel == "3ad85aea");
    }
    CHECK(saw_world);
    CHECK(m["gameId"] == "server");
    // a second build later: the first backup is not copied into the second
    g_now += 10;
    e.exe_sha256 = kSha2;
    r = run(e);
    CHECK(r.outcome == Outcome::Made);
    const json m2 = json::parse(read(r.folder / "backup.json"));
    for (const auto& en : m2["entries"]) CHECK(en["rel"].get<std::string>().rfind("kiln/backups", 0) != 0);
}

// A launcher restore of these saves (kiln-manage holds <root>/.lock with Rust's File::try_lock, flock on Linux): a start
// meanwhile copies nothing and marks nothing; the next one makes the backup.
static void test_restore_lock() {
#ifndef _WIN32
    reset_hooks();
    const Client c = client_fixture("lock");
    const Snapshot before = client_sources(c);
    Log log;
    Env e = env_for(c.game, c.folders, kSha1, &log);
    fs::create_directories(e.root);
    const int held = ::open((e.root / ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    CHECK(held >= 0 && ::flock(held, LOCK_EX | LOCK_NB) == 0);
    Result r = run(e);
    CHECK_MSG(r.outcome == Outcome::Failed, log.all());
    CHECK_MSG(r.why.find("restoring") != std::string::npos, r.why);
    CHECK(g_copied == 0);
    CHECK(backups_in(e.root).empty());
    CHECK(!fs::exists(e.root / "builds" / (kSha1 + ".json")));
    CHECK(client_sources(c) == before);
    ::close(held);
    g_now += 10;
    r = run(e);
    CHECK(r.outcome == Outcome::Made);
    // the lock is let go once the backup is made: a restore can take it again
    const int again = ::open((e.root / ".lock").c_str(), O_RDWR | O_CLOEXEC);
    CHECK(again >= 0 && ::flock(again, LOCK_EX | LOCK_NB) == 0);
    if (again >= 0) ::close(again);
#endif
}

int main() {
    g_free_bytes_hook = &fake_free;
    g_now_hook = &fake_now;
    g_copy_hook = &copy_hook;
    const char* dir = std::getenv("KILN_SAVE_BACKUP_SCRATCH");
    g_scratch = dir && *dir ? fs::path(dir) : fs::temp_directory_path() / "kiln-save-backup-test";
    const char* fx = std::getenv("KILN_SAVE_BACKUP_FIXTURE");
    g_fixture = fx && *fx ? fs::path(fx) : fs::path("schema/fixtures/save-backup");
    fs::remove_all(g_scratch);
    fs::create_directories(g_scratch);

    test_rel_and_time();
    test_folders();
    test_first_start_copies_once();
    test_keep_newest();
    test_too_big_and_no_room();
    test_nothing_and_off();
    test_failures_leave_nothing();
    test_backup_folder_inside_a_save_folder();
    test_restore_lock();

    std::printf("save_backup_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
