// SPDX-License-Identifier: MIT
// kiln.abilities: a mod's Impact program as an asset registry reference (kiln_assets.h ref_declare; INT3, G12's seam): the
// program a mod registers from code is an entry of its own, <mod>:impactProgram/code/<guid> (a bare GUID would name a
// resource), so registry.json's assets member names who added it. No game data here; tests/programs_test.cpp runs it.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace kab {

// .NET's text of the program GUID (the first three groups little-endian, as kiln.assets prints GUIDs)
inline std::string program_guid_text(const uint8_t g[16]) {
    char b[40];
    std::snprintf(b, sizeof b, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4],
                  g[7], g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return b;
}

inline std::string json_text(const std::string& s) {
    std::string o = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if (static_cast<unsigned char>(c) < 0x20) o += ' ';
        else o += c;
    }
    return o + "\"";
}

// The reference document of `mod`'s program `guid` (state "registered", or "pending: <why>" while it waits for the game's
// ImpactRegistry or for natives); "" when the mod id cannot be a namespace (lower case letters, digits, _ . -)
inline std::string program_ref_json(const std::string& mod, const uint8_t guid[16], const std::string& state) {
    if (mod.empty()) return {};
    for (const char c : mod)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) return {};
    const std::string g = program_guid_text(guid);
    return "{\"id\":" + json_text(mod + ":impactProgram/code/" + g) + ",\"kind\":\"impactProgram\",\"mod\":" + json_text(mod) +
           ",\"label\":" + json_text(mod + ": Impact program " + g) + ",\"source\":\"code\",\"state\":" + json_text(state) + "}";
}

}  // namespace kab
