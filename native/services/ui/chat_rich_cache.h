// SPDX-License-Identifier: MIT
// kiln.ui's rich chat lines (GitHub #44 phase 2, out/chat-design/DESIGN.md 4.1 and 10): the client's cache of RichLines
// by line id, the UI thread's pins, the crash guard and the switches. Pure and header-only (no Windows, no game memory);
// chat_rich.cpp holds the locks and does the file and game work.
//
// Cache: {server link, id} -> the decoded line. One link at a time (a new link forgets the old one's lines: ids are per
// server and per recipient); the last kCacheLines lines or kCacheMs, whichever ends first. A line whose RichLine has not
// arrived shows the game's plain line and turns rich when it lands (the HUD draws every frame).
//
// Pins: the UI thread holds every entry it used in a frame for kPinFrames frames, so a line the render thread forgets
// (reset, eviction) keeps its markup alive while the game may still read it (the text object borrows its text).
//
// Crash guard (the menu-scroll pattern, simpler): kiln/state/chat-rich.trying is written before the first substituted
// line of a start that has not passed its trial, and removed after kTrialFrames UI frames that drew substituted lines, or
// after kIdleFrames frames without one (the trial goes on at the next line), or at an orderly exit. A start that finds
// the marker (the game ended while Kiln's lines were being drawn) leaves rich lines and line colours off for that start
// and removes it, so the next start tries again.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "chat_rich_markup.h"
#include "chat_rich_wire.h"

namespace kui::chat_rich {

inline constexpr size_t kCacheLines = 512;
inline constexpr uint64_t kCacheMs = 10ull * 60 * 1000;
inline constexpr size_t kPinFrames = 4;
inline constexpr uint32_t kTrialFrames = 48;
inline constexpr uint32_t kIdleFrames = 8;

struct Entry {
    RichLine line;
    uint64_t arrived_ms = 0;
    // UI thread only, once the vocabulary is final (chat_rich.cpp): the markup, built once.
    bool built = false;
    bool ok = false;          // markup is usable
    bool extensions = false;  // a cached extension tag needs live parser hooks
    std::string markup;
    uint64_t hash = 0;        // the game's GameText hash of markup
    bool line_colour = false; // the root's colour, for the text object
    uint32_t rgb = 0;
};

// The game's GameText hash: FNV-1a 64 over the bytes, each sign-extended (as the game hashes its UI strings; the
// main menu footer's line, menu_footer.cpp, since 0.2.0-dev.29).
inline uint64_t text_hash(const char* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(p[i])));
        h *= 0x100000001b3ull;
    }
    return h;
}

// UI thread, the first time the game draws the line once the vocabulary is final: its markup and colour, built once
// (never rebuilt: the game may still hold the markup of an earlier frame; Pins keep the entry alive).
inline void prepare(Entry& e, const Vocabulary& v, const BuildOptions& o) {
    if (e.built) {
        // Never replace borrowed markup. A faulted extension lookup makes just these cached lines fall back to plain.
        if (e.extensions && !(v.extensions && o.extensions)) e.ok = false;
        return;
    }
    e.built = true;
    Built b;
    e.ok = build(e.line, v, o, &b);
    e.line_colour = !e.line.nodes.empty() && colour_rgb(e.line.nodes[0].colour, &e.rgb);  // a plain line keeps it too
    if (e.ok) {
        e.extensions = b.extensions;
        e.markup = std::move(b.markup);
        e.hash = text_hash(e.markup.data(), e.markup.size());
    }
}

class Cache {
public:
    uint32_t link() const { return link_; }
    size_t size() const { return map_.size(); }

    // Forgets every line; `link` is the server link the next lines belong to.
    void reset(uint32_t link) {
        map_.clear();
        order_.clear();
        link_ = link;
    }

    // Adds a decoded line for `link` (another link than the current one: reset first). The same id again replaces it.
    void put(uint32_t link, std::shared_ptr<Entry> e, uint64_t now) {
        if (!e) return;
        if (link != link_) reset(link);
        const uint32_t id = e->line.id;
        e->arrived_ms = now;
        if (auto it = map_.find(id); it != map_.end()) {
            order_.erase(it->second.second);
            map_.erase(it);
        }
        order_.push_back(id);
        map_.emplace(id, std::make_pair(std::move(e), std::prev(order_.end())));
        while (map_.size() > kCacheLines) {
            map_.erase(order_.front());
            order_.pop_front();
        }
    }

    // The line `id` of the current link, or null (unknown, or older than kCacheMs: then forgotten).
    std::shared_ptr<Entry> find(uint32_t id, uint64_t now) {
        auto it = map_.find(id);
        if (it == map_.end()) return nullptr;
        if (now - it->second.first->arrived_ms > kCacheMs) {
            order_.erase(it->second.second);
            map_.erase(it);
            return nullptr;
        }
        return it->second.first;
    }

private:
    uint32_t link_ = 0;
    std::list<uint32_t> order_;  // arrival order, oldest first
    std::unordered_map<uint32_t, std::pair<std::shared_ptr<Entry>, std::list<uint32_t>::iterator>> map_;
};

// UI thread: the entries used in the last kPinFrames frames.
class Pins {
public:
    void hold(std::shared_ptr<Entry> e) {
        if (e) ring_[at_].push_back(std::move(e));
    }
    // After each UI frame: the oldest frame's pins go.
    void frame() {
        at_ = (at_ + 1) % kPinFrames;
        ring_[at_].clear();
    }
    size_t held() const {
        size_t n = 0;
        for (const auto& v : ring_) n += v.size();
        return n;
    }

private:
    std::array<std::vector<std::shared_ptr<Entry>>, kPinFrames> ring_;
    size_t at_ = 0;
};

struct Guard {
    bool passed = false;   // this process drew kTrialFrames frames of substituted lines
    bool on_disk = false;  // the marker is (being) written and not cleared
    bool busy = false;     // a substituted line was drawn in this UI frame
    uint32_t frames = 0, idle = 0;
};

// Before a substituted line: true when the marker must be written now (the caller writes it before going on; when that
// fails, rich lines go off).
constexpr bool guard_begin(Guard& g) {
    if (g.passed) return false;
    g.busy = true;
    if (g.on_disk) return false;
    g.on_disk = true;
    return true;
}

// After each UI frame: true when the marker may go now.
constexpr bool guard_frame(Guard& g) {
    const bool busy = g.busy;
    g.busy = false;
    if (g.passed) return false;
    if (busy) {
        g.idle = 0;
        if (++g.frames < kTrialFrames) return false;
        g.passed = true;
        const bool was = g.on_disk;
        g.on_disk = false;
        return was;
    }
    if (!g.on_disk) return false;
    if (++g.idle < kIdleFrames) return false;
    g.idle = 0;
    g.on_disk = false;
    return true;
}

// The process exits in order (on_unload): true when the marker may go.
constexpr bool guard_exit(Guard& g) {
    if (!g.on_disk) return false;
    g.on_disk = false;
    return true;
}

// A switch: the environment's 1 or 0 wins (env < 0: unset), else kiln.json's value (its default when missing).
constexpr bool switch_on(int env, bool json) { return env >= 0 ? env == 1 : json; }

// The Caps flags (kiln:chatlines message 1; KILN_UI_CHAT_FEATURE_*): what this client's chat can show now.
inline constexpr uint32_t kFeatureRich = 1u << 0, kFeatureLineColour = 1u << 1;
constexpr uint32_t features(bool rich, bool line_colour) {
    return (rich ? kFeatureRich : 0u) | (rich && line_colour ? kFeatureLineColour : 0u);
}

}  // namespace kui::chat_rich
