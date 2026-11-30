// SPDX-License-Identifier: MIT
// Host test of what kiln-shroudforge says about ShroudForge's startup asset pass of a start (src/startup_pass.h): ran in
// this start, or reused from an earlier one. tests/test-startup-pass.sh builds and runs it.
//
// The records are shaped like ShroudForge's own (the fork's asset_preparation/apply_asset_mods.rs writes "assets" of its
// state.json: status, phase, target, completedAt in unix seconds, mods, fingerprint). HadToRegister's report of
// 2026-11-30 (Workshop Speed's craft speed changing between loads): his game data was written by the pass of
// 2026-11-28 18:06:22 UTC and the two starts of 2026-11-29 reused it; kiln.log said only "Early startup asset pass
// completed in 487 ms", which does not tell a reused pass from one that ran.
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include "startup_pass.h"

static int failures = 0;

static void check(bool ok, const char* what, const std::string& detail = {}) {
    if (!ok) {
        std::printf("FAIL %s %s\n", what, detail.c_str());
        ++failures;
    }
}

using ksf::startup_pass::Kind;

// 2026-11-28 18:06:22 UTC, the pass HadToRegister's 2026-11-29 starts reused
constexpr int64_t kPass = 1795889182;
// 2026-11-29 23:40:37 UTC, the start of his report (ShroudForge's [backup] line of that start)
constexpr int64_t kStart = 1795995637;

static std::string record(std::string_view status, const std::string& completed) {
    return std::string(R"({"schemaVersion":1,"assets":{"schemaVersion":1,"status":")") + std::string(status) +
           R"(","phase":"startup","target":"enshrouded","fingerprint":"ab","completedAt":)" + completed +
           R"(,"mods":[{"id":"xhl-workshop-speed-20x","version":"1.1.0"}]},"other":{}})";
}

int main() {
    using namespace ksf::startup_pass;
    {
        // the pass of an earlier start, still current: no pass ran in this start
        const auto p = classify(record("applied", std::to_string(kPass)), kStart);
        check(p.kind == Kind::Reused, "reused: kind", word(p.kind));
        check(p.completed_at == kPass, "reused: time");
        check(std::string(word(p.kind)) == "reused", "reused: word");
        const auto text = line(p, 487);
        check(text.find("did not run in this start") != std::string::npos, "reused: line says no pass ran", text);
        check(text.find("2026-11-28 18:06 UTC") != std::string::npos, "reused: line names the pass's time", text);
        check(text.find("config.txt") != std::string::npos, "reused: line names a mod's own files", text);
    }
    {
        // a pass of this start (it ends after the start began)
        const auto p = classify(record("applied", std::to_string(kStart + 41)), kStart);
        check(p.kind == Kind::Ran, "ran: kind", word(p.kind));
        check(std::string(word(p.kind)) == "ran", "ran: word");
        const auto text = line(p, 41250);
        check(text.find("ran in this start") != std::string::npos, "ran: line", text);
        check(text.find("41 s") != std::string::npos, "ran: line says how long", text);
    }
    {
        // the same second as the start: this start's pass (an earlier start cannot have finished then)
        const auto p = classify(record("applied", std::to_string(kStart)), kStart);
        check(p.kind == Kind::Ran, "same second: ran", word(p.kind));
    }
    {
        // a pass of this start that failed: ShroudForge put the clean copy back (its record says failed)
        const auto p = classify(record("failed", std::to_string(kStart + 3)), kStart);
        check(p.kind == Kind::Ran && p.status == "failed", "failed now: ran, status failed", word(p.kind));
        check(line(p, 3000).find("failed") != std::string::npos, "failed now: line says failed", line(p, 3000));
    }
    {
        // no state file (no startup asset mod ever) and a state file without "assets": no pass, none to reuse
        check(classify(std::nullopt, kStart).kind == Kind::None, "no file: none");
        check(classify(R"({"schemaVersion":1})", kStart).kind == Kind::None, "no assets: none");
        check(std::string(word(Kind::None)) == "none", "none: word");
    }
    {
        // a state file that is there but empty, or could not be read (a sharing violation): not "no pass", unknown
        const auto p = classify(std::string_view(""), kStart);
        check(p.kind == Kind::Unknown, "empty or unreadable file: unknown", word(p.kind));
        check(line(p, 10).find("no startup asset mod is on") == std::string::npos, "empty file: line does not say none",
              line(p, 10));
    }
    {
        // anything else cannot be told: unknown, and the line says so instead of guessing
        check(classify(record("preparing", std::to_string(kStart + 1)), kStart).kind == Kind::Unknown, "preparing: unknown");
        check(classify(record("applied", "\"1795889182\""), kStart).kind == Kind::Unknown, "time as text: unknown");
        check(classify(R"({"assets":{"status":"applied"}})", kStart).kind == Kind::Unknown, "no time: unknown");
        check(classify(R"({"assets":"applied"})", kStart).kind == Kind::Unknown, "assets not an object: unknown");
        check(classify("{not json", kStart).kind == Kind::Unknown, "bad JSON: unknown");
        check(classify(record("applied", "-5"), kStart).kind == Kind::Unknown, "negative time: unknown");
        check(std::string(word(Kind::Unknown)) == "unknown", "unknown: word");
        const auto text = line(classify("{not json", kStart), 10);
        check(text.find("cannot tell") != std::string::npos, "unknown: line", text);
    }
    {
        // The record before the call against the record after it: ShroudForge rewrites "assets" in a pass ("preparing",
        // then "applied" or "failed" with that moment's completedAt) and leaves it as it is when it reuses one. That
        // holds when the PC's clock does not: the clock set back between two starts (a dual boot that keeps local time
        // in the hardware clock, a hand-set clock fixed later) puts an earlier pass "after" this start
        const std::string earlier = record("applied", std::to_string(kStart + 3600));
        const auto p = classify(earlier, earlier, kStart);
        check(p.kind == Kind::Reused, "clock set back between starts: the same record is reused", word(p.kind));
        check(p.completed_at == kStart + 3600, "clock set back: the record's time is still said");
        // and the clock set back during a pass (a time sync while it ran) puts this start's pass before the start
        const auto q = classify(record("applied", std::to_string(kPass)), record("applied", std::to_string(kStart - 30)), kStart);
        check(q.kind == Kind::Ran, "clock set back during the pass: a new record ran", word(q.kind));
    }
    {
        // the usual starts, by the records
        const std::string old = record("applied", std::to_string(kPass));
        check(classify(old, old, kStart).kind == Kind::Reused, "same record: reused");
        check(classify(old, record("applied", std::to_string(kStart + 41)), kStart).kind == Kind::Ran, "new record: ran");
        check(classify(old, record("failed", std::to_string(kStart + 3)), kStart).kind == Kind::Ran, "new failed record: ran");
        check(classify(std::nullopt, old, kPass - 41).kind == Kind::Ran, "first pass (no file before): ran");
        check(classify(std::string_view(R"({"schemaVersion":1})"), old, kPass - 41).kind == Kind::Ran,
              "first pass (no assets before): ran");
        // ShroudForge's other sections of the file (its helpers write them) do not count
        std::string other = old;
        other.replace(other.find(R"("other":{})"), 10, R"("other":{"windows":[1,2]})");
        check(classify(other, old, kStart).kind == Kind::Reused, "another section changed: still reused");
        // the record before cannot be read: the times decide, as without it
        check(classify(std::string_view(""), old, kStart).kind == Kind::Reused, "unreadable before, old record: reused");
        check(classify(std::string_view("{not json"), record("applied", std::to_string(kStart + 41)), kStart).kind == Kind::Ran,
              "bad JSON before, new record: ran");
        // what the record after says still decides none and unknown
        check(classify(old, std::nullopt, kStart).kind == Kind::None, "no file after: none");
        check(classify(old, std::string_view(""), kStart).kind == Kind::Unknown, "unreadable after: unknown");
        const std::string preparing = record("preparing", std::to_string(kStart + 1));
        check(classify(preparing, preparing, kStart).kind == Kind::Unknown, "preparing: unknown");
    }
    if (failures) return 1;
    std::printf("sf startup pass: all records as expected\n");
    return 0;
}
