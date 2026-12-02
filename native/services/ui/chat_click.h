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
//  3. The invariants, per chat (HUD, Social), over every line it drew this frame, oldest first (the game's draw order):
//     every rectangle finite and on the screen; stacked top to bottom without overlap; the first line's height (one text
//     line) plausible next to the chat field's; when the chat field is known: every line above it and starting inside its
//     horizontal span. A line that has no layout yet (its first frame: zero size) is left out, not a violation. A line
//     taller than kMaxTextLines text lines is left out of the clickable set (a very long wrapped line), not a violation.
//     Any violation turns that chat's clicks off for the rest of the game, with one kiln.log line (DESIGN 4.2: the
//     node rectangles are not usable on this build).
//  4. Published: the Kiln lines of the chats that take the mouse now (the HUD chat while its field has typing focus; the
//     Social tab's chat while it draws lines), at most KILN_UI_CHAT_RECTS_MAX. The game culls lines outside its log's
//     visible area before LineRender (HudChatWindow reads each line's previous rectangle first), so a scrolled log
//     records only the lines it shows.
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
inline constexpr float kMaxTextLines = 6.0f;    // a clickable line is at most this many text lines tall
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
    bool clickable = false;  // set by check(): laid out and not taller than kMaxTextLines text lines
};

struct Verdict {
    bool ok = true;
    const char* why = nullptr;  // a violation: what was wrong (for kiln.log; no text, no address)
};

// The invariants over one surface's lines, oldest first (header comment, 3). Marks the clickable lines.
inline Verdict check(Line* lines, size_t n, const Metrics& m, const Field& field) {
    auto fail = [](const char* why) { return Verdict{false, why}; };
    float ref = 0;  // one text line: the shortest laid-out line
    for (size_t i = 0; i < n; ++i) {
        Line& l = lines[i];
        l.clickable = false;
        if (!finite(l.r)) return fail("a line's rectangle is not a number");
        if (l.r.w < 0 || l.r.h < 0) return fail("a line's rectangle has a negative size");
        l.laid_out = l.r.w > 0 && l.r.h > 0;
        if (!l.laid_out) continue;
        if (l.r.x < m.vx - kEdgePx || l.r.y < m.vy - kEdgePx || l.r.x + l.r.w > m.vx + m.vw + kEdgePx ||
            l.r.y + l.r.h > m.vy + m.vh + kEdgePx)
            return fail("a line lies off the screen");
        if (ref == 0 || l.r.h < ref) ref = l.r.h;
    }
    if (ref == 0) return Verdict{};  // nothing laid out yet
    if (field.known) {
        if (!finite(field.r) || field.r.h <= 0 || field.r.w <= 0) return fail("the chat field's rectangle is not usable");
        if (ref < kMinFieldRatio * field.r.h || ref > kMaxFieldRatio * field.r.h)
            return fail("a text line's height does not match the chat field's");
    }
    const float slack = std::fmax(2.0f, 0.25f * ref);
    const Line* prev = nullptr;
    for (size_t i = 0; i < n; ++i) {
        Line& l = lines[i];
        if (!l.laid_out) continue;
        if (prev && l.r.y < prev->r.y + prev->r.h - slack) return fail("the lines are not stacked in their order");
        if (field.known) {
            if (l.r.y + l.r.h > field.r.y + slack) return fail("a line lies below the top of the chat field");
            if (l.r.x < field.r.x - std::fmax(kEdgePx, 0.5f * ref) || l.r.x > field.r.x + field.r.w)
                return fail("a line starts outside the chat field's span");
        }
        l.clickable = l.r.h <= kMaxTextLines * ref + slack;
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
    uint32_t surfaces = 0;          // bit (1 << (surface - 1)): the chats that take the mouse now
    Verdict hud, social;            // this frame's violations (ok when a chat drew nothing or was off)
};

// After the UI frame: the recorded lines (`c`), each node's rectangle through `rect(node, float raw[4])` (false: not
// readable), the metrics, each chat's focused field, and which chats still have clicks (`hud_on`, `social_on`: off after
// an earlier violation). A chat takes the mouse when it is on, passes the invariants, and is shown with the mouse free:
// the HUD chat while its field has typing focus, the Social tab's while it draws lines.
template <class RectFn>
FrameResult frame_end(const Collector& c, RectFn&& rect, const Metrics& m, const Field& hud_field, const Field& social_field,
                      bool hud_on, bool social_on) {
    FrameResult out;
    if (!usable(m)) return out;
    for (const uint8_t surface : {kHud, kSocial}) {
        if (!(surface == kHud ? hud_on : social_on)) continue;
        Line lines[kMaxSeen];
        size_t n = 0;
        Verdict v;
        for (size_t i = 0; i < c.count && v.ok; ++i) {
            const Seen& s = c.lines[i];
            if (s.surface != surface) continue;
            float raw[4] = {0, 0, 0, 0};
            if (!s.node || !rect(s.node, raw)) {
                v = Verdict{false, "a line's rectangle could not be read"};
                break;
            }
            Line& l = lines[n++];
            l.r = to_pixels(raw, m);
            l.id = s.id;
            l.kiln = s.kiln;
        }
        if (n == 0 && v.ok) continue;
        const Field& field = surface == kHud ? hud_field : social_field;
        if (v.ok) v = check(lines, n, m, field);
        (surface == kHud ? out.hud : out.social) = v;
        const bool active = v.ok && (surface == kHud ? hud_field.known : true);
        if (!active) continue;
        out.surfaces |= 1u << (surface - 1);
        for (size_t i = 0; i < n && out.count < kMaxPublished; ++i)
            if (lines[i].kiln && lines[i].clickable) out.lines[out.count++] = Published{lines[i].r, lines[i].id, surface};
    }
    return out;
}

}  // namespace kui::chat_click
