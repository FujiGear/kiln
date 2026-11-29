// SPDX-License-Identifier: MIT
// registry.json's "assets" member (the Gate's asset registry, DESIGN 6.1 and 7.1; kiln.assets is its binder): spliced into the
// stage's report text, and kept current (review of G12). The stage writes registry.json at the start and with each later
// registry report; an asset layer that comes or goes in between (a Gate override, a mod's Assets call in OnLoad, a retexture
// applied after resources-ready, a VFX block declared later) moves kiln.assets' registry generation but no registry report,
// and in a start where no mod uses the registry no later report comes at all. So kiln.content looks at that generation from
// its tick, at most every 2 s (one call, no build), and when it differs from the one in the file rewrites registry.json with
// the newest report on its report writer's thread, never on the tick. Pure: no Windows, no Kiln state (stage_service.cpp has
// the calls; native/services/content/tests/assets_section_test.cpp the cases).
#pragma once
#include <cstdint>
#include <string>

namespace kc::registry::assets_section {

// The asset registry's JSON (an object) as registry.json's top-level "assets" member, before the report's last brace; the
// report is never parsed (it can be megabytes). A report with no closing brace, or rows that are no JSON object, leave the
// text as it is.
inline std::string splice(const std::string& text, const std::string& rows) {
    const size_t close = text.find_last_of('}');
    const size_t first = rows.find_first_not_of(" \t\r\n");
    if (close == std::string::npos || first == std::string::npos || rows[first] != '{') return text;
    const size_t before = close == 0 ? std::string::npos : text.find_last_not_of(" \t\r\n", close - 1);
    const bool empty = before == std::string::npos || text[before] == '{';
    return text.substr(0, close) + (empty ? "" : ",") + "\"assets\":" + rows + text.substr(close);
}

// When registry.json is written again for the asset registry. written(): a write put generation `g` in the file (every
// writer says so, the stage's reports too; the last one to land counts, so an older text landing last is seen and
// rewritten). due(): looked at from the tick; true at most once per `every_ms`, only once the start's report exists, only
// when the registry's generation differs from the file's and no rewrite is waiting; the caller then posts the rewrite and
// calls posted(), and the rewrite calls done() when it ran.
class Refresh {
   public:
    explicit Refresh(uint64_t every_ms = 2000) : every_(every_ms) {}
    bool due(uint64_t now_ms, bool started, uint64_t generation) { return look(now_ms) && wanted(started, generation); }
    // the two halves of due(), so a caller reads the generation only when it looks
    bool look(uint64_t now_ms) {
        if (now_ms < next_) return false;
        next_ = now_ms + every_;
        return true;
    }
    bool wanted(bool started, uint64_t generation) const { return started && generation != 0 && generation != in_file_ && !waiting_; }
    void posted() { waiting_ = true; }
    void done() { waiting_ = false; }
    void written(uint64_t generation) { in_file_ = generation; }
    uint64_t in_file() const { return in_file_; }

   private:
    uint64_t every_ = 2000, next_ = 0, in_file_ = 0;
    bool waiting_ = false;
};

}  // namespace kc::registry::assets_section
