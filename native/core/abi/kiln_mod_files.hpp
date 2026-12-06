// SPDX-License-Identifier: MIT
// Host-published content directories for folder and .kiln mods. Header-only: no new ABI table or plugin dependency.
#pragma once
#include <filesystem>
#include <fstream>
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
inline bool package_path(const std::filesystem::path& path) {
    auto ext = path.extension().u8string();
    for (auto& c : ext) if (c >= u8'A' && c <= u8'Z') c += u8'a' - u8'A';
    return ext == u8".kiln";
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
inline bool read(const std::filesystem::path& state, std::vector<std::filesystem::path>& out, int pid = process_id()) {
    try {
        std::ifstream input(state / "mod-files.json", std::ios::binary);
        if (!input) return false;
        const auto j = nlohmann::json::parse(input);
        if (!j.is_object() || j.value("format", 0) != 1 || j.value("pid", 0) != pid || !j.contains("mods") || !j["mods"].is_array()) return false;
        std::vector<std::filesystem::path> dirs;
        for (const auto& row : j["mods"]) {
            if (!row.is_object() || !row.contains("directory") || !row["directory"].is_string()) return false;
            const auto text = row["directory"].get<std::string>();
            const auto dir = std::filesystem::path(std::u8string(text.begin(), text.end()));
            if (!dir.is_absolute()) return false;
            dirs.push_back(dir);
        }
        out = std::move(dirs);
        return true;
    } catch (const std::exception&) { return false; }
}
inline bool read(const KilnApi* api, std::vector<std::filesystem::path>& out) {
    if (!api || !api->path) return false;
    size_t length = 0;
    api->path(KILN_PATH_STATE, nullptr, 0, &length);
    if (!length) return false;
    std::vector<char> text(length + 1);
    if (api->path(KILN_PATH_STATE, text.data(), text.size(), &length) != KILN_OK || length >= text.size()) return false;
    return read(std::filesystem::path(std::u8string(text.data(), text.data() + length)), out);
}
inline bool read_strings(const KilnApi* api, std::vector<std::string>& out) {
    std::vector<std::filesystem::path> paths;
    if (!read(api, paths)) return false;
    out.clear();
    for (const auto& path : paths) { const auto text = path.u8string(); out.emplace_back(text.begin(), text.end()); }
    return true;
}
} // namespace kiln::mod_files
