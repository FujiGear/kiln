// SPDX-License-Identifier: MIT
// The Gate (DESIGN 3.3): a mod's generation from its manifest, for kiln.content's stage when it runs without Kiln.Host's order
// (the folder-order fallback) and for anything native that reads a manifest. 0 = built before the Gate: its relative ops keep
// a game-value base (today's numbers, owner decision D5); 1 = built for the Gate: they stack on the value beneath.
//
// The first signal that answers decides:
//   1. kiln.mod.json "gate": 0 | 1, as written (Kiln.Sdk writes 1 for every build with the Gate's SDK; authors may write it);
//   2. "kilnBuild": {"api": "<mod API>"} >= kSwitchApi (Kiln.Sdk writes it beside "version"), read only in a stamp Kiln.Host and
//      kiln-manage read too: a semantic "version" (its "+build" aside) and a semantic "api" (kiln_build_api);
//   3. no entryAssembly (a mod of data only) and apiVersion's lower bound >= kSwitchApi;
//   4. else 0.
// native.json: "gate": 0 | 1 as written, else 0 (its "kiln" member is a Kiln version range, and every dev build is 0.2.0-dev).
// Hosted loader packages (EMF, ShroudForge, EML, ...) are always 0: they never reach this.
// The same rules are Kiln.Host's GateGeneration.cs and kiln-manage's manifest.rs (gate_generation); all three run
// native/services/content/tests/gate_generation_cases.json. They read the file as Kiln.Host does (parse_manifest: comments and
// trailing commas) and trim as string.Trim does (trim: Unicode whitespace; Codex R4-08). Header only (nlohmann json), no Kiln state.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nlohmann/json.hpp"
// JSON with comments and trailing commas, at most 64 nested containers: what System.Text.Json reads for Manifest.cs
#include "../../../core/abi/kiln_manifest_json.hpp"
// Kiln.Host's SemVersion.TryParse (managed/Kiln.Host/SemVer.cs), ported with its parity fixtures; header only, no Kiln state
#include "../../../core/src/native_mods_semver.h"

namespace kc::registry::gate {

// The mod API version of the release that ships the Gate (work-f4 sets it at release: this, GateGeneration.SwitchApi,
// manifest.rs GATE_SWITCH_API and gate_generation_cases.json in one change).
inline constexpr const char* kSwitchApi = "0.2.33";

// A manifest's JSON as Kiln.Host reads it (Manifest.cs: File.ReadAllText, which decodes a BOM's UTF-16/UTF-32, then
// System.Text.Json with comments skipped and trailing commas allowed, at most 64 nested containers) and kiln-manage
// (manifest.rs decode_text, jsonc.rs): anything else is a discarded value (no manifest). Folder discovery reads with it too
// (packs.cpp discover_packs, the stage's version_of, kiln::boot::mod_id_of, refs.cpp folder_of through the same
// kiln_manifest_json.hpp), so a mod is found by the id the Host loads it by (Codex R4-08, R5-06).
template <class Json = nlohmann::json>
inline Json parse_manifest(const std::string& text) { return ::kiln::manifest_json::parse<Json>(text); }

// The whitespace C#'s string.Trim (char.IsWhiteSpace) and Rust's str::trim (White_Space) take off, in UTF-8: the byte length of
// such a character starting at s[i], 0 when none. U+0009-000D, U+0020, U+0085, U+00A0, U+1680, U+2000-200A, U+2028, U+2029,
// U+202F, U+205F, U+3000; never U+200B or U+FEFF (no whitespace to either). Codex R4-08: an api between no-break spaces.
inline size_t space_at(std::string_view s, size_t i) {
    const size_t n = i < s.size() ? s.size() - i : 0;
    const auto b = [&](size_t k) { return static_cast<unsigned char>(s[i + k]); };
    if (n >= 1 && (b(0) == 0x20 || (b(0) >= 0x09 && b(0) <= 0x0D))) return 1;
    if (n >= 2 && b(0) == 0xC2 && (b(1) == 0x85 || b(1) == 0xA0)) return 2;
    if (n >= 3) {
        if (b(0) == 0xE1 && b(1) == 0x9A && b(2) == 0x80) return 3;  // U+1680
        if (b(0) == 0xE2 && b(1) == 0x80 && ((b(2) >= 0x80 && b(2) <= 0x8A) || b(2) == 0xA8 || b(2) == 0xA9 || b(2) == 0xAF)) return 3;
        if (b(0) == 0xE2 && b(1) == 0x81 && b(2) == 0x9F) return 3;  // U+205F
        if (b(0) == 0xE3 && b(1) == 0x80 && b(2) == 0x80) return 3;  // U+3000
    }
    return 0;
}
// s without that whitespace at either end (string.Trim, str::trim). A UTF-8 lead byte is never a continuation byte, so a space
// matched at the end is a whole character.
inline std::string_view trim_view(std::string_view s) {
    for (size_t n; !s.empty() && (n = space_at(s, 0)) != 0;) s.remove_prefix(n);
    for (bool more = true; more;) {
        more = false;
        for (size_t k = 1; k <= 3 && !more; ++k)
            if (s.size() >= k && space_at(s, s.size() - k) == k) s.remove_suffix(k), more = true;
    }
    return s;
}
inline std::string trim(std::string_view s) { return std::string(trim_view(s)); }

// A version as the rules compare it: major.minor.patch, a pre-release below its release (S has none, so its order beyond that
// does not matter). Wildcards (x, X, *) read 0. Its text is trimmed first, as SemVersion.TryParse trims it (">=\u00a00.2.33").
struct Ver {
    uint64_t major = 0, minor = 0, patch = 0;
    bool pre = false;
    bool operator<(const Ver& o) const {
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        if (patch != o.patch) return patch < o.patch;
        return pre && !o.pre;
    }
};
inline std::optional<Ver> parse_ver(std::string s) {
    s = trim(s);
    if (const size_t plus = s.find('+'); plus != std::string::npos) s.resize(plus);
    Ver v;
    if (const size_t dash = s.find('-'); dash != std::string::npos) {
        if (dash + 1 >= s.size()) return std::nullopt;
        v.pre = true;
        s.resize(dash);
    }
    uint64_t* parts[3] = {&v.major, &v.minor, &v.patch};
    size_t at = 0;
    for (int i = 0; i < 3 && at <= s.size(); ++i) {
        const size_t dot = s.find('.', at);
        const std::string p = s.substr(at, dot == std::string::npos ? std::string::npos : dot - at);
        if (p == "x" || p == "X" || p == "*") return v;  // the rest is a wildcard: 0
        if (p.empty() || p.size() > 9 || p.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
        *parts[i] = std::stoull(p);
        if (dot == std::string::npos) return v;
        at = dot + 1;
        if (i == 2) return std::nullopt;  // a fourth part
    }
    return v;
}
// The lowest version a range admits, by its text (VersionRange's grammar: bare versions, comparators, ^ ~ =, hyphen ranges,
// wildcards, Maven intervals, || alternatives): the smallest over the alternatives of the largest lower bound in each.
// An exclusive lower bound counts as its version (conservative: such a mod stays generation 0 unless the bound is past S).
// Each alternative and each version is trimmed as VersionRange trims it (string.Trim). nullopt: not a range these rules read (no
// decision: generation 0).
inline std::optional<Ver> range_floor(const std::string& text) {
    std::vector<std::string> alts;
    for (size_t at = 0;;) {
        const size_t bar = text.find("||", at);
        alts.push_back(trim(text.substr(at, bar == std::string::npos ? std::string::npos : bar - at)));
        if (bar == std::string::npos) break;
        at = bar + 2;
    }
    std::optional<Ver> floor;
    for (const std::string& alt : alts) {
        if (alt.empty()) return std::nullopt;
        Ver lo;  // no lower bound: 0.0.0
        if (alt[0] == '[' || alt[0] == '(') {
            // one or more intervals "[a,b)": each one's lower end (none: 0), the smallest
            std::optional<Ver> low;
            size_t at = 0;
            while (at < alt.size()) {
                if (alt[at] == ' ' || alt[at] == ',') { ++at; continue; }
                if (alt[at] != '[' && alt[at] != '(') return std::nullopt;
                const size_t close = alt.find_first_of("])", at);
                if (close == std::string::npos) return std::nullopt;
                const std::string inner = alt.substr(at + 1, close - at - 1);
                const std::string a = trim(inner.substr(0, inner.find(',')));
                Ver v;
                if (!a.empty()) {
                    const auto p = parse_ver(a);
                    if (!p) return std::nullopt;
                    v = *p;
                }
                if (!low || v < *low) low = v;
                at = close + 1;
            }
            if (!low) return std::nullopt;
            lo = *low;
        } else if (alt == "*") {
        } else {
            std::vector<std::string> tokens;
            std::string cur;
            for (char ch : alt + " ") {
                if (ch == ' ' || ch == ',' || ch == '\t') {
                    if (!cur.empty()) tokens.push_back(cur), cur.clear();
                } else {
                    cur += ch;
                }
            }
            for (size_t i = 0; i + 1 < tokens.size(); ++i)  // ">= 1.0": the operator joined to its version
                if (tokens[i] == ">=" || tokens[i] == "<=" || tokens[i] == ">" || tokens[i] == "<" || tokens[i] == "=" || tokens[i] == "^" || tokens[i] == "~")
                    tokens[i] += tokens[i + 1], tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            for (size_t i = 0; i < tokens.size(); ++i) {
                const std::string& t = tokens[i];
                if (i + 2 < tokens.size() && tokens[i + 1] == "-") {  // a hyphen range: its first version
                    const auto p = parse_ver(t);
                    if (!p || !parse_ver(tokens[i + 2])) return std::nullopt;
                    if (lo < *p) lo = *p;
                    i += 2;
                    continue;
                }
                std::string op, ver = t;
                for (const char* o : {">=", "<=", ">", "<", "=", "^", "~"})
                    if (t.rfind(o, 0) == 0) { op = o, ver = t.substr(op.size()); break; }
                if (ver == "*" && op.empty()) continue;
                const auto p = parse_ver(ver);
                if (!p) return std::nullopt;
                if (op == "<" || op == "<=") continue;  // an upper bound only
                if (lo < *p) lo = *p;
            }
        }
        if (!floor || lo < *floor) floor = lo;
    }
    return floor;
}
inline bool at_least_switch(const Ver& v) { return !(v < *parse_ver(kSwitchApi)); }

// "gate" as written: 0 or 1; anything else is not an answer (nullopt).
inline std::optional<int> gate_member(const nlohmann::json& root) {
    const auto it = root.find("gate");
    if (it == root.end() || !it->is_number_integer()) return std::nullopt;
    const int64_t g = it->get<int64_t>();
    if (g == 0 || g == 1) return static_cast<int>(g);
    return std::nullopt;
}

// "kilnBuild"'s api (trimmed) as Kiln.Host (Manifest.cs, KilnBuild.From) and kiln-manage (manifest.rs, KilnBuild::from_parts)
// take it: only in a stamp they read, an object whose "version" is a string with a semantic version before any "+build", and
// only when it is a semantic version itself. Else nullopt: they ignore it (a warning), so it is no answer here either (Codex
// R3-07: {"api": "0.2.33"} without a version made a pack generation 1 in the folder fallback, 0 for the Host and the launcher).
// Both texts are trimmed as string.Trim and str::trim trim them (Codex R4-08: "\u00a00.2.33\u00a0" is 0.2.33 to the Host and the
// launcher), and what is before the version's "+build" once more, as SemVersion.TryParse trims its text ("0.2.0-dev\u00a0+b").
inline std::optional<std::string> kiln_build_api(const nlohmann::json& root) {
    const auto kb = root.find("kilnBuild");
    if (kb == root.end() || !kb->is_object()) return std::nullopt;
    const auto version = kb->find("version");
    if (version == kb->end() || !version->is_string()) return std::nullopt;
    const std::string_view v = trim_view(version->get_ref<const std::string&>());
    ::kiln::semver::Version parsed;
    if (v.empty() || !::kiln::semver::parse(trim_view(v.substr(0, v.find('+'))), &parsed)) return std::nullopt;
    const auto api = kb->find("api");
    if (api == kb->end() || !api->is_string()) return std::nullopt;
    const std::string a = trim(api->get_ref<const std::string&>());
    if (!::kiln::semver::parse(a, &parsed)) return std::nullopt;
    return a;
}

// A kiln.mod.json's generation (text: the file; unreadable: 0).
inline int manifest_generation(const std::string& text) {
    const nlohmann::json root = parse_manifest(text);
    if (!root.is_object()) return 0;
    if (const auto g = gate_member(root)) return *g;
    if (const auto api = kiln_build_api(root))
        if (const auto v = parse_ver(*api); v && at_least_switch(*v)) return 1;
    const auto entry = root.find("entryAssembly");
    const bool code = entry != root.end() && entry->is_string() && !entry->get<std::string>().empty();
    if (!code)
        if (const auto api = root.find("apiVersion"); api != root.end() && api->is_string()) {
            if (const auto f = range_floor(trim(api->get<std::string>())); f && at_least_switch(*f)) return 1;
        }
    return 0;
}

// A native.json's generation: "gate" as written, else 0.
inline int native_generation(const std::string& text) {
    const nlohmann::json root = parse_manifest(text);
    if (!root.is_object()) return 0;
    return gate_member(root).value_or(0);
}

// Kiln.Host's order rows (set_order: [{"mod", "version", "registry", "side", "gate"}]) as the Gate's owner table takes them
// (kiln.internal.gate set_mod_order: [{"mod", "gate": 0|1, "state": "loaded"}] in load order): every mod Kiln.Host ordered is
// one it loads. "" when the rows are not an array of such rows (nothing is handed on).
inline std::string gate_mod_order(const std::string& order_json) {
    const nlohmann::json rows = nlohmann::json::parse(order_json, nullptr, false);
    if (!rows.is_array()) return {};
    nlohmann::json out = nlohmann::json::array();
    for (const nlohmann::json& row : rows) {
        if (!row.is_object() || !row.contains("mod") || !row["mod"].is_string()) return {};
        const auto g = gate_member(row);
        out.push_back({{"mod", row["mod"]}, {"gate", g.value_or(0)}, {"state", "loaded"}});
    }
    return out.dump();
}

}  // namespace kc::registry::gate
