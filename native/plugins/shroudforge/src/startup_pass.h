// SPDX-License-Identifier: MIT
// kiln-shroudforge: did ShroudForge's startup asset pass run in this start, or did the start reuse the pass of an earlier
// one? No Windows code, so the host test (tests/test-startup-pass.sh) builds it on Linux.
//
// Why: ShroudForge writes its startup asset mods (and the EML packages it runs) into the game data in one pass before the
// game's code runs. Kiln's fork skips that pass when nothing it used changed since the last one (the fork's
// check_asset_preparation.rs `already_applied`: the enabled startup packages, every file in their folders but dot files and
// *.log, config.txt included, the game's executable, its data files, Steam's build and the export folder as that pass used
// it), and the start then uses the game data that pass left. ShroudForge says that only in a debug line, and its info line
// ("Early startup asset pass completed in 487 ms") reads the same either way. A player who sees a mod behave differently
// on "the first start after something changed" (HadToRegister, 2026-11-30: Workshop Speed's craft speed) needs kiln.log
// to say which of the two each start was.
//
// How: ShroudForge's own record of its pass (state.json "assets", the fork's apply_asset_mods.rs) is rewritten by a pass
// ("preparing", then "applied" or "failed" with the pass's end in unix seconds, "completedAt") and left as it is by a
// reuse, so the record after shroudforge_prepare_startup against the record before it says which. Only when the record
// before cannot be read do the times decide: a pass that ran in this start ends at or after the second this start
// called it, a reused pass ended before (wrong when the PC's clock was set back, the reason the records come first). A
// start with no startup asset mod and no earlier pass has no "assets" at all. Anything else (a pass still "preparing", a
// record without its time, a file that cannot be read) is not guessed at.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include "nlohmann/json.hpp"

namespace ksf::startup_pass {

enum class Kind {
    None,     // no record: no startup asset mod is on and no pass ran before (ShroudForge's early return)
    Ran,      // the pass ran in this start (status "applied", or "failed": it then put the clean copy back)
    Reused,   // the record is an earlier start's: this start uses the game data that pass left
    Unknown,  // the record cannot tell
};

struct Pass {
    Kind kind = Kind::Unknown;
    int64_t completed_at = 0;  // the pass's end, unix seconds (Ran, Reused)
    std::string status;        // the record's "status"
    int mods = -1;             // how many startup mods the pass ran (the record's "mods"); -1: not said
};

// shroudforge.json "startupPass"
inline const char* word(Kind kind) {
    switch (kind) {
        case Kind::None: return "none";
        case Kind::Ran: return "ran";
        case Kind::Reused: return "reused";
        case Kind::Unknown: break;
    }
    return "unknown";
}

// `state_json`: the text of ShroudForge's state.json after shroudforge_prepare_startup returned (std::nullopt: there is
// no such file; "": it is empty or could not be read, which says nothing: Unknown, never None); `started`: the unix
// second just before this start called it.
inline Pass classify(std::optional<std::string_view> state_json, int64_t started) {
    Pass pass;
    if (!state_json) return pass.kind = Kind::None, pass;
    const auto doc = nlohmann::json::parse(state_json->begin(), state_json->end(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return pass;
    const auto assets = doc.find("assets");
    if (assets == doc.end()) return pass.kind = Kind::None, pass;
    if (!assets->is_object()) return pass;
    if (const auto s = assets->find("status"); s != assets->end() && s->is_string()) pass.status = s->get<std::string>();
    if (const auto m = assets->find("mods"); m != assets->end() && m->is_array()) pass.mods = static_cast<int>(m->size());
    const auto at = assets->find("completedAt");
    if ((pass.status != "applied" && pass.status != "failed") || at == assets->end() || !at->is_number_integer())
        return pass;
    const int64_t completed = at->is_number_unsigned() ? static_cast<int64_t>(at->get<uint64_t>()) : at->get<int64_t>();
    if (completed <= 0) return pass;
    pass.completed_at = completed;
    pass.kind = completed >= started ? Kind::Ran : Kind::Reused;
    return pass;
}

// The "assets" record of a state.json text: null when the file or the record is not there; std::nullopt when the text
// cannot be read (empty, bad JSON, not an object).
inline std::optional<nlohmann::json> assets_of(std::optional<std::string_view> state_json) {
    if (!state_json) return nlohmann::json();
    auto doc = nlohmann::json::parse(state_json->begin(), state_json->end(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return std::nullopt;
    const auto assets = doc.find("assets");
    return assets == doc.end() ? nlohmann::json() : std::move(*assets);
}

// `before`: the same file's text just before this start called shroudforge_prepare_startup (same meanings). A pass
// rewrites the record ("preparing", then "applied" or "failed" with that moment's completedAt) and a reuse leaves it as
// it is, so the record after against the record before says which, whatever the PC's clock did (set back between two
// starts by a dual boot or a fixed hand-set clock, or during the pass by a time sync). Only when the record before
// cannot be read do the times decide (`completedAt` against `started`, as the one-file classify).
inline Pass classify(std::optional<std::string_view> before, std::optional<std::string_view> after, int64_t started) {
    Pass pass = classify(after, started);
    if (pass.kind != Kind::Ran && pass.kind != Kind::Reused) return pass;
    const auto was = assets_of(before), now = assets_of(after);
    if (was && now) pass.kind = *was == *now ? Kind::Reused : Kind::Ran;
    return pass;
}

// "2026-11-28 18:06 UTC" for unix seconds (the proleptic Gregorian calendar; no time zone database needed)
inline std::string utc(int64_t seconds) {
    int64_t days = seconds / 86400, rest = seconds % 86400;
    if (rest < 0) rest += 86400, --days;
    // days since 1970-01-01 to a civil date (H. Hinnant's civil_from_days)
    const int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
    char text[48];
    std::snprintf(text, sizeof text, "%04lld-%02lld-%02lld %02lld:%02lld UTC", static_cast<long long>(y),
                  static_cast<long long>(m), static_cast<long long>(d), static_cast<long long>(rest / 3600),
                  static_cast<long long>(rest % 3600 / 60));
    return text;
}

// "487 ms", "41 s"
inline std::string took(double ms) {
    char text[32];
    if (!(ms >= 0)) ms = 0;
    if (ms < 1000) std::snprintf(text, sizeof text, "%.0f ms", ms);
    else std::snprintf(text, sizeof text, "%.0f s", std::floor(ms / 1000));
    return text;
}

// ", 8 startup mods" for a record that lists them ("" when it does not)
inline std::string counted(int mods) {
    if (mods < 0) return {};
    return ", " + std::to_string(mods) + (mods == 1 ? " startup mod" : " startup mods");
}

// kiln.log's line for the pass; `ms`: how long shroudforge_prepare_startup took.
inline std::string line(const Pass& pass, double ms) {
    switch (pass.kind) {
        case Kind::Ran:
            if (pass.status == "failed")
                return "ShroudForge's startup asset pass ran in this start and failed (" + took(ms) + ", finished " +
                       utc(pass.completed_at) + "): the game data went back to the clean copy, and the [sf] lines and "
                       "shroudforge/state.json \"assets\" say why";
            // all startup mods switched off after an earlier pass: ShroudForge puts the clean copy back, mods []
            if (pass.mods == 0)
                return "ShroudForge's startup asset pass ran in this start with no startup mod on (" + took(ms) +
                       ", finished " + utc(pass.completed_at) + "): it put the clean copy of the game data back";
            return "ShroudForge's startup asset pass ran in this start (" + took(ms) + ", finished " +
                   utc(pass.completed_at) + counted(pass.mods) +
                   "): this start's startup mods and their settings wrote the game data now";
        case Kind::Reused:
            if (pass.mods == 0)
                return "ShroudForge's startup asset pass did not run in this start (" + took(ms) +
                       "): no startup mod is on, as at its pass of " + utc(pass.completed_at) +
                       ", which put the clean copy of the game data back: this start uses that clean copy";
            return "ShroudForge's startup asset pass did not run in this start (" + took(ms) +
                   "): no startup mod, none of their files (config.txt and other settings files included) and no game "
                   "file changed since its pass of " + utc(pass.completed_at) +
                   (pass.mods > 0 ? " (" + counted(pass.mods).substr(2) + ")" : std::string()) +
                   ", so this start uses the game data of that pass. Files the startup mods exported in their pass are "
                   "from that start too";
        case Kind::None:
            return "ShroudForge ran no startup asset pass (" + took(ms) + "): no startup asset mod is on and no "
                   "earlier pass is recorded";
        case Kind::Unknown: break;
    }
    return "ShroudForge's record of its startup asset pass (shroudforge/state.json \"assets\"" +
           (pass.status.empty() ? std::string() : ", status " + pass.status) + ") cannot tell whether a pass ran in "
           "this start (" + took(ms) + ")";
}

}  // namespace ksf::startup_pass
