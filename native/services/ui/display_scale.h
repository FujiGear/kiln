// SPDX-License-Identifier: MIT
// kiln.ui: the display's scale (KilnUiFrame.dpi_scale, the base of every look's scale before Kiln's Size) and how a live
// Windows display-scale change reaches it. Plain logic, no windows.h: host test tests/display_scale_test.cpp.
//
// The scale is Windows' DPI for the game window over 96, at least the picture's height over 1440 (Wine often reports
// 96 dpi on a large screen), within 1..3. vk.cpp works it out when the game makes its swapchain, and again at the start
// of the next overlay frame after the window procedure (input.cpp) saw the display change under the window:
//  - WM_DPICHANGED: Windows' scale for the window changed (the player changed it, or the window moved to a monitor at
//    another scale); the new DPI is the message's wParam;
//  - WM_DISPLAYCHANGE: the desktop's resolution or monitors changed;
//  - WM_WINDOWPOSCHANGED onto another monitor.
// The last two ask the window's DPI again (GetDpiForWindow) at the frame start. The new scale then rebuilds Kiln's looks on
// the render thread before that frame (ui.cpp build_frame: apply_style when the scale differs); fonts follow the looks'
// scale (Dear ImGui bakes a size on first use and drops sizes unused for two frames when its atlas needs the room), so a
// change leaves no font atlas or texture behind. Since 0.2.0-dev.32.17; before, a change took effect at the game's next
// swapchain or the next start.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace kui::dpi {

// The display's scale for a window at `dpi` (0: unknown, 96) with a picture `height` pixels tall.
inline float scale_of(uint32_t dpi, float height) {
    float scale = dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
    if (std::isfinite(height) && height > 0) scale = std::max(scale, height / 1440.0f);
    return std::clamp(scale, 1.0f, 3.0f);
}

// The window messages the scale follows (winuser.h's numbers: this header has no windows.h).
inline constexpr uint32_t kDisplayChange = 0x007E;    // kiln-game-value: not a game value: Windows' WM_DISPLAYCHANGE (winuser.h)
inline constexpr uint32_t kPosChanged = 0x0047;       // kiln-game-value: not a game value: Windows' WM_WINDOWPOSCHANGED (winuser.h)
inline constexpr uint32_t kDpiChanged = 0x02E0;       // kiln-game-value: not a game value: Windows' WM_DPICHANGED (winuser.h)

// What the window thread saw, for the render thread's next frame start. The last message wins.
class Watch {
public:
    static constexpr uint32_t kAsk = 0xFFFFFFFFu;  // read the window's DPI again

    // WM_DPICHANGED: the new DPI (the low word of wParam; 0: ask the window).
    void dpi_changed(uint32_t dpi) { pending_.store(dpi && dpi < 0xFFFFu ? dpi : kAsk, std::memory_order_release); }
    // WM_DISPLAYCHANGE, or the window on another monitor: ask the window's DPI at the frame start.
    void display_changed() { pending_.store(kAsk, std::memory_order_release); }
    // The window's monitor after a WM_WINDOWPOSCHANGED (null: unknown). The first observation asks too: no monitor was
    // recorded at swapchain creation, so this may already be a move to another one. Window thread only.
    void monitor_is(const void* monitor) {
        if (!monitor) return;
        if (monitor != monitor_) display_changed();
        monitor_ = monitor;
    }
    bool pending() const { return pending_.load(std::memory_order_acquire) != 0; }

    // At a frame start (render thread): when a change was seen, the scale now for a picture `height` pixels tall (`ask()`
    // gives the window's DPI when the message did not, 0 when unknown) in *out, and true; false (*out untouched) otherwise.
    template <class Ask>
    bool take(float height, Ask&& ask, float* out) {
        const uint32_t p = pending_.exchange(0, std::memory_order_acq_rel);
        if (!p) return false;
        *out = scale_of(p == kAsk ? static_cast<uint32_t>(ask()) : p, height);
        return true;
    }

private:
    std::atomic<uint32_t> pending_{0};
    const void* monitor_ = nullptr;
};

// The window procedure's part (input.cpp): a message the scale follows, noted. `monitor` is asked only for
// WM_WINDOWPOSCHANGED (the window's monitor now; MonitorFromWindow in the game).
template <class Monitor>
void on_message(Watch& w, uint32_t msg, uint64_t wparam, Monitor&& monitor) {
    if (msg == kDpiChanged) w.dpi_changed(static_cast<uint32_t>(wparam & 0xFFFFu));
    else if (msg == kDisplayChange) w.display_changed();
    else if (msg == kPosChanged) w.monitor_is(monitor());
}

}  // namespace kui::dpi
