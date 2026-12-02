// SPDX-License-Identifier: MIT
// The "saves" section of the server world's tick-stats.jsonl (saves-io, the patch after 0.2.0-dev.32.11): what the saves of
// the last minute cost, so a slow disk shows there plainly (a player's D: had renames of 3 to 6 s and forced writes of
// seconds, and nothing said so but a few log lines). Pure and host-tested (tests/io_stats_test.cpp); saves.cpp feeds it:
//  - Kiln.Saves' writer, one sample per job (kiln.internal.saves.io report, saves_io_internal.h): files written, forced and
//    written through, its time in the queue and at the disk, its slowest file operation;
//  - the world writes on the Save2Thread: how many waited for the writer, how long, how many went ahead of it;
//  - the pump on the tick thread (Kiln.Saves' managed work per save event, and every 25 steps): calls, total and longest.
// section() is called once a minute by the tick-stats line; it returns one JSON object (or "" for a minute with nothing in
// it) and starts the next window.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

#include "saves_io_internal.h"

namespace ksaves {

class IoStats {
public:
    // One job of the writer is done. Any thread. False: a sample of an older, smaller layout or an unknown kind.
    bool job(const KilnSavesIoSample& s) {
        if (s.size < sizeof(KilnSavesIoSample) || s.kind < KILN_SAVES_IO_STAGING || s.kind > KILN_SAVES_IO_SIDECAR) return false;
        std::lock_guard lk(mu_);
        Jobs& j = jobs_[s.kind - 1];
        ++j.n;
        j.files += s.files;
        j.forced += s.forced;
        j.through += s.through;
        if (s.flags & KILN_SAVES_IO_INLINE) ++j.inline_;
        if (s.flags & KILN_SAVES_IO_FAILED) ++j.failed;
        j.ms += clean(s.work_ms);
        j.max_ms = std::max(j.max_ms, clean(s.work_ms));
        j.queued_max_ms = std::max(j.queued_max_ms, clean(s.queued_ms));
        if (clean(s.worst_ms) > worst_ms_) {
            worst_ms_ = clean(s.worst_ms);
            worst_kind_ = s.kind;
            size_t n = 0;
            for (; n < sizeof worst_ - 1 && n < sizeof s.worst && s.worst[n]; ++n) worst_[n] = s.worst[n];
            worst_[n] = 0;
        }
        return true;
    }

    // A world write on the Save2Thread: `waited` when it had to wait for the writer's staging (`ms`), `ahead` when it went
    // ahead of the writer (its wait ran out, or the writer was still behind).
    void world_write(bool waited, double ms, bool ahead) {
        std::lock_guard lk(mu_);
        ++writes_;
        if (waited) {
            ++waited_;
            wait_ms_ += clean(ms);
            wait_max_ms_ = std::max(wait_max_ms_, clean(ms));
        }
        if (ahead) ++ahead_;
    }

    // One call of Kiln.Saves' pump on the tick thread.
    void pump(double ms) {
        std::lock_guard lk(mu_);
        ++pumps_;
        pump_ms_ += clean(ms);
        pump_max_ms_ = std::max(pump_max_ms_, clean(ms));
    }

    // The window's JSON object ("" when nothing was counted in it); the next window starts empty.
    std::string section() {
        std::lock_guard lk(mu_);
        std::string out;
        static constexpr const char* kNames[3] = {"stagings", "confirmations", "sidecars"};
        for (int k = 0; k < 3; ++k) {
            const Jobs& j = jobs_[k];
            if (!j.n) continue;
            char b[320];
            std::snprintf(b, sizeof b,
                          "\"%s\":{\"n\":%u,\"files\":%u,\"forced\":%u,\"through\":%u,\"ms\":%.1f,\"max_ms\":%.1f,"
                          "\"queued_max_ms\":%.1f,\"inline\":%u,\"failed\":%u}",
                          kNames[k], j.n, j.files, j.forced, j.through, j.ms, j.max_ms, j.queued_max_ms, j.inline_, j.failed);
            add(out, b);
        }
        if (worst_kind_) {
            char b[160];
            std::snprintf(b, sizeof b, "\"worst\":{\"ms\":%.1f,\"in\":\"%s\",\"op\":\"", worst_ms_, kNames[worst_kind_ - 1]);
            add(out, b);
            for (const char* c = worst_; *c; ++c) out += (*c >= 0x20 && *c < 0x7F && *c != '"' && *c != '\\') ? *c : '?';
            out += "\"}";
        }
        if (writes_) {
            char b[200];
            std::snprintf(b, sizeof b, "\"world_writes\":{\"n\":%u,\"waited\":%u,\"wait_ms\":%.1f,\"wait_max_ms\":%.1f,\"went_ahead\":%u}",
                          writes_, waited_, wait_ms_, wait_max_ms_, ahead_);
            add(out, b);
        }
        if (pumps_) {
            char b[120];
            std::snprintf(b, sizeof b, "\"pump\":{\"n\":%u,\"ms\":%.1f,\"max_ms\":%.1f}", pumps_, pump_ms_, pump_max_ms_);
            add(out, b);
        }
        reset();
        return out.empty() ? out : "{" + out + "}";
    }

private:
    void reset() {  // under mu_
        for (Jobs& j : jobs_) j = Jobs{};
        worst_ms_ = 0;
        worst_kind_ = 0;
        worst_[0] = 0;
        writes_ = waited_ = ahead_ = pumps_ = 0;
        wait_ms_ = wait_max_ms_ = pump_ms_ = pump_max_ms_ = 0;
    }

    static double clean(double ms) { return ms > 0 && ms < 1e9 ? ms : 0; }  // never NaN, negative or absurd in the JSON

    static void add(std::string& out, const char* field) {
        if (!out.empty()) out += ',';
        out += field;
    }

    struct Jobs {
        uint32_t n = 0, files = 0, forced = 0, through = 0, inline_ = 0, failed = 0;
        double ms = 0, max_ms = 0, queued_max_ms = 0;
    };

    std::mutex mu_;
    Jobs jobs_[3];
    double worst_ms_ = 0;
    uint32_t worst_kind_ = 0;
    char worst_[48]{};
    uint32_t writes_ = 0, waited_ = 0, ahead_ = 0, pumps_ = 0;
    double wait_ms_ = 0, wait_max_ms_ = 0, pump_ms_ = 0, pump_max_ms_ = 0;
};

}  // namespace ksaves
