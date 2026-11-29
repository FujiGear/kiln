// SPDX-License-Identifier: MIT
// kiln.ui.hudline's rules without the game (abi/services/kiln_ui_hudline.h; ui_native_hudline.cpp gives them the game):
// the lines waiting for the HUD, the lines on screen and their time, the banners waiting for the game's ring. Plain C++,
// no game memory and no clock of its own, so native/core/tests/ui_values_test.cpp runs it on the build machine.
//
//   post / post_banner   any thread (a lock): a line or banner joins its queue, at most kWaiting of each waiting
//   frame(now)           the game's UI thread, once per HUD frame (LootLogWindow's update call): a line whose time on
//                        screen is over goes; waiting lines come on screen in order while their rows fit in kRows.
//                        True when a line is on screen: the column then opens for Kiln's lines.
//   draw(now, fn)        the UI thread, in the same frame (the draw call): fn(row) for each row on screen, in order. A
//                        line's time counts only while it is drawn: it starts at its first draw (a line posted under a
//                        menu, where the HUD's window is not built, shows when the menu closes) and a gap of more than
//                        kGapMs between two draws (a menu opened while it was up) does not count either.
//   next_banner()        the UI thread: the oldest banner, taken out (the caller pushed it into the game's ring)
//
// The rows' bytes belong to kiln.ui.values' process-lifetime text store: nothing here owns or frees them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace kiln::uivalues::hudline {

inline constexpr size_t kRows = 6;           // KILN_UI_HUDLINE_ROWS: rows on screen at once
inline constexpr size_t kRowsPerLine = 4;    // a notice has at most four lines (Kiln.Blocks' NoticeText)
inline constexpr size_t kWaiting = 8;        // KILN_UI_HUDLINE_WAITING
inline constexpr uint32_t kMinTenths = 10, kMaxTenths = 300;
inline constexpr double kGapMs = 1000;       // a longer gap between two draws was not on screen

struct Row {  // the game's string view: UTF-8 bytes, byte length (no NUL needed), signed-byte FNV-1a 64
    const char* p = nullptr;
    uint64_t n = 0;
    uint64_t fnv = 0;
};

struct Line {
    std::vector<Row> rows;
    uint32_t tenths = 50;
    double shown_ms = 0;     // time on screen so far
    double last_ms = -1;     // the last draw (-1: never drawn)
    uint64_t serial = 0;
};

class Queue {
public:
    // False: kWaiting lines wait already (or the line has no row).
    bool post(std::vector<Row> rows, uint32_t tenths) {
        if (rows.empty()) return false;
        std::lock_guard lk(mu_);
        if (waiting_.size() >= kWaiting) return false;
        Line l;
        l.rows = std::move(rows);
        if (l.rows.size() > kRowsPerLine) l.rows.resize(kRowsPerLine);
        l.tenths = tenths < kMinTenths ? kMinTenths : tenths > kMaxTenths ? kMaxTenths : tenths;
        l.serial = ++serial_;
        waiting_.push_back(std::move(l));
        return true;
    }

    bool post_banner(const Row& text) {
        std::lock_guard lk(mu_);
        if (banners_.size() >= kWaiting) return false;
        banners_.push_back(text);
        return true;
    }

    // UI thread: one HUD frame. True when a line is on screen now.
    bool frame(double now) {
        std::lock_guard lk(mu_);
        for (auto it = shown_.begin(); it != shown_.end();) {
            if (it->last_ms >= 0 && it->shown_ms >= it->tenths * 100.0) {
                shown_rows_ -= it->rows.size();
                it = shown_.erase(it);
                ++gone_;
            } else {
                ++it;
            }
        }
        while (!waiting_.empty() && shown_rows_ + waiting_.front().rows.size() <= kRows) {
            shown_rows_ += waiting_.front().rows.size();
            shown_.push_back(std::move(waiting_.front()));
            waiting_.pop_front();
        }
        (void)now;
        return !shown_.empty();
    }

    // UI thread, after frame() in the same HUD frame: fn(row) for every row on screen, oldest line first. fn returns false
    // to stop (a draw faulted): the rest of the frame draws nothing more.
    template <class Fn>
    void draw(double now, Fn&& fn) {
        std::vector<Row> rows;
        {
            std::lock_guard lk(mu_);
            for (Line& l : shown_) {
                if (l.last_ms < 0) ++drawn_;
                else if (now > l.last_ms && now - l.last_ms <= kGapMs) l.shown_ms += now - l.last_ms;
                l.last_ms = now;
                rows.insert(rows.end(), l.rows.begin(), l.rows.end());
            }
        }
        for (const Row& r : rows)
            if (!fn(r)) return;
    }

    // UI thread: the oldest waiting banner (false: none).
    bool next_banner(Row* out) {
        std::lock_guard lk(mu_);
        if (banners_.empty()) return false;
        *out = banners_.front();
        banners_.pop_front();
        ++pushed_;
        return true;
    }

    // A banner taken by next_banner that could not go into the game's ring after all goes back to the front.
    void unpush_banner(const Row& r) {
        std::lock_guard lk(mu_);
        banners_.push_front(r);
        if (pushed_) --pushed_;
    }

    struct Counts {
        uint32_t waiting = 0, shown = 0, rows = 0, banners = 0;
        uint64_t drawn = 0, gone = 0, pushed = 0;
    };
    Counts counts() const {
        std::lock_guard lk(mu_);
        return {static_cast<uint32_t>(waiting_.size()), static_cast<uint32_t>(shown_.size()), static_cast<uint32_t>(shown_rows_),
                static_cast<uint32_t>(banners_.size()), drawn_, gone_, pushed_};
    }

    // Lines and banners go (the kind was turned off; tests).
    void clear() {
        std::lock_guard lk(mu_);
        waiting_.clear();
        shown_.clear();
        banners_.clear();
        shown_rows_ = 0;
    }

private:
    mutable std::mutex mu_;
    std::deque<Line> waiting_, shown_;
    std::deque<Row> banners_;
    size_t shown_rows_ = 0;
    uint64_t serial_ = 0, drawn_ = 0, gone_ = 0, pushed_ = 0;
};

// A text's rows: split at '\n', empty rows left out, as byte ranges into `text` (the caller joins the rows beyond
// kRowsPerLine into the last one).
struct Span {
    size_t at = 0, len = 0;
};
inline std::vector<Span> split_rows(const char* text, size_t n) {
    std::vector<Span> out;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && text[i] != '\n') continue;
        if (i > start) out.push_back({start, i - start});
        start = i + 1;
    }
    return out;
}

}  // namespace kiln::uivalues::hudline
