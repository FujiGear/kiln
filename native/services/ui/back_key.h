// SPDX-License-Identifier: MIT
// kiln.ui: who takes Back (Escape, and a controller's B, which input.cpp sends as Escape) while the Kiln menu shows
// (0.2.0-dev.32.2, the Kiln shell's Back stack: a modal, then the page, then the section's route, then close; since
// 0.2.0-dev.32.14 never a step that only moves the focus, GitHub kiln#182). Plain logic: ui.cpp's dispatch_key asks
// route(); kiln.ui's claim_back renews the lease; tests/back_key_test.cpp checks both on the host.
//  - Without a claim kiln.ui takes Back as before: on the Kiln page in the game's main menu it leaves the page (unless a
//    game popup is up), else it closes the overlay menu. A text field gets Escape first (Dear ImGui leaves the field).
//  - A host that draws the menu (Kiln.Ui's shell) claims Back in each of its frames (claim_back). While the claim holds and
//    the menu shows, kiln.ui leaves Escape and B alone: they go on to the key subscribers and to Dear ImGui's key state,
//    and the host leaves the page (menu_page_leave) or closes the menu (set_menu 0) itself.
//  - The claim is a lease: it lapses kLeaseMs after the last renewal, so a host that stops drawing (unloaded, faulted,
//    the menu gone by another way) never leaves Escape dead for longer than that.
#pragma once
#include <atomic>
#include <cstdint>

namespace kui::back {

constexpr uint64_t kLeaseMs = 500;

/** The host's claim on Back. Any thread (renewed on the render thread, read on the window thread). */
class Lease {
public:
    void claim(uint64_t now_ms) { at_.store(now_ms ? now_ms : 1, std::memory_order_release); }
    void clear() { at_.store(0, std::memory_order_release); }
    /** now_ms is the reader's clock, read before the lease: a claim the render thread stamped in between can be a tick
     *  (GetTickCount64: about 16 ms) after it, and is held. Either way, never further apart than kLeaseMs. */
    bool held(uint64_t now_ms) const {
        const uint64_t at = at_.load(std::memory_order_acquire);
        if (at == 0) return false;
        return now_ms >= at ? now_ms - at <= kLeaseMs : at - now_ms <= kLeaseMs;
    }

private:
    std::atomic<uint64_t> at_{0};
};

/** Who takes a key. none: not Back, or no Kiln menu shows (the wheel and the key subscribers have it); field: a text field
 *  has the keyboard (Dear ImGui leaves it); host: the claiming host (kiln.ui passes it on); kiln: kiln.ui leaves the
 *  page or closes the menu. */
enum class Taker { none, field, host, kiln };

/** escape_down: Escape went down (a controller's B arrives so too). menu_shows: the Kiln page is opening or shown in the
 *  game's main menu, or the overlay menu is open. */
constexpr Taker route(bool escape_down, bool text_input, bool claimed, bool menu_shows) {
    if (!escape_down) return Taker::none;
    if (text_input) return Taker::field;
    if (!menu_shows) return Taker::none;
    return claimed ? Taker::host : Taker::kiln;
}

}  // namespace kui::back
