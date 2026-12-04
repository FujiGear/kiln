// SPDX-License-Identifier: MIT
// kiln.ui: Kiln's pointer while a Kiln screen has the mouse (input.cpp input_replay), the rules without a window. Plain
// logic, no windows.h: host test tests/pointer_space_test.cpp. Since 0.2.0-dev.32.17 (Ugano27: clicks in Kiln's menus
// did not land where the drawn cursor was).
//  - One pointer: Dear ImGui draws Kiln's cursor at io.MousePos and hit-tests a press at io.MousePos, so the pointer
//    Kiln feeds it is both. A button message carries its button only: its own position (lParam, the system cursor) never
//    moves the press away from the drawn cursor.
//  - Space: Kiln draws in the swapchain's pixels (io.DisplaySize) and the window's mouse messages (WM_MOUSEMOVE, a raw
//    absolute record after ScreenToClient, the Win32 backend's position) come in the window's client coordinates. The
//    two are the same on a normal setup; where Windows scales the window (a "System" or "System (Enhanced)" DPI override:
//    a 3840x2160 picture, a 2560x1440 client area at 150 %) a position is mapped onto the swapchain. Exactly the
//    identity when the client area equals the swapchain, or either is unknown.
//  - Raw-only presses: the game registers raw mouse input without RIDEV_NOLEGACY, so a left or right press comes as a
//    WM_INPUT record and as a button message, but a press made while the system cursor is outside the game window (a
//    second monitor; Kiln lifts the game's cursor clip while it has the mouse) reaches the window as its raw record only.
//    RawButtons pairs the two sources with mouse_press.h's Twins (the same button and transition within kTolMs of message
//    time): a message is fed at once; a record waits up to kRawWaitMs (wall time) for its message, and is fed itself only
//    when none came. Either way a physical press reaches Dear ImGui once.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

#include "mouse_press.h"

namespace kui::pointer {

// The window's client area (in its mouse messages' coordinates) and Dear ImGui's display (the swapchain's pixels).
struct Space {
    int32_t client_w = 0, client_h = 0;  // 0: not known
    float display_w = 0, display_h = 0;  // 0 or less: not known

    bool identity() const {
        if (client_w <= 0 || client_h <= 0 || !(display_w > 0) || !(display_h > 0)) return true;
        if (!std::isfinite(display_w) || !std::isfinite(display_h)) return true;
        return static_cast<float>(client_w) == display_w && static_cast<float>(client_h) == display_h;
    }
    // A client position on the display; the identity returns it unchanged.
    float map_x(float x) const { return identity() ? x : x * display_w / static_cast<float>(client_w); }
    float map_y(float y) const { return identity() ? y : y * display_h / static_cast<float>(client_h); }
    // The same for a message's whole-pixel position (rounded to the nearest pixel: a WM_MOUSEMOVE's lParam).
    int32_t map_px(int32_t x) const {
        return identity() ? x : static_cast<int32_t>(std::lround(static_cast<double>(x) * display_w / client_w));
    }
    int32_t map_py(int32_t y) const {
        return identity() ? y : static_cast<int32_t>(std::lround(static_cast<double>(y) * display_h / client_h));
    }
};

// The client size as one 64-bit word, for the window thread to publish (WM_SIZE) and the render thread to read.
inline uint64_t pack_size(int32_t w, int32_t h) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(w)) << 32) | static_cast<uint32_t>(h);
}
inline int32_t size_w(uint64_t s) { return static_cast<int32_t>(static_cast<uint32_t>(s >> 32)); }
inline int32_t size_h(uint64_t s) { return static_cast<int32_t>(static_cast<uint32_t>(s)); }
// A WM_SIZE's client size is kept unless the window was minimised (SIZE_MINIMIZED: 0x0) or a side is 0.
inline bool usable_size(uint32_t wm_size_kind, int32_t w, int32_t h) { return wm_size_kind != 1 && w > 0 && h > 0; }

constexpr uint64_t kRawWaitMs = 100;  // how long a raw left/right transition waits for its window message (wall time)

// Left (0) and right (1) transitions from raw records and window messages, paired (see the top of this file).
class RawButtons {
public:
    struct Press {
        int button = 0;     // 0 left, 1 right (Dear ImGui's numbers)
        bool down = false;
        float x = -1, y = -1;  // Kiln's pointer when the record came (-1: none)
        uint32_t time = 0;     // the record's message time
    };
    // A window message's transition at message time `time`: true = feed it. Waiting records earlier in source
    // order than its twin (or its release), and records older than kTolMs, go to `before` first, in order.
    bool message(int button, bool down, uint32_t time, std::vector<Press>* before) {
        const uint32_t kind = kind_of(button, down);
        // Fed raw transitions precede every still-pending record. A late message for the first click must
        // consume that lead before looking at a nearby second click waiting in pending_.
        if (twins_.follow(mouse::Source::Message, kind, 0, time, true).matched) return false;
        auto twin = pending_.end();
        for (auto it = pending_.begin(); it != pending_.end(); ++it) {
            if (it->kind == kind && apart(it->time, time) <= mouse::kTolMs) {
                twin = it;  // the oldest eligible transition: do not steal the next fast click's twin
                break;
            }
        }
        if (twin != pending_.end()) {
            // A message's matching release must never overtake its waiting raw-only press. Preserve raw
            // source order even within kTolMs; any late message for a transition fed here follows its twin.
            const size_t earlier = static_cast<size_t>(twin - pending_.begin());
            for (size_t i = 0; i < earlier; ++i) take_front(before);
            pending_.pop_front();  // its record: this message stands for both
            return true;
        }
        if (!down) {
            // The release may have no raw twin at all. A waiting press of this button still precedes it.
            auto press = std::find_if(pending_.begin(), pending_.end(), [button](const Pending& p) {
                return p.button == button && p.down;
            });
            if (press != pending_.end()) {
                const size_t count = static_cast<size_t>(press - pending_.begin()) + 1;
                for (size_t i = 0; i < count; ++i) take_front(before);
            }
        }
        flush_older(time, before);
        if (twins_.follow(mouse::Source::Message, kind, 0, time, true).matched) return false;  // its record was fed already
        twins_.lead(mouse::Source::Message, kind, 0, time, false);
        return true;
    }
    // A raw record's transition at message time `time`, seen at wall time `wall` with Kiln's pointer at (x, y).
    void raw(int button, bool down, uint32_t time, uint64_t wall, float x, float y) {
        const uint32_t kind = kind_of(button, down);
        if (twins_.follow(mouse::Source::Raw, kind, 0, time, true).matched) return;  // its message was fed already
        pending_.push_back({kind, button, down, time, wall, x, y});
    }
    // The records that waited kRawWaitMs for a message: made alone, fed now (in order).
    void due(uint64_t wall, std::vector<Press>* out) {
        while (!pending_.empty() && wall - pending_.front().wall >= kRawWaitMs) take_front(out);
    }
    size_t waiting() const { return pending_.size(); }
    void clear() {
        pending_.clear();
        twins_.clear();
    }

private:
    struct Pending {
        uint32_t kind;
        int button;
        bool down;
        uint32_t time;
        uint64_t wall;
        float x, y;
    };
    static uint32_t kind_of(int button, bool down) { return mouse::button_kind(button == 0 ? 0x01u : 0x02u, down); }
    static uint32_t apart(uint32_t a, uint32_t b) {
        const int32_t d = static_cast<int32_t>(a - b);
        return d < 0 ? static_cast<uint32_t>(-static_cast<int64_t>(d)) : static_cast<uint32_t>(d);
    }
    void take_front(std::vector<Press>* out) {
        const Pending p = pending_.front();
        pending_.pop_front();
        twins_.lead(mouse::Source::Raw, p.kind, 0, p.time, false);  // a message that still comes follows it
        if (out) out->push_back({p.button, p.down, p.x, p.y, p.time});
    }
    // Records more than kTolMs of message time before `time`: no message at or after `time` is their twin.
    void flush_older(uint32_t time, std::vector<Press>* out) {
        while (!pending_.empty() && static_cast<int32_t>(time - pending_.front().time) > static_cast<int32_t>(mouse::kTolMs))
            take_front(out);
    }
    std::deque<Pending> pending_;
    mouse::Twins twins_;
};

}  // namespace kui::pointer
