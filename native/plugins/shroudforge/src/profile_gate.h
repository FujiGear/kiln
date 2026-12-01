// SPDX-License-Identifier: MIT
// kiln-shroudforge: does ShroudForge have a profile for exactly this game exe? (0.2.0-dev.32.8, sf-guard)
//
// ShroudForge's native runtime reads the game through a per-build profile (<runtime>/profiles/enshrouded/{client,
// server}/<build>.json) that it selects by the exe's identity: target file name, SHA-256 of the file, PE TimeDateStamp
// and SizeOfImage. On a game build with no such profile its runtime found nothing and, until the fork's sf-guard fix,
// ran its whole profile discovery again every two seconds for the rest of the session: Kiln 0.2.0-dev.32.6 hung every
// client of game build 27063612 at start, and the next game update would do it again. The runtime of the player's own
// ShroudForge (upstream) still does. So before plugin.cpp loads a ShroudForge runtime it asks this check, over the
// catalogs that runtime will read (ShroudForge's runtime folder, plus Kiln's bundled profiles/ for the bundled one,
// which plugin.cpp copies there): no exact profile means no ShroudForge runtime this start, ShroudForge "off" with the
// reason below, and the game starts without it. docs/kiln/shroudforge.md "A game build ShroudForge has no profile for".
//
// The rule is ShroudForge's own (third_party/shroudforge: profiles/read_installed_profiles.cpp for which files are
// read, loaded-resources/select_resource_profile.cpp and profiles/select_game_profile.cpp for an exact match): a *.json
// file outside mod-profiles folders whose name does not start with beta_, a JSON object whose id does not start with
// beta_, whose target is the exe's file name and whose image sha256, timestamp and size are the exe's, and that is
// either a resource-read profile (schemaVersion 1 or 2, kfcFormat 4, provenance read-validated with
// resourceReadValidated) or an approved execution profile (schemaVersion 1 with ecsLayout and hooks). ShroudForge's
// automatic beta profiles are generated in-process by its discovery and never read from disk, so they never count.
//
// Header only and free of Windows calls, so tests/profile_gate_test.cpp checks it on the host (test-profile-gate.sh).
#pragma once
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace ksf::profile_gate {

// The running exe as ShroudForge identifies it.
struct Image {
    std::string target;   // the exe's file name, as on disk ("enshrouded.exe")
    std::string sha256;   // lower-case hex of the exe file (KilnBuildInfo.exe_sha256)
    uint32_t timestamp = 0, size = 0;  // the loaded image's PE TimeDateStamp and SizeOfImage
};

struct Verdict {
    bool exact = false;
    std::string profile_id;          // exact: the matching profile's id
    std::filesystem::path file;      // exact: its file
    size_t profiles = 0;             // profile files read (the catalog ShroudForge would read)
};

constexpr size_t kMaxFiles = 4096;                 // catalog files looked at, at most
constexpr uintmax_t kMaxFileBytes = 16u << 20;     // a profile file bigger than this is not read

namespace detail {

inline bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

inline bool valid_sha256(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

inline std::string utf8(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

}  // namespace detail

// The exe identity is complete enough to decide (a 64-digit sha256 and a file name).
inline bool known(const Image& image) { return !image.target.empty() && detail::valid_sha256(image.sha256); }

// Does ShroudForge select `profile` for `image` as an exact profile?
inline bool selects(const nlohmann::json& profile, const Image& image) {
    try {
        if (!profile.is_object() || !known(image)) return false;
        const auto target = profile.find("target");
        if (target == profile.end() || !target->is_string() || target->get<std::string>() != image.target) return false;
        const auto id = profile.find("id");
        if (id != profile.end() && id->is_string() && detail::starts_with(id->get<std::string>(), "beta_")) return false;
        const auto img = profile.find("image");
        if (img == profile.end() || !img->is_object()) return false;
        const auto sha = img->find("sha256"), ts = img->find("timestamp"), size = img->find("size");
        if (sha == img->end() || !sha->is_string() || sha->get<std::string>() != image.sha256) return false;
        if (ts == img->end() || !ts->is_number_unsigned() || ts->get<uint64_t>() != image.timestamp) return false;
        if (size == img->end() || !size->is_number_unsigned() || size->get<uint64_t>() != image.size) return false;
        const auto version = profile.value("schemaVersion", 0);
        const auto provenance = profile.find("provenance");
        const bool has_provenance = provenance != profile.end() && provenance->is_object();
        const std::string status = has_provenance ? provenance->value("status", std::string{}) : std::string{};
        // resource-read profile (loaded-resources/select_resource_profile.cpp)
        if ((version == 1 || version == 2) && profile.value("kfcFormat", 0) == 4 && status == "read-validated" &&
            provenance->value("resourceReadValidated", false))
            return true;
        // Execution profiles (profiles/select_game_profile.cpp), including the bundled legacy KFC3 profiles,
        // which predate provenance. When provenance is present SF requires its full approval, not only its status.
        if (version != 1 || !profile.contains("ecsLayout") || !profile.contains("hooks") ||
            (!profile.contains("components") && profile.value("componentResolution", std::string{}) != "live-registration"))
            return false;
        const auto format = profile.value("kfcFormat", 0);
        if (format != 3 && format != 4) return false;
        if (provenance == profile.end()) return true;
        return has_provenance && status == "approved" && provenance->value("runtimeLayoutValidated", false) &&
            provenance->value("componentMappingsValidated", false) && provenance->value("functionSemanticsValidated", false) &&
            provenance->value("executableSha256", std::string{}) == image.sha256 &&
            provenance->value("unresolvedComponentCount", size_t(-1)) == 0;
    } catch (...) {
        return false;
    }
}

// The first exact profile for `image` in `catalogs` (folders ShroudForge reads profiles from; a missing one is skipped).
inline Verdict find(const std::vector<std::filesystem::path>& catalogs, const Image& image) {
    Verdict v;
    if (!known(image)) return v;
    size_t files = 0;
    for (const auto& root : catalogs) {
        std::error_code ec;
        if (root.empty() || !std::filesystem::is_directory(root, ec)) continue;
        for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code fec;
            if (it->is_directory(fec) && it->path().filename() == "mod-profiles") {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(fec) || it->path().extension() != ".json") continue;
            if (detail::starts_with(detail::utf8(it->path().filename()), "beta_")) continue;
            if (++files > kMaxFiles) return v;
            const auto bytes = std::filesystem::file_size(it->path(), fec);
            if (fec || bytes > kMaxFileBytes) continue;
            ++v.profiles;
            std::ifstream in(it->path(), std::ios::binary);
            if (!in) continue;
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (text.find(image.sha256) == std::string::npos) continue;  // most files: another build, not parsed
            const auto doc = nlohmann::json::parse(text, nullptr, false);
            if (!selects(doc, image)) continue;
            v.exact = true;
            v.profile_id = doc.value("id", std::string{});
            v.file = it->path();
            return v;
        }
    }
    return v;
}

// Why ShroudForge is off, in the words kiln.log, shroudforge.json and the launcher's ShroudForge card show.
inline std::string off_reason(const Image& image) {
    return "ShroudForge has no profile for this game build yet (" + image.target + " " + image.sha256.substr(0, 8) +
           "), so its mods are off this start and the game starts without them; a Kiln update with this build's "
           "ShroudForge profile turns them back on";
}

// The active profile's entries that need ShroudForge's runtime: enabled ShroudForge mods and the EML packages listed
// in emlRuntime (each id once, in order). Empty for anything that is not a profile document.
inline std::vector<std::string> needs_runtime(const nlohmann::json& profile) {
    std::vector<std::string> ids;
    const auto add = [&ids](const std::string& id) {
        if (!id.empty() && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    };
    try {
        if (!profile.is_object()) return ids;
        if (const auto mods = profile.find("mods"); mods != profile.end() && mods->is_object())
            if (const auto sf = mods->find("shroudforge"); sf != mods->end() && sf->is_array())
                for (const auto& e : *sf)
                    if (e.is_object() && e.value("enabled", true) && e.contains("id") && e["id"].is_string())
                        add(e["id"].get<std::string>());
        if (const auto r = profile.find("emlRuntime"); r != profile.end() && r->is_array())
            for (const auto& id : *r)
                if (id.is_string()) add(id.get<std::string>());
    } catch (...) {
    }
    return ids;
}

}  // namespace ksf::profile_gate
