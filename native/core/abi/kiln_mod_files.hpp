// SPDX-License-Identifier: MIT
// Host-published content directories for folder and .kiln mods. Header-only: no new ABI table or plugin dependency.
#pragma once
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "kiln_api.h"
#include "nlohmann/json.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace kiln::mod_files {
// Once the host identifies an owned cache root, it stays strict for this process, even during index replacement or retirement.
inline std::mutex package_mutex;
inline std::set<std::filesystem::path> package_roots;
inline bool package_path(const std::filesystem::path& path) {
    auto ext = path.filename().u8string();
    for (auto& c : ext) if (c >= u8'A' && c <= u8'Z') c += u8'a' - u8'A';
    return ext.ends_with(u8".kiln");
}
inline bool has_packages(const std::vector<std::filesystem::path>& sources, const std::filesystem::path& mods, bool dropins) {
    std::error_code error;
    for (const auto& path : sources) if (package_path(path) && std::filesystem::is_regular_file(path, error)) return true;
    if (dropins)
        for (auto it = std::filesystem::directory_iterator(mods, error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
            if (package_path(it->path()) && it->is_regular_file(error)) return true;
    return false;
}
inline int process_id() {
#ifdef _WIN32
    return static_cast<int>(GetCurrentProcessId());
#else
    return static_cast<int>(getpid());
#endif
}
inline std::filesystem::path index_path(const std::filesystem::path& state, int pid = process_id()) {
    return state / ("mod-files-" + std::to_string(pid) + ".json");
}
inline bool read(const std::filesystem::path& state, std::vector<std::filesystem::path>& out, int pid = process_id(),
                 std::vector<std::filesystem::path>* packages = nullptr) {
    try {
        const auto file = index_path(state, pid);
#ifdef _WIN32
        // MSVC's ifstream does not share deletion. A reader must not block the host's atomic replacement.
        struct Input { HANDLE h; ~Input() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
        Input input{CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (input.h == INVALID_HANDLE_VALUE) return false;
        std::string text;
        char buffer[8192];
        for (;;) {
            DWORD count = 0;
            if (!ReadFile(input.h, buffer, sizeof buffer, &count, nullptr)) return false;
            if (!count) break;
            text.append(buffer, count);
        }
        const auto j = nlohmann::json::parse(text);
#else
        std::ifstream input(file, std::ios::binary);
        if (!input) return false;
        const auto j = nlohmann::json::parse(input);
#endif
        if (!j.is_object() || j.value("format", 0) != 1 || j.value("pid", 0) != pid || !j.contains("mods") || !j["mods"].is_array()) return false;
        std::vector<std::filesystem::path> dirs, packed;
        for (const auto& row : j["mods"]) {
            if (!row.is_object() || !row.contains("directory") || !row["directory"].is_string()) return false;
            const auto text = row["directory"].get<std::string>();
            const auto dir = std::filesystem::path(std::u8string(text.begin(), text.end()));
            if (!dir.is_absolute()) return false;
            dirs.push_back(dir);
            if (!row.contains("source") || !row["source"].is_string()) return false;
            const auto source = row["source"].get<std::string>();
            const auto path = std::filesystem::path(std::u8string(source.begin(), source.end()));
            if (!path.is_absolute()) return false;
            if (path != dir) {
                if (!package_path(path)) return false;
                packed.push_back(dir);
            }
        }
        {
            std::lock_guard lock(package_mutex);
            for (const auto& root : packed) package_roots.insert(root.lexically_normal());
        }
        out = std::move(dirs);
        if (packages) *packages = std::move(packed);
        return true;
    } catch (const std::exception&) { return false; }
}
inline bool read(const KilnApi* api, std::vector<std::filesystem::path>& out,
                 std::vector<std::filesystem::path>* packages = nullptr) {
    if (!api || !api->path) return false;
    size_t length = 0;
    api->path(KILN_PATH_STATE, nullptr, 0, &length);
    if (!length) return false;
    std::vector<char> text(length + 1);
    if (api->path(KILN_PATH_STATE, text.data(), text.size(), &length) != KILN_OK || length >= text.size()) return false;
    return read(std::filesystem::path(std::u8string(text.data(), text.data() + length)), out, process_id(), packages);
}
// The host publishes each cache root with its package source. Never infer ownership from path depth or an ancestor link.
inline bool package_content(const KilnApi* api, const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> dirs;
    read(api, dirs); // a missing index must not turn an already-known package root into a folder-mod view
    std::lock_guard lock(package_mutex);
    for (const auto& root : package_roots) {
        std::error_code error;
        if (root.lexically_normal() == directory.lexically_normal() || std::filesystem::equivalent(root, directory, error)) return true;
    }
    return false;
}
// A host-published hash starts immediately below .kiln-content. Inspect both, not the game's ancestors.
inline bool plain_package_path(const std::filesystem::path& root, const std::filesystem::path& file) {
    const auto plain = [](const std::filesystem::path& p) {
#ifdef _WIN32
        const DWORD a = GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
        std::error_code error;
        const auto st = std::filesystem::symlink_status(p, error);
        return !error && (std::filesystem::is_regular_file(st) || std::filesystem::is_directory(st));
#endif
    };
    const auto rel = file.lexically_relative(root);
    if (rel.empty() || !plain(root.parent_path()) || !plain(root)) return false;
    auto at = root;
    for (const auto& part : rel) {
        if (part == ".." || !plain(at /= part)) return false;
    }
    return true;
}
inline bool read_strings(const KilnApi* api, std::vector<std::string>& out) {
    std::vector<std::filesystem::path> paths;
    if (!read(api, paths)) return false;
    out.clear();
    for (const auto& path : paths) { const auto text = path.u8string(); out.emplace_back(text.begin(), text.end()); }
    return true;
}
} // namespace kiln::mod_files
