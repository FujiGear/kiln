// SPDX-License-Identifier: MIT
// kiln.ui.hudline's rules without the game (abi/services/kiln_ui_hudline.h; ui_native_hudline.cpp gives them the game):
// the lines waiting for the HUD, the lines on screen and their time, the banners waiting for the game's ring and those in
// it, and the texts the game is handed. Plain C++, no game memory and no clock of its own, so
// native/core/tests/ui_values_test.cpp runs it on the build machine.
//
//   post / post_banner   any thread (a lock): a line or banner joins its queue, at most kWaiting of each waiting
//   frame(now)           the game's UI thread, once per HUD frame (LootLogWindow's update call): a line whose time on
//                        screen is over goes; waiting lines come on screen in order while their rows fit in kRows; texts
//                        nothing holds any more go (Texts below). True when a line is on screen: the column then opens
//                        for Kiln's lines.
//   draw(now, fn)        the UI thread, in the same frame (the draw call): fn(row) for each row on screen, in order. A
//                        line's time counts only while it is drawn: it starts at its first draw (a line posted under a
//                        menu, where the HUD's window is not built, shows when the menu closes) and a gap of more than
//                        kGapMs between two draws (a menu opened while it was up) does not count either.
//   next_banner()        the UI thread: the oldest banner, taken out; the caller pushes it into the game's ring and says
//                        where (in_ring), or gives it back (unpush_banner)
//   ring_seen(...)       the UI thread: the game's ring as it is now; a banner the game has popped lets go of its text
//
// Texts are Kiln's own copies, not kiln.ui.values' process-lifetime store: that store frees nothing and is shared by every
// provider (65,536 strings in all), and a mod that posts a new text every second (a timer) would fill it. One copy per
// distinct text, held by the lines and banners that use it: waiting, on screen, or in the game's centre ring until the
// game has popped it (the game keeps the pointer, not the bytes, and a banner can wait minutes behind others). A text
// nothing holds goes kKeepFrames HUD frames and kKeepMs after it was let go (the frame that drew it last may still be
// read). In use at once there are at most kWaiting * kRowsPerLine + kRows + kWaiting + 64 (the ring) texts, so kTexts is
// only reached by texts waiting to go; a post that needs one more is refused, and nothing in use is ever freed.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kiln::uivalues::hudline {

inline constexpr size_t kRows = 6;           // KILN_UI_HUDLINE_ROWS: rows on screen at once
inline constexpr size_t kRowsPerLine = 4;    // a notice has at most four lines (Kiln.Blocks' NoticeText)
inline constexpr size_t kWaiting = 8;        // KILN_UI_HUDLINE_WAITING
inline constexpr uint32_t kMinTenths = 10, kMaxTenths = 300;
inline constexpr double kGapMs = 1000;       // a longer gap between two draws was not on screen
inline constexpr size_t kTexts = 256;        // texts kept at most (in use, or let go and not gone yet)
inline constexpr uint64_t kKeepFrames = 4;   // a text nothing holds stays this many HUD frames...
inline constexpr double kKeepMs = 1000;      // ...and this long

// The game's hash of a text: FNV-1a 64 over signed bytes (as kiln.ui.values' text::fnv64).
inline uint64_t fnv64(const char* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(p[i])));
        h *= 0x100000001b3ull;
    }
    return h;
}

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
    // False: kWaiting lines wait already, the line has no row, or kTexts texts are kept.
    bool post(const std::vector<std::string_view>& texts, uint32_t tenths) {
        if (texts.empty()) return false;
        std::lock_guard lk(mu_);
        if (waiting_.size() >= kWaiting) return false;
        Line l;
        const size_t n = texts.size() < kRowsPerLine ? texts.size() : kRowsPerLine;
        l.rows.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            Row r;
            if (!acquire(texts[i], &r)) {
                for (const Row& x : l.rows) release(x);
                return false;
            }
            l.rows.push_back(r);
        }
        l.tenths = tenths < kMinTenths ? kMinTenths : tenths > kMaxTenths ? kMaxTenths : tenths;
        l.serial = ++serial_;
        waiting_.push_back(std::move(l));
        return true;
    }

    bool post_banner(std::string_view text) {
        std::lock_guard lk(mu_);
        if (banners_.size() >= kWaiting) return false;
        Row r;
        if (!acquire(text, &r)) return false;
        banners_.push_back(r);
        return true;
    }

    // UI thread: one HUD frame. True when a line is on screen now; *banners (optional): a banner waits or is in the
    // game's ring (the caller looks at the ring only then).
    bool frame(double now, bool* banners = nullptr) {
        std::lock_guard lk(mu_);
        ++frames_;
        now_ = now;
        for (auto it = shown_.begin(); it != shown_.end();) {
            if (it->last_ms >= 0 && it->shown_ms >= it->tenths * 100.0) {
                shown_rows_ -= it->rows.size();
                for (const Row& r : it->rows) release(r);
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
        if (retiring_) purge();
        if (banners) *banners = !banners_.empty() || !ring_.empty();
        return !shown_.empty();
    }

    // UI thread, after frame() in the same HUD frame: fn(row) for every row on screen, oldest line first. fn returns false
    // to stop (a draw faulted): the rest of the frame draws nothing more. No allocation: at most kRows rows show.
    template <class Fn>
    void draw(double now, Fn&& fn) {
        Row rows[kRows];
        size_t n = 0;
        {
            std::lock_guard lk(mu_);
            for (Line& l : shown_) {
                if (l.last_ms < 0) ++drawn_;
                else if (now > l.last_ms && now - l.last_ms <= kGapMs) l.shown_ms += now - l.last_ms;
                l.last_ms = now;
                for (const Row& r : l.rows)
                    if (n < kRows) rows[n++] = r;
            }
        }
        // the bytes stay: only frame() and clear_lines(), on this thread, let a text go, and never at once
        for (size_t i = 0; i < n; ++i)
            if (!fn(rows[i])) return;
    }

    // UI thread: the oldest waiting banner (false: none).
    bool next_banner(Row* out) {
        std::lock_guard lk(mu_);
        if (banners_.empty()) return false;
        *out = banners_.front();
        banners_.pop_front();
        return true;
    }

    // A banner taken by next_banner that could not go into the game's ring after all goes back to the front.
    void unpush_banner(const Row& r) {
        std::lock_guard lk(mu_);
        banners_.push_front(r);
    }

    // The banner taken by next_banner went into the game's ring `ring` at position `seq` (the ring's head before the
    // push): its text stays until ring_seen says the game has popped it.
    void in_ring(const Row& r, uintptr_t ring, uint64_t seq) {
        std::lock_guard lk(mu_);
        ring_.push_back({r, ring, seq});
        ++pushed_;
    }

    // UI thread: the game's ring `ring` with its head and tail now. A banner the game has popped (the tail is past it),
    // or one of a ring that is gone (another address, or counters that started again), lets go of its text.
    void ring_seen(uintptr_t ring, uint64_t head, uint64_t tail) {
        std::lock_guard lk(mu_);
        for (auto it = ring_.begin(); it != ring_.end();) {
            if (it->ring != ring || tail > it->seq || head < it->seq) {
                release(it->row);
                it = ring_.erase(it);
            } else {
                ++it;
            }
        }
    }

    struct Counts {
        uint32_t waiting = 0, shown = 0, rows = 0, banners = 0, in_ring = 0, texts = 0;
        uint64_t drawn = 0, gone = 0, pushed = 0;
    };
    Counts counts() const {
        std::lock_guard lk(mu_);
        return {static_cast<uint32_t>(waiting_.size()), static_cast<uint32_t>(shown_.size()), static_cast<uint32_t>(shown_rows_),
                static_cast<uint32_t>(banners_.size()), static_cast<uint32_t>(ring_.size()), static_cast<uint32_t>(texts_.size()),
                drawn_, gone_, pushed_};
    }

    // UI thread: the lines go (the lines were turned off). Banners are not touched: the game may hold some in its ring.
    void clear_lines() {
        std::lock_guard lk(mu_);
        for (const Line& l : waiting_)
            for (const Row& r : l.rows) release(r);
        for (const Line& l : shown_)
            for (const Row& r : l.rows) release(r);
        waiting_.clear();
        shown_.clear();
        shown_rows_ = 0;
    }

private:
    struct Text {
        std::unique_ptr<char[]> bytes;
        uint64_t n = 0, fnv = 0;
        uint32_t refs = 0;
        uint64_t let_go_frame = 0;  // when the last holder let go
        double let_go_ms = 0;
    };
    struct InRing {
        Row row;
        uintptr_t ring = 0;
        uint64_t seq = 0;
    };

    // mu_ held. The text's copy for one more holder; false: kTexts texts are kept (or the text is empty).
    bool acquire(std::string_view s, Row* out) {
        if (s.empty()) return false;
        Text* t = nullptr;
        if (const auto it = texts_.find(s); it != texts_.end()) {
            t = it->second.get();
            if (t->refs++ == 0) --retiring_;
        } else {
            if (texts_.size() >= kTexts) return false;
            auto made = std::make_unique<Text>();
            made->bytes.reset(new char[s.size()]);
            std::memcpy(made->bytes.get(), s.data(), s.size());
            made->n = s.size();
            made->fnv = fnv64(made->bytes.get(), s.size());
            made->refs = 1;
            t = made.get();
            texts_.emplace(std::string_view(t->bytes.get(), s.size()), std::move(made));
        }
        *out = Row{t->bytes.get(), t->n, t->fnv};
        return true;
    }

    // mu_ held. One holder lets go; the text goes later (purge).
    void release(const Row& r) {
        const auto it = texts_.find(std::string_view(r.p, r.n));
        if (it == texts_.end()) return;
        Text& t = *it->second;
        if (t.refs && --t.refs == 0) {
            t.let_go_frame = frames_;
            t.let_go_ms = now_;
            ++retiring_;
        }
    }

    // mu_ held, UI thread (frame): the texts nothing has held for kKeepFrames frames and kKeepMs go.
    void purge() {
        for (auto it = texts_.begin(); it != texts_.end();) {
            const Text& t = *it->second;
            if (t.refs == 0 && frames_ - t.let_go_frame >= kKeepFrames && now_ - t.let_go_ms >= kKeepMs) {
                it = texts_.erase(it);
                --retiring_;
            } else {
                ++it;
            }
        }
    }

    mutable std::mutex mu_;
    std::deque<Line> waiting_, shown_;
    std::deque<Row> banners_;
    std::deque<InRing> ring_;
    std::unordered_map<std::string_view, std::unique_ptr<Text>> texts_;  // keys view the texts' own bytes
    size_t shown_rows_ = 0, retiring_ = 0;
    uint64_t frames_ = 0;
    double now_ = 0;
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
