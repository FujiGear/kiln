// SPDX-License-Identifier: MIT
#include "kiln_mod_files.hpp"
#include <cassert>
#include <iostream>

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::filesystem::path state = argv[1];
    std::filesystem::create_directories(state);
    const auto file = state / "mod-files-42.json";
    const auto modpack = state / "pack.kilnpack";
    std::ofstream(modpack) << "not a mod";
    assert(!kiln::mod_files::has_packages({}, state, true));
    const auto package = state / "mod.KILN";
    std::ofstream(package) << "preflight validates these bytes";
    assert(kiln::mod_files::has_packages({}, state, true));
    assert(!kiln::mod_files::has_packages({}, state, false));
    assert(kiln::mod_files::has_packages({package}, state, false));
    std::filesystem::remove(package);
    std::filesystem::create_directory(state / "folder.kiln");
    assert(!kiln::mod_files::has_packages({}, state, true));

    std::vector<std::filesystem::path> dirs{"unchanged"};
    assert(!kiln::mod_files::read(state, dirs, 42));
    auto write = [&](const nlohmann::json& j) { std::ofstream(file) << j.dump(); };
    write({{"format", 1}, {"pid", 41}, {"mods", nlohmann::json::array()}});
    assert(!kiln::mod_files::read(state, dirs, 42));
    assert(dirs.size() == 1 && dirs[0] == "unchanged");
    write({{"format", 1}, {"pid", 42}, {"mods", {{{"directory", "/data/mod/.kiln-content/hash"}, {"source", "/mods/mod.kiln"}},
                                             {{"directory", "/mods/development"}, {"source", "/mods/development"}}}}});
    std::vector<std::filesystem::path> packages;
    assert(kiln::mod_files::read(state, dirs, 42, &packages));
    assert(packages.size() == 1 && packages[0] == "/data/mod/.kiln-content/hash");
    assert(kiln::mod_files::package_content(nullptr, packages[0]));
    assert(!kiln::mod_files::package_content(nullptr, "/mods/development"));
    assert(dirs.size() == 2 && dirs[0] == "/data/mod/.kiln-content/hash" && dirs[1] == "/mods/development");
    write({{"format", 1}, {"pid", 42}, {"mods", {{{"directory", "/mods/folder.kiln"}, {"source", "/mods/folder.kiln"}}}}});
    assert(kiln::mod_files::read(state, dirs, 42, &packages) && packages.empty());
    assert(!kiln::mod_files::package_content(nullptr, "/mods/folder.kiln"));
    assert(kiln::mod_files::package_content(nullptr, "/data/mod/.kiln-content/hash"));
    write({{"format", 1}, {"pid", 42}, {"mods", nlohmann::json::array()}});
    assert(kiln::mod_files::read(state, dirs, 42) && dirs.empty());
    write({{"format", 1}, {"pid", 42}, {"mods", {{{"directory", 12}}}}});
    assert(!kiln::mod_files::read(state, dirs, 42));
    assert(kiln::mod_files::package_content(nullptr, "/data/mod/.kiln-content/hash"));
    std::filesystem::remove_all(state);
    std::cout << "mod file index and preflight selection: 20 checks passed\n";
}
