// SPDX-License-Identifier: MIT
// Clickable lines in the game's own chat (GitHub #44 phase 3, slice S3.1; out/chat-design/DESIGN.md 4.2 and 10): where
// the game laid out each Kiln line this UI frame, checked before the overlay may take the mouse over it. Pure and
// header-only (no Windows, no game memory): chat_click.cpp reads the game's memory through a guarded Mem and calls these;
// the host test (tests/chat_click_test.cpp) feeds fakes.
//
// How (all on the game's UI thread):
//  1. A mid hook at chatui/LineTextReturn (right after LineRender built a line's text object; rbx the line, rbp
//     LineRender's frame) records the line: its text object's node (rbp + lr.textobj_node), its tag2 when it is a Kiln
//     line (tag1 0, tag2 with the Kiln bit), and which chat drew it: LineRender's return address is at rbp - lr.entry
//     (its prologue: mov rax, rsp; ...; lea rbp, [rax + lr.entry]), chatui/HudLineReturn or chatui/SocialLineReturn.
//     Any other caller: the frame is not as the build says (clicks go off).
//  2. After the UI frame, each recorded node's laid-out rectangle (ui/UiNodeRect, UI units) becomes overlay pixels with
//     the UI system's viewport and pixels per unit, as the chat field's own rectangle does (chat_input_probe.cpp).
//  3. The checks, per chat (HUD, Social), over every line it drew this frame, oldest first (the game's draw order),
//     each frame anew (nothing here turns a chat's clicks off for longer than the frame):
//     - whether the rectangles describe this chat's lines at all: every rectangle a number with no negative size,
//       no wider than the viewport, stacked top to bottom without overlap, one text line (the shortest laid-out line)
//       plausible next to the chat field's height, and, when the field is known, every line starting inside its horizontal
//       span. A frame that breaks one takes no clicks in that chat (chat_click.cpp logs it, a few times per game); the next
//       frame is checked again.
//     - where each line can be seen: the game draws lines that are not in its log's visible area (HudChatWindow draws a
//       line whose container's previous rectangle meets the visible area, and every line with no layout yet whatever its
//       place: 0xcf58bc-0xcf5919 on 27063612), so a burst of new lines (a /help page) or a scrolled log puts drawn lines
//       above the log, off the screen, or below the chat field. Such a line is normal: it is clipped to the screen and to
//       the space above and horizontally bounded by the chat field, and a line with nothing left is not clickable.
//     A line that has no layout yet (zero size) or whose rectangle cannot be read is left out. A line taller than
//     kMaxTextLines text lines or the viewport is left out of the clickable set (a very long wrapped line).
//  4. Published: the visible part of each clickable Kiln line of the chats that take the mouse now (the HUD chat while its
//     field has typing focus; the Social tab's chat while it draws lines), at most KILN_UI_CHAT_RECTS_MAX.
//     Out of the log's visible area but on the screen, a line drawn in the frame a burst arrives is clickable for that
//     frame; the game culls it from the next one. A line half scrolled out of the log keeps its hidden half clickable
//     (the log's own clip rectangle is not read).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "chat_rich_hooks.h"  // Mem
#include "chat_rich_wire.h"   // kIdBit

namespace kui::chat_click {

using chat_rich::Mem;

enum Surface : uint8_t { kNoSurface = 0, kHud = 1, kSocial = 2 };

// Kiln's own limits, not game values.
inline constexpr size_t kMaxSeen = 96;          // lines recorded per UI frame (HUD 16 + Social 64 + margin)
inline constexpr size_t kMaxPublished = 32;     // KILN_UI_CHAT_RECTS_MAX
inline constexpr float kMaxTextLines = 12.0f;   // a clickable line is at most this many text lines tall (a /help
                                                // line: name and a 200-character description, at any UI scale)
inline constexpr float kEdgePx = 4.0f;          // slack at the screen's and the field's edges
inline constexpr float kMinFieldRatio = 0.2f;   // one text line against the chat field's height: plausible range
inline constexpr float kMaxFieldRatio = 2.0f;
inline constexpr int64_t kFieldLimit = 4096;    // an offset inside the line
inline constexpr int64_t kFrameLimit = 65536;   // a slot of LineRender's frame

struct Layout {
    uint32_t tag1 = 0, tag2 = 0;   // in the line (chatui/line.tag1, line.tag2)
    int32_t node = 0;              // rbp + node: the main text object's node pointer (chatui/lr.textobj_node)
    int32_t entry = 0;             // rbp - entry: LineRender's return address (chatui/lr.entry, negative)
};

// chat.ui.click's layout from its captures; false: one is out of any sane range (clicks stay off).
inline bool layout_click(int64_t tag1, int64_t tag2, int64_t textobj_node, int64_t entry, Layout* l) {
    if (tag1 <= 0 || tag1 + 4 > kFieldLimit || tag2 <= 0 || tag2 + 4 > kFieldLimit || tag1 == tag2) return false;
    if (textobj_node <= 0 || textobj_node + 8 > kFrameLimit) return false;
    if (entry >= 0 || entry <= -kFrameLimit) return false;
    l->tag1 = static_cast<uint32_t>(tag1);
    l->tag2 = static_cast<uint32_t>(tag2);
    l->node = static_cast<int32_t>(textobj_node);
    l->entry = static_cast<int32_t>(entry);
    return true;
}

// One line LineRender built this frame.
struct Seen {
    uintptr_t node = 0;
    uint32_t id = 0;       // tag2 when `kiln`
    uint8_t surface = kNoSurface;
    bool kiln = false;
};

enum class Observe { recorded, frame, fault };

// At LineTextReturn: the line `line` (rbx) of LineRender's frame `rbp`. `frame`: its caller is neither chat (the frame is
// not as the build says); `fault`: the line or the frame could not be read.
inline Observe observe(const Mem& m, const Layout& l, uintptr_t rbp, uintptr_t line, uintptr_t hud_ret, uintptr_t social_ret,
                       Seen* out) {
    uintptr_t ret = 0, node = 0;
    uint32_t t1 = 0, t2 = 0;
    const uintptr_t slot = rbp - static_cast<uintptr_t>(static_cast<intptr_t>(l.entry));
    if (!m.read(slot, &ret, sizeof ret)) return Observe::fault;
    const uint8_t surface = ret == hud_ret ? kHud : ret == social_ret ? kSocial : kNoSurface;
    if (surface == kNoSurface) return Observe::frame;
    if (!m.read(rbp + static_cast<uintptr_t>(static_cast<intptr_t>(l.node)), &node, sizeof node) ||
        !m.read(line + l.tag1, &t1, sizeof t1) || !m.read(line + l.tag2, &t2, sizeof t2))
        return Observe::fault;
    out->node = node;
    out->surface = surface;
    out->kiln = t1 == 0 && (t2 & chat_rich::kIdBit) != 0;
    out->id = out->kiln ? t2 : 0;
    return Observe::recorded;
}

// The lines of one UI frame, in the order the game drew them (UI thread only).
struct Collector {
    Seen lines[kMaxSeen];
    size_t count = 0;
    bool overflow = false;
    void add(const Seen& s) {
        if (count < kMaxSeen) lines[count++] = s;
        else overflow = true;
    }
    void clear() { count = 0, overflow = false; }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};
inline bool finite(const Rect& r) { return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.w) && std::isfinite(r.h); }

// The UI system's metrics this frame: its viewport in pixels and pixels per UI unit.
struct Metrics {
    float vx = 0, vy = 0, vw = 0, vh = 0, ppu = 0;
};
inline bool usable(const Metrics& m) {
    return std::isfinite(m.vx) && std::isfinite(m.vy) && std::isfinite(m.vw) && std::isfinite(m.vh) && std::isfinite(m.ppu) &&
           m.vw > 0 && m.vh > 0 && m.ppu > 0 && m.ppu < 128;
}

// A node's rectangle (UI units: x, y, width, height, as UiNodeRect returns it) in overlay pixels, as the chat field's.
inline Rect to_pixels(const float raw[4], const Metrics& m) {
    return Rect{m.vx + raw[0] * m.ppu, m.vy + raw[1] * m.ppu, raw[2] * m.ppu, raw[3] * m.ppu};
}

// The chat field of a surface, when it has typing focus this frame (chat_input_probe.cpp's snapshot, pixels).
struct Field {
    bool known = false;
    Rect r;
};

struct Line {
    Rect r;
    uint32_t id = 0;
    bool kiln = false;
    bool laid_out = false;   // a non-empty rectangle
    bool clickable = false;  // set by check(): laid out, partly in sight and not taller than kMaxTextLines text lines
    Rect shown;              // set by check(): r clipped to the screen and the field's bounds (the clickable area)
};

struct Verdict {
    bool ok = true;
    const char* why = nullptr;  // a violation: what was wrong (for kiln.log; no text, no address)
};

// The part of `r` inside [x0, x1) x [y0, y1); zero size when nothing is.
inline Rect clip(const Rect& r, float x0, float y0, float x1, float y1) {
    const float l = std::fmax(r.x, x0), t = std::fmax(r.y, y0), rr = std::fmin(r.x + r.w, x1), b = std::fmin(r.y + r.h, y1);
    return rr > l && b > t ? Rect{l, t, rr - l, b - t} : Rect{};
}

// The checks over one surface's lines, oldest first, for this frame (header comment, 3). Marks the clickable lines and
// their visible parts. Not ok: this frame's rectangles do not describe the chat's lines; nothing of it is clickable.
inline Verdict check(Line* lines, size_t n, const Metrics& m, const Field& field) {
    auto fail = [](const char* why) { return Verdict{false, why}; };
    float ref = 0;  // one text line: the shortest laid-out line
    for (size_t i = 0; i < n; ++i) {
        Line& l = lines[i];
        l.clickable = false;
        l.shown = Rect{};
        if (!finite(l.r)) return fail("a line's rectangle is not a number");
        if (l.r.w < 0 || l.r.h < 0) return fail("a line's rectangle has a negative size");
        l.laid_out = l.r.w > 0 && l.r.h > 0;
        if (!l.laid_out) continue;
        // Position can be off-screen during scrolling or a burst; width cannot exceed the viewport. Keep this
        // independent layout check before clipping, even for Social without a focused field.
        if (l.r.w > m.vw + kEdgePx) return fail("a line is wider than the viewport");
        if (ref == 0 || l.r.h < ref) ref = l.r.h;
    }
    if (ref == 0) return Verdict{};  // nothing laid out yet
    if (field.known) {
        if (!finite(field.r) || field.r.h <= 0 || field.r.w <= 0) return fail("the chat field's rectangle is not usable");
        if (ref < kMinFieldRatio * field.r.h || ref > kMaxFieldRatio * field.r.h)
            return fail("a text line's height does not match the chat field's");
    }
    const float slack = std::fmax(2.0f, 0.25f * ref);
    // What the player can see: the screen, above the field and within its horizontal span when it is known.
    // Allow the same small left-edge rounding/indent as the alignment check below, not a click target outside the chat.
    const float left = field.known ? std::fmax(m.vx, field.r.x - std::fmax(kEdgePx, 0.5f * ref)) : m.vx;
    const float right = field.known ? std::fmin(m.vx + m.vw, field.r.x + field.r.w) : m.vx + m.vw;
    const float bottom = field.known ? std::fmin(m.vy + m.vh, field.r.y) : m.vy + m.vh;
    const Line* prev = nullptr;
    for (size_t i = 0; i < n; ++i) {
        Line& l = lines[i];
        if (!l.laid_out) continue;
        if (prev && l.r.y < prev->r.y + prev->r.h - slack) return fail("the lines are not stacked in their order");
        if (field.known && (l.r.x < field.r.x - std::fmax(kEdgePx, 0.5f * ref) || l.r.x > field.r.x + field.r.w))
            return fail("a line starts outside the chat field's span");
        l.shown = clip(l.r, left, m.vy, right, bottom);
        // In an unfocused Social chat ref can itself be an uninitialized/wrong node's height. A clipped, taller-than-
        // viewport line is never a target, even if all recorded heights share that value.
        l.clickable = l.shown.w > 0 && l.shown.h > 0 && l.r.h <= std::fmin(kMaxTextLines * ref + slack, m.vh + kEdgePx);
        prev = &l;
    }
    return Verdict{};
}

// The point (overlay pixels) is over the rectangle.
inline bool contains(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// What the overlay gets: a clickable Kiln line of a chat that takes the mouse now.
struct Published {
    Rect r;
    uint32_t id = 0;
    uint8_t surface = kNoSurface;
};

struct FrameResult {
    Published lines[kMaxPublished];
    size_t count = 0;
    uint32_t surfaces = 0;          // bit (1 << (surface - 1)): the chats that take the mouse now (shown with the mouse
                                    // free and drawing lines; also in a refused frame, which only publishes no lines)
    Verdict hud, social;            // this frame's refusals (ok when a chat drew nothing, was off or does not take the mouse)
};

// After the UI frame: the recorded lines (`c`), each node's rectangle through `rect(node, float raw[4])` (false: not
// readable: the line is left out, as one without layout), the metrics, each chat's focused field, and which chats have
// clicks (`hud_on`, `social_on`). A chat takes the mouse when it is on and shown with the mouse free (the HUD chat while
// its field has typing focus, the Social tab's while it draws lines); its lines are published when they pass this frame's
// checks. The HUD chat without a focused field (closed, its young lines fading) is not checked at all: it takes no mouse.
template <class RectFn>
FrameResult frame_end(const Collector& c, RectFn&& rect, const Metrics& m, const Field& hud_field, const Field& social_field,
                      bool hud_on, bool social_on) {
    FrameResult out;
    if (!usable(m)) return out;
    for (const uint8_t surface : {kHud, kSocial}) {
        if (!(surface == kHud ? hud_on && hud_field.known : social_on)) continue;
        Line lines[kMaxSeen];
        size_t n = 0;
        for (size_t i = 0; i < c.count; ++i) {
            const Seen& s = c.lines[i];
            if (s.surface != surface) continue;
            float raw[4] = {0, 0, 0, 0};
            Line& l = lines[n++];
            l.r = s.node && rect(s.node, raw) ? to_pixels(raw, m) : Rect{};
            l.id = s.id;
            l.kiln = s.kiln;
        }
        if (n == 0) continue;
        const Verdict v = check(lines, n, m, surface == kHud ? hud_field : social_field);
        (surface == kHud ? out.hud : out.social) = v;
        out.surfaces |= 1u << (surface - 1);  // open: an action popup stays open through a refused frame
        if (!v.ok) continue;
        for (size_t i = 0; i < n && out.count < kMaxPublished; ++i)
            if (lines[i].kiln && lines[i].clickable) out.lines[out.count++] = Published{lines[i].shown, lines[i].id, surface};
    }
    return out;
}

// How chat_click.cpp logs refused frames: when a chat's reason changes, at most kRefusalLogs times per chat and game.
inline constexpr uint32_t kRefusalLogs = 4;
struct RefusalLog {
    const char* last[2] = {nullptr, nullptr};
    uint32_t count[2] = {0, 0};
    // true: log this refusal; *final: it is the last one logged for that chat this game
    bool take(uint8_t surface, const char* why, bool* final) {
        const size_t i = surface == kHud ? 0 : 1;
        if (last[i] == why || count[i] >= kRefusalLogs) return false;
        last[i] = why;
        *final = ++count[i] == kRefusalLogs;
        return true;
    }
};

}  // namespace kui::chat_click
