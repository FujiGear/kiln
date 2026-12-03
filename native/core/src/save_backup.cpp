// SPDX-License-Identifier: MIT
// kiln.save_backup: the save backup at the first start of a game build Kiln has no verified record of (save_backup.h).
// gate: exempt process plumbing (copies save files on disk before any hook; reads no game memory)
#include "save_backup.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cerrno>
#endif

#include "nlohmann/json.hpp"
#include "services/boot_gamedata.h"  // the portable SHA-256 (Sha256, file_sha256, lower_hex)

namespace kiln::save_backup {

uint64_t (*g_free_bytes_hook)(const std::filesystem::path& dir) = nullptr;
std::time_t (*g_now_hook)() = nullptr;
void (*g_copy_hook)(const std::filesystem::path& source) = nullptr;

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* kBuilds = "builds";  // <root>/builds/<exe sha256>.json: the markers

fs::path p8(std::string_view s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8(const std::u8string& s) { return std::string(reinterpret_cast<const char*>(s.data()), s.size()); }
std::string native8(const fs::path& p) { return u8(p.u8string()); }  // as the OS writes it (the manifest's "source")

std::time_t now() { return g_now_hook ? g_now_hook() : std::time(nullptr); }

std::tm utc_tm(std::time_t t) {
    std::tm g{};
#ifdef _WIN32
    gmtime_s(&g, &t);
#else
    gmtime_r(&t, &g);
#endif
    return g;
}

// A real folder or file: a link is neither (never followed below a save folder, as kiln-manage's walk).
bool real_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(p, ec));
}
bool real_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(p, ec));
}
bool followed_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}
bool ends_with(std::string_view s, std::string_view e) { return s.size() >= e.size() && s.substr(s.size() - e.size()) == e; }
bool all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string size_text(uint64_t n) {
    char b[48];
    if (n >= (uint64_t{1} << 30)) std::snprintf(b, sizeof b, "%.2f GiB", n / 1073741824.0);
    else std::snprintf(b, sizeof b, "%.1f MiB", n / 1048576.0);
    return b;
}

uint64_t free_bytes(fs::path dir) {
    while (!dir.empty() && !followed_dir(dir) && dir.has_parent_path() && dir.parent_path() != dir) dir = dir.parent_path();
    if (g_free_bytes_hook) return g_free_bytes_hook(dir);
#ifdef _WIN32
    ULARGE_INTEGER avail{}, total{}, all{};
    return GetDiskFreeSpaceExW(dir.c_str(), &avail, &total, &all) ? avail.QuadPart : UINT64_MAX;
#else
    struct statvfs v{};
    return ::statvfs(dir.c_str(), &v) == 0 ? static_cast<uint64_t>(v.f_bavail) * v.f_frsize : UINT64_MAX;
#endif
}

// <root>/.lock, the lock a kiln-manage restore of these saves holds (crates/kiln-manage saves.rs new_build_lock, and
// restore_server_new_build): Rust's File::try_lock, the whole file exclusively (LockFileEx over every byte on Windows,
// flock elsewhere). Held here from before the saves are listed until the backup is made; busy: a restore runs.
class FolderLock {
public:
    enum class State { Held, Busy, Unavailable };
    explicit FolderLock(const fs::path& file) {
#ifdef _WIN32
        h_ = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) return;
        OVERLAPPED ov{};
        if (LockFileEx(h_, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, MAXDWORD, &ov)) {
            state_ = State::Held;
            return;
        }
        const DWORD e = GetLastError();
        if (e == ERROR_LOCK_VIOLATION || e == ERROR_IO_PENDING) state_ = State::Busy;
        CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
#else
        fd_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd_ < 0) return;
        if (::flock(fd_, LOCK_EX | LOCK_NB) == 0) {
            state_ = State::Held;
            return;
        }
        if (errno == EWOULDBLOCK) state_ = State::Busy;
        ::close(fd_);
        fd_ = -1;
#endif
    }
    ~FolderLock() {
#ifdef _WIN32
        if (h_ == INVALID_HANDLE_VALUE) return;
        OVERLAPPED ov{};
        UnlockFileEx(h_, 0, MAXDWORD, MAXDWORD, &ov);
        CloseHandle(h_);
#else
        if (fd_ >= 0) ::close(fd_);
#endif
    }
    FolderLock(const FolderLock&) = delete;
    FolderLock& operator=(const FolderLock&) = delete;
    State state() const { return state_; }

private:
    State state_ = State::Unavailable;
#ifdef _WIN32
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

bool same_place(const fs::path& a, const fs::path& b) {
    if (a.lexically_normal() == b.lexically_normal()) return true;
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

struct File {
    std::string label, rel;
    fs::path src;
    uint64_t size = 0;
};

// The regular files of one folder (kiln-manage saves.rs walk): no link, no "*.kiln-tmp" or "*.kiln-editor-lock",
// sub folders only when recursive, and never the backup folder itself (a save folder that holds it). False with `why`.
// Stops once `out` holds more than `most` files (a saveDirectory naming a whole disk is refused as too big, not walked).
bool walk(const fs::path& dir, const std::string& prefix, bool recursive, const fs::path& skip, size_t most,
          std::vector<std::pair<std::string, fs::path>>& out, std::string* why) {
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) return true;
        return *why = native8(dir) + " cannot be read (" + ec.message() + ")", false;
    }
    for (const fs::directory_iterator end{}; it != end && out.size() <= most; it.increment(ec)) {
        if (ec) return *why = native8(dir) + " cannot be read (" + ec.message() + ")", false;
        const fs::path p = it->path();
        const std::string name = u8(p.filename().u8string());
        const std::string rel = prefix.empty() ? name : prefix + "/" + name;
        const auto st = fs::symlink_status(p, ec);
        if (ec) return *why = native8(p) + " cannot be read (" + ec.message() + ")", false;
        if (fs::is_regular_file(st)) {
            if (!ends_with(name, ".kiln-tmp") && !ends_with(name, ".kiln-editor-lock")) out.emplace_back(rel, p);
        } else if (fs::is_directory(st) && recursive && !same_place(p, skip)) {
            if (!walk(p, rel, true, skip, most, out, why)) return false;
        }
    }
    return true;
}

bool list_files(const Env& env, std::vector<File>* files, uint64_t* bytes, std::string* why) {
    for (const Folder& f : env.folders) {
        if (!rel_ok(f.label) || f.label.find('/') != std::string::npos) return *why = "\"" + f.label + "\" is not a folder label", false;
        if (!followed_dir(f.path)) continue;
        if (same_place(f.path, env.root)) continue;
        std::vector<std::pair<std::string, fs::path>> found;
        if (!walk(f.path, "", f.recursive, env.root, kMaxFiles - files->size(), found, why)) return false;
        std::sort(found.begin(), found.end());
        for (auto& [rel, src] : found) {
            if (!rel_ok(rel))
                return *why = native8(src) + ": a file name the launcher's restore refuses (\"" + rel + "\"); rename or move it", false;
            std::error_code ec;
            const uintmax_t size = fs::file_size(src, ec);
            if (ec) return *why = native8(src) + " cannot be read (" + ec.message() + ")", false;
            files->push_back({f.label, rel, src, static_cast<uint64_t>(size)});
            *bytes += size;
            if (files->size() > kMaxFiles) return true;
        }
    }
    return true;
}

// Copies `src` to `dst` (a new file), hashing what it reads; then reads the copy back. The source is opened for reading
// only. False with `why`: it could not be read or written, its size is not the one listed (it changed meanwhile), or the
// copy on the disk is not what was read.
bool copy_one(const fs::path& src, const fs::path& dst, uint64_t listed, std::string* sha256, std::string* why) {
    if (g_copy_hook) g_copy_hook(src);
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) return *why = native8(dst.parent_path()) + " cannot be created (" + ec.message() + ")", false;
    std::ifstream in(src, std::ios::binary);
    if (!in) return *why = native8(src) + " cannot be opened for reading", false;
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (!out) return *why = native8(dst) + " cannot be written", false;
    boot_gd::Sha256 h;
    std::string block(1u << 20, '\0');
    uint64_t n = 0;
    while (in) {
        in.read(block.data(), static_cast<std::streamsize>(block.size()));
        const auto got = in.gcount();
        if (got <= 0) continue;
        h.update(block.data(), static_cast<size_t>(got));
        if (!out.write(block.data(), got)) return *why = native8(dst) + " cannot be written (the disk is full?)", false;
        n += static_cast<uint64_t>(got);
    }
    if (in.bad()) return *why = native8(src) + " could not be read to its end", false;
    out.close();
    if (!out) return *why = native8(dst) + " cannot be written (the disk is full?)", false;
    if (n != listed) return *why = native8(src) + " changed while it was copied", false;
    *sha256 = boot_gd::hex_of(h.final());
    if (boot_gd::file_sha256(dst) != *sha256) return *why = native8(dst) + " differs from " + native8(src) + " after the copy", false;
    return true;
}

bool write_text(const fs::path& file, const std::string& text, std::string* why) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.parent_path() / (u8(file.filename().u8string()) + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out || !(out << text) || (out.close(), !out)) {
            fs::remove(tmp, ec);
            return *why = native8(file) + " cannot be written", false;
        }
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return *why = native8(file) + " cannot be written (" + ec.message() + ")", false;
    }
    return true;
}

fs::path marker_of(const Env& env) { return env.root / kBuilds / (env.exe_sha256 + ".json"); }

bool write_marker(const Env& env, Outcome o, const std::string& backup, uint64_t files, uint64_t bytes, std::string* why) {
    const json m{{"format", kFormat},
                 {"build", env.exe_sha256},
                 {"side", env.side},
                 {"outcome", outcome_name(o)},
                 {"backup", backup.empty() ? json(nullptr) : json(backup)},
                 {"files", files},
                 {"bytes", bytes},
                 {"maxBytes", env.options.max_bytes},
                 {"written", rfc3339(now())},
                 {"kiln", env.kiln}};
    return write_text(marker_of(env), m.dump(2) + "\n", why);
}

// A crash's partial copies (.<id>.partial): copies of this folder's own, never anything of a save.
void remove_partials(const Env& env) {
    std::error_code ec;
    for (fs::directory_iterator it(env.root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = u8(it->path().filename().u8string());
        if (name.size() > 9 && name[0] == '.' && ends_with(name, ".partial") && real_dir(it->path())) {
            std::error_code e2;
            fs::remove_all(it->path(), e2);
        }
    }
}

// Keeps the newest `keep` automatic backups of the folder (kiln-manage saves.rs prune_in: every reason but manual, the
// one just made always kept). Only a real folder whose backup.json is kiln-manage's format is ever removed; a manual
// backup, the markers and anything else stay. Returns what could not be removed (empty: all well).
std::string prune(const Env& env, const std::string& made) {
    struct B {
        std::string created, id;
        fs::path dir;
    };
    std::vector<B> autos;
    std::error_code ec;
    for (fs::directory_iterator it(env.root, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path d = it->path();
        const std::string name = u8(d.filename().u8string());
        if (name.empty() || name[0] == '.' || name == kBuilds || !real_dir(d) || !real_file(d / "backup.json")) continue;
        std::ifstream in(d / "backup.json", std::ios::binary);
        const json m = json::parse(in, nullptr, false);
        if (!m.is_object() || m.value("format", 0) != kFormat || !m.contains("id") || !m["id"].is_string() || m["id"] != name ||
            !m.contains("reason") || !m["reason"].is_string() || m["reason"] == "manual" || !m.contains("created") || !m["created"].is_string())
            continue;
        autos.push_back({m["created"].get<std::string>(), name, d});
    }
    std::sort(autos.begin(), autos.end(), [](const B& a, const B& b) { return std::tie(a.created, a.id) > std::tie(b.created, b.id); });
    size_t kept = std::count_if(autos.begin(), autos.end(), [&](const B& b) { return b.id == made; });
    std::string failed;
    for (const B& b : autos) {
        if (b.id == made) continue;
        if (kept < env.options.keep) {
            ++kept;
            continue;
        }
        std::error_code e2;
        fs::remove_all(b.dir, e2);
        if (e2) failed += (failed.empty() ? "" : ", ") + native8(b.dir) + " (" + e2.message() + ")";
    }
    return failed;
}

// Kiln's records of the worlds under <game>/kiln/data (kiln-manage kiln_world_dirs, server_backup_dirs).
std::vector<Folder> kiln_world_folders(const fs::path& game) {
    const fs::path data = game / "kiln" / "data";
    return {{"kiln-worlds", (data / "worlds").lexically_normal(), true},
            {"kiln-worldtables", (data / "worldtables" / "worlds").lexically_normal(), false},
            {"kiln-build-regions", (data / "kiln.build" / "regions").lexically_normal(), false},
            {"kiln-terrain", (data / "kiln.terrain").lexically_normal(), true}};
}

void say(const Env& env, Level l, const std::string& line) {
    if (env.log) env.log(l, "save backup: " + line);
}

Result run_inner(const Env& env) {
    Result r;
    const std::string build = env.exe_sha256.substr(0, 12);
    const std::string first = "the first start of game build " + build + " (Kiln has no verified record of it)";
    if (!env.options.enabled) {
        r.outcome = Outcome::Off;
        say(env, Level::Info, first + ": not backed up, kiln.json new_build_backup.enabled is false");
        return r;
    }
    if (!boot_gd::lower_hex(env.exe_sha256, 64)) {
        r.outcome = Outcome::Failed;
        r.why = "the game executable's SHA-256 is not known";
        say(env, Level::Error, "not made: " + r.why);
        return r;
    }
    // this build's first start was already handled
    if (real_file(marker_of(env))) {
        r.outcome = Outcome::Done;
        std::ifstream in(marker_of(env), std::ios::binary);
        const json m = json::parse(in, nullptr, false);
        std::string what = "its first start was handled before";
        if (m.is_object() && m.contains("backup") && m["backup"].is_string() && rel_ok(m["backup"].get<std::string>()) &&
            m["backup"].get<std::string>().find('/') == std::string::npos) {
            r.folder = env.root / p8(m["backup"].get<std::string>());
            what = "backed up at its first start in " + native8(r.folder);
        } else if (m.is_object() && m.contains("outcome") && m["outcome"].is_string()) {
            what = "its first start made no backup (" + m["outcome"].get<std::string>() + ")";
        }
        say(env, Level::Info, "game build " + build + ": " + what + "; delete " + native8(marker_of(env)) + " to back up again");
        return r;
    }
    // kiln-manage restores these saves under <root>/.lock: none starts while this start lists and copies them, and none
    // runs now (a game started while the launcher restores a backup is backed up at its next start). A folder this start
    // cannot lock is one it cannot write either: the copy below says why.
    std::error_code ec;
    fs::create_directories(env.root, ec);
    const FolderLock lock(env.root / ".lock");
    if (lock.state() == FolderLock::State::Busy) {
        r.outcome = Outcome::Failed;
        r.why = "the launcher is restoring a backup of these saves (it holds " + native8(env.root / ".lock") + ")";
        say(env, Level::Error, first + ": not backed up, " + r.why + "; nothing in your save folders was changed; the next start tries again");
        return r;
    }
    std::vector<File> files;
    uint64_t bytes = 0;
    std::string why;
    if (!list_files(env, &files, &bytes, &why)) {
        r.outcome = Outcome::Failed;
        r.why = why;
        say(env, Level::Error, first + ": not backed up, " + why + "; nothing in your save folders was changed; the next start tries again");
        return r;
    }
    r.files = files.size();
    r.bytes = bytes;
    if (files.empty()) {
        r.outcome = Outcome::Nothing;
        if (!write_marker(env, r.outcome, {}, 0, 0, &why)) say(env, Level::Warn, why);
        say(env, Level::Info, first + ": no save file and no Kiln world record yet, nothing to back up");
        return r;
    }
    if (files.size() > kMaxFiles || bytes > env.options.max_bytes) {
        r.outcome = Outcome::TooBig;
        r.why = files.size() > kMaxFiles ? "more than " + std::to_string(kMaxFiles) + " files"
                                         : size_text(bytes) + ", more than kiln.json new_build_backup.max_mib (" +
                                               std::to_string(env.options.max_bytes >> 20) + " MiB)";
        if (!write_marker(env, r.outcome, {}, r.files, r.bytes, &why)) say(env, Level::Warn, why);
        say(env, Level::Warn, first + ": NOT backed up: the saves and Kiln's world records are " + r.why +
                                  ". Back them up yourself before you load a world, or raise the limit and delete " +
                                  native8(marker_of(env)) + " so the next start backs them up");
        return r;
    }
    const uint64_t free = free_bytes(env.root);
    if (free != UINT64_MAX && free < bytes + kFreeHeadroom) {
        r.outcome = Outcome::NoRoom;
        r.why = size_text(free) + " free on the disk of " + native8(env.root) + "; the backup needs " + size_text(bytes) +
                " and leaves 2 GiB free for the game's own saves";
        say(env, Level::Warn, first + ": NOT backed up: " + r.why + ". Make room; the next start tries again");
        return r;
    }

    fs::create_directories(env.root, ec);
    if (ec) {
        r.outcome = Outcome::Failed;
        r.why = native8(env.root) + " cannot be created (" + ec.message() + ")";
        say(env, Level::Error, first + ": not backed up, " + r.why + "; the next start tries again");
        return r;
    }
    remove_partials(env);
    const std::time_t t = now();
    std::string id = stamp(t) + "-" + build;
    for (int n = 2; fs::exists(fs::symlink_status(env.root / id, ec)); ++n) id = stamp(t) + "-" + build + "-" + std::to_string(n);
    const fs::path partial = env.root / ("." + id + ".partial");
    fs::remove_all(partial, ec);
    json entries = json::array();
    const auto fail = [&](const std::string& reason) {
        std::error_code e2;
        fs::remove_all(partial, e2);
        r.outcome = Outcome::Failed;
        r.why = reason;
        say(env, Level::Error, first + ": not backed up, " + reason + "; nothing in your save folders was changed; the next start tries again");
        return r;
    };
    for (const File& f : files) {
        std::string sha;
        try {
            if (!copy_one(f.src, partial / p8(f.label) / p8(f.rel), f.size, &sha, &why)) return fail(why);
        } catch (const std::exception& e) {
            return fail(native8(f.src) + ": " + e.what());
        }
        entries.push_back({{"dir", f.label}, {"rel", f.rel}, {"source", native8(f.src)}, {"size", f.size}, {"sha256", sha}});
    }
    const json manifest{{"format", kFormat},      {"gameId", env.side},         {"id", id},           {"created", rfc3339(t)},
                        {"reason", "launch"},     {"profileId", nullptr},       {"fingerprint", nullptr}, {"note", nullptr},
                        {"files", files.size()},  {"bytes", bytes},             {"newBuild", env.exe_sha256}, {"entries", entries}};
    if (!write_text(partial / "backup.json", manifest.dump(2) + "\n", &why)) return fail(why);
    r.folder = env.root / id;
    fs::rename(partial, r.folder, ec);
    if (ec) return fail(native8(r.folder) + " cannot be written (" + ec.message() + ")");
    r.outcome = Outcome::Made;
    if (!write_marker(env, r.outcome, id, r.files, r.bytes, &why))
        say(env, Level::Warn, why + " (the backup is made; the next start of this build backs up again)");
    say(env, Level::Info, first + ": copied " + std::to_string(r.files) + " files (" + size_text(bytes) +
                              ") of the saves and Kiln's world records to " + native8(r.folder) +
                              " before any hook; the launcher's Backups list has it (\"before a new game version\")");
    const std::string left = prune(env, id);
    if (!left.empty()) say(env, Level::Warn, "older backups past the newest " + std::to_string(env.options.keep) + " could not be deleted: " + left);
    return r;
}

}  // namespace

const char* outcome_name(Outcome o) {
    switch (o) {
        case Outcome::Off: return "off";
        case Outcome::Done: return "done";
        case Outcome::Nothing: return "nothing";
        case Outcome::Made: return "made";
        case Outcome::TooBig: return "too-big";
        case Outcome::NoRoom: return "no-room";
        case Outcome::Failed: return "failed";
    }
    return "failed";
}

bool rel_ok(const std::string& rel) {
    if (rel.empty() || rel.find_first_of(std::string_view("\\:\0", 3)) != std::string::npos) return false;
    size_t at = 0;
    while (true) {
        const size_t slash = rel.find('/', at);
        const std::string_view seg = std::string_view(rel).substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        if (seg.empty() || seg == "." || seg == ".." || seg.back() == '.' || seg.back() == ' ') return false;
        if (slash == std::string::npos) return true;
        at = slash + 1;
    }
}

std::string stamp(std::time_t t) {
    const std::tm g = utc_tm(t);
    char b[32];
    std::snprintf(b, sizeof b, "%04d%02d%02dT%02d%02d%02dZ", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
    return b;
}

std::string rfc3339(std::time_t t) {
    const std::tm g = utc_tm(t);
    char b[32];
    std::snprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02dZ", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
    return b;
}

Result run(const Env& env) {
    try {
        return run_inner(env);
    } catch (const std::exception& e) {
        Result r;
        r.outcome = Outcome::Failed;
        r.why = e.what();
        say(env, Level::Error, std::string("not made: ") + e.what() + "; the next start tries again");
        return r;
    } catch (...) {
        Result r;
        r.outcome = Outcome::Failed;
        r.why = "an unexpected error";
        return r;
    }
}

std::vector<Folder> server_folders(const std::filesystem::path& game) {
    fs::path save = game / "savegame";
    std::ifstream in(game / "enshrouded_server.json", std::ios::binary);
    if (in) {
        const json cfg = json::parse(in, nullptr, false);
        if (cfg.is_object() && cfg.contains("saveDirectory") && cfg["saveDirectory"].is_string()) {
            const fs::path d = p8(cfg["saveDirectory"].get<std::string>());
            save = d.is_absolute() ? d : game / d;
        }
    }
    std::vector<Folder> out{{"savegame", save.lexically_normal(), true}};
    for (Folder& f : kiln_world_folders(game)) out.push_back(std::move(f));
    return out;
}

std::vector<Folder> client_folders(const std::filesystem::path& game, const std::vector<std::filesystem::path>& steam_roots,
                                   const std::string& app_id, const std::filesystem::path& saved_games) {
    std::vector<Folder> out;
    if (all_digits(app_id) && app_id.find_first_not_of('0') != std::string::npos) {
        for (const fs::path& root : steam_roots) {
            std::vector<fs::path> users;
            std::error_code ec;
            for (fs::directory_iterator it(root / "userdata", ec), end; !ec && it != end; it.increment(ec)) users.push_back(it->path());
            std::sort(users.begin(), users.end());
            for (const fs::path& u : users) {
                const std::string id = u8(u.filename().u8string());
                if (!all_digits(id)) continue;
                const fs::path remote = (u / p8(app_id) / "remote").lexically_normal();
                const std::string label = "steam-" + id;
                if (followed_dir(remote) && std::none_of(out.begin(), out.end(), [&](const Folder& f) { return f.label == label; }))
                    out.push_back({label, remote, false});
            }
        }
    }
    if (!saved_games.empty()) {
        const fs::path locals[] = {saved_games / "keen games" / "Enshrouded", saved_games / "Enshrouded"};
        for (size_t i = 0; i < 2; ++i)
            if (followed_dir(locals[i])) out.push_back({i == 0 ? "local" : "local" + std::to_string(i + 1), locals[i].lexically_normal(), true});
    }
    const fs::path data = game / "kiln" / "data";
    if (followed_dir(data / "characters")) out.push_back({"kiln-characters", (data / "characters").lexically_normal(), false});
    for (Folder& f : kiln_world_folders(game))
        if (followed_dir(f.path)) out.push_back(std::move(f));
    return out;
}

}  // namespace kiln::save_backup
