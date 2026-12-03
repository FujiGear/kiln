// SPDX-License-Identifier: MIT
// Clickable lines in the game's chat (chat_click.h, GitHub #44 phase 3 S3.1): the layout's sanity bounds, what the
// LineTextReturn hook records from a fake LineRender frame laid out as clients 26430625-27063612 lay it out (sigdb
// values: lr.entry -0x378, lr.textobj_node 0x1c8, line.tag1 0x160, line.tag2 0x164), the rectangle math (pixels,
// wrapped lines, scrolled and culled logs, lines without layout yet), the per-frame checks that refuse a frame's
// rectangles (never for longer than that frame), the clipping of lines the game draws out of sight (a /help burst, a
// scrolled log: off the screen, below the chat field), and which lines are published: only the visible parts of the Kiln
// lines of a chat that frees the mouse now (the HUD chat with its field focused, the Social tab), so the overlay never
// takes the mouse anywhere else.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

#include "../chat_click.h"

using namespace kui::chat_click;

static int g_checks = 0;
#define CHECK(x)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(x)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x);   \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

struct FakeMem final : Mem {
    struct Range { uintptr_t lo, hi; };
    std::vector<Range> ranges;
    void add(const void* p, size_t n) { ranges.push_back({reinterpret_cast<uintptr_t>(p), reinterpret_cast<uintptr_t>(p) + n}); }
    bool ok(uintptr_t at, size_t n) const {
        for (const auto& r : ranges)
            if (at >= r.lo && at + n <= r.hi) return true;
        return false;
    }
    bool read(uintptr_t at, void* out, size_t n) const override {
        if (!ok(at, n)) return false;
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    }
    bool write(uintptr_t, const void*, size_t) const override { return false; }  // the click hook never writes
};

// LineRender's frame: rbp + 0x378 is the return address's slot (lr.entry -0x378), rbp + 0x1c8 the text object's node.
struct Frame {
    alignas(16) uint8_t bytes[0x800]{};
    uintptr_t rbp() const { return reinterpret_cast<uintptr_t>(bytes) + 0x100; }
    void ret(uintptr_t a) { std::memcpy(bytes + 0x100 + 0x378, &a, 8); }
    void node(uintptr_t n) { std::memcpy(bytes + 0x100 + 0x1c8, &n, 8); }
};
struct GameLine {
    alignas(16) uint8_t bytes[0x188]{};
    uintptr_t addr() const { return reinterpret_cast<uintptr_t>(bytes); }
    void tags(uint32_t t1, uint32_t t2) {
        std::memcpy(bytes + 0x160, &t1, 4);
        std::memcpy(bytes + 0x164, &t2, 4);
    }
};

constexpr uintptr_t kHudRet = 0x140cf5a67, kSocialRet = 0x140cd9843;

static Layout sample_layout() {
    Layout l;
    CHECK(layout_click(0x160, 0x164, 0x1c8, -0x378, &l));
    return l;
}

static void test_layout() {
    Layout l;
    CHECK(layout_click(0x160, 0x164, 0x1c8, -0x378, &l));
    CHECK(l.tag1 == 0x160 && l.tag2 == 0x164 && l.node == 0x1c8 && l.entry == -0x378);
    CHECK(!layout_click(0x160, 0x160, 0x1c8, -0x378, &l));   // the same field twice
    CHECK(!layout_click(0, 0x164, 0x1c8, -0x378, &l));
    CHECK(!layout_click(0x160, 5000, 0x1c8, -0x378, &l));    // past any line
    CHECK(!layout_click(0x160, 0x164, 0, -0x378, &l));
    CHECK(!layout_click(0x160, 0x164, 0x1c8, 0x378, &l));    // the frame pointer sits below the return address
    CHECK(!layout_click(0x160, 0x164, 0x1c8, 0, &l));
    CHECK(!layout_click(0x160, 0x164, 0x1c8, -70000, &l));
}

static void test_observe() {
    const Layout l = sample_layout();
    Frame f;
    GameLine line;
    FakeMem m;
    m.add(f.bytes, sizeof f.bytes);
    m.add(line.bytes, sizeof line.bytes);
    f.node(0x7000);
    Seen s;
    // a Kiln line in the HUD chat
    f.ret(kHudRet);
    line.tags(0, 0x80000007u);
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::recorded);
    CHECK(s.surface == kHud && s.kiln && s.id == 0x80000007u && s.node == 0x7000);
    // the same in the Social tab
    f.ret(kSocialRet);
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::recorded && s.surface == kSocial);
    // a player's line, a notice with a loca tag, a vanilla server line: recorded, not Kiln lines
    line.tags(0, 0);
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::recorded && !s.kiln && s.id == 0);
    line.tags(0x2fec0cdf, 0x80000001u);  // tag1 set: the game draws a loca text, not Kiln's
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::recorded && !s.kiln);
    line.tags(0, 0x00000123u);           // no Kiln bit
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::recorded && !s.kiln);
    // a caller that is neither chat: the frame is not as the build says
    f.ret(0x140000000);
    CHECK(observe(m, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::frame);
    // an unreadable line
    f.ret(kHudRet);
    CHECK(observe(m, l, f.rbp(), 0x10, kHudRet, kSocialRet, &s) == Observe::fault);
    FakeMem none;
    CHECK(observe(none, l, f.rbp(), line.addr(), kHudRet, kSocialRet, &s) == Observe::fault);
}

static void test_collector_and_pixels() {
    Collector c;
    for (size_t i = 0; i < kMaxSeen + 5; ++i) c.add(Seen{0x1000 + i, 0, kHud, false});
    CHECK(c.count == kMaxSeen && c.overflow);
    c.clear();
    CHECK(c.count == 0 && !c.overflow);
    const Metrics m{10, 20, 1920, 1080, 2};
    const float raw[4] = {5, 6, 100, 12};
    const Rect r = to_pixels(raw, m);
    CHECK(r.x == 20 && r.y == 32 && r.w == 200 && r.h == 24);
    CHECK(usable(m));
    CHECK(!usable(Metrics{0, 0, 1920, 1080, 0}));
    CHECK(!usable(Metrics{0, 0, 1920, 1080, NAN}));
    CHECK(!usable(Metrics{0, 0, 0, 1080, 1}));
    CHECK(contains(r, 20, 32) && contains(r, 219.9f, 55.9f) && !contains(r, 220, 40) && !contains(r, 19.9f, 40));
}

// A HUD chat at the bottom left: lines 24 px tall from y = 600 down, the field (36 px) at y = 1000.
const Metrics kScreen{0, 0, 1920, 1080, 1};
static Line L(float y, float h, uint32_t id = 0, float x = 40, float w = 500) {
    Line l;
    l.r = Rect{x, y, w, h};
    l.id = id;
    l.kiln = id != 0;
    return l;
}
static Field field_at(float y) { return Field{true, Rect{40, y, 600, 36}}; }

static void test_check() {
    {   // stacked, oldest first, above the field: all fine
        Line ls[] = {L(900, 24), L(924, 24, 0x80000001u), L(948, 48, 0x80000002u), L(996 - 0.5f, 0)};
        const Verdict v = check(ls, 4, kScreen, field_at(1000));
        CHECK(v.ok);
        CHECK(!ls[0].clickable || !ls[0].kiln);
        CHECK(ls[1].clickable && ls[2].clickable);   // a wrapped line (two text lines) is clickable
        CHECK(!ls[3].laid_out && !ls[3].clickable);  // its first frame: no layout yet, left out
    }
    {   // a very long wrapped line: more than kMaxTextLines text lines, left out (not a violation)
        Line ls[] = {L(500, 24), L(524, 24 * 13, 0x80000001u)};
        CHECK(check(ls, 2, kScreen, field_at(1000)).ok);
        CHECK(!ls[1].clickable && ls[1].laid_out);
    }
    {   // a /help line (a name and a 200-character description) wrapped to 8 text lines at a large UI scale: clickable
        Line ls[] = {L(700, 24), L(724, 24 * 8, 0x80000001u)};
        CHECK(check(ls, 2, kScreen, field_at(1000)).ok);
        CHECK(ls[1].clickable && ls[1].shown.h == 24 * 8);
    }
    {   // without a field (the Social tab with its field unfocused): the lines' own order and the screen only
        Line ls[] = {L(100, 24, 0x80000001u), L(124, 24)};
        CHECK(check(ls, 2, kScreen, Field{}).ok && ls[0].clickable);
    }
    {   // nothing laid out yet
        Line ls[] = {L(100, 0), L(124, 0)};
        CHECK(check(ls, 2, kScreen, field_at(1000)).ok && !ls[0].clickable);
    }
    {   // not a number
        Line ls[] = {L(100, 24), L(NAN, 24)};
        CHECK(!check(ls, 2, kScreen, Field{}).ok);
    }
    {   // negative size
        Line ls[] = {L(100, -3)};
        CHECK(!check(ls, 1, kScreen, Field{}).ok);
    }
    {   // off the screen: normal (the game draws lines out of its log's visible area), clipped to the screen
        Line ls[] = {L(1070, 24, 0x80000001u)};
        CHECK(check(ls, 1, kScreen, Field{}).ok);
        CHECK(ls[0].clickable && ls[0].shown.y == 1070 && ls[0].shown.h == 10);
        Line ls2[] = {L(100, 24, 0x80000001u, -50)};
        CHECK(check(ls2, 1, kScreen, Field{}).ok);
        CHECK(ls2[0].clickable && ls2[0].shown.x == 0 && ls2[0].shown.w == 450);
        Line ls3[] = {L(-300, 24, 0x80000001u), L(1100, 24, 0x80000002u)};  // wholly above and below the screen
        CHECK(check(ls3, 2, kScreen, Field{}).ok);
        CHECK(!ls3[0].clickable && !ls3[1].clickable && ls3[0].laid_out);
    }
    {   // the owner's 32.11 report: a /help page arrives (ten lines, most of them wrapped) in a HUD chat that shows 16 lines;
        // in that frame the game draws the lines it showed before at their new places, pushed up past the top of the
        // screen, and the new ones. 32.11 called this "a line lies off the screen" and turned the HUD chat's clicks off for
        // the game. Now: the frame is fine, the lines out of sight are not clickable, the rest are, as far as they show.
        Line ls[16];
        float y = 1000 - 8;  // the newest line ends just above the field (y 1000)
        const float heights[16] = {72, 48, 96, 72, 96, 96, 72, 96, 72, 96, 72, 96, 72, 96, 72, 24};
        float tops[16];
        for (int i = 15; i >= 0; --i) tops[i] = (y -= heights[i]);
        for (int i = 0; i < 16; ++i) ls[i] = L(tops[i], heights[i], i >= 6 ? 0x80000020u + i : 0);
        CHECK(tops[0] < -200 && tops[2] < 0 && tops[3] + heights[3] > 0 && tops[3] < 0);  // the oldest above the screen
        const Verdict v = check(ls, 16, kScreen, field_at(1000));
        CHECK(v.ok);
        CHECK(!ls[0].clickable && !ls[1].clickable && !ls[2].clickable);  // wholly off the screen
        CHECK(ls[3].clickable && ls[3].shown.y == 0 && ls[3].shown.h == tops[3] + heights[3]);  // its visible part
        for (int i = 4; i < 16; ++i) CHECK(ls[i].clickable && ls[i].shown.y == ls[i].r.y && ls[i].shown.h == ls[i].r.h);
    }
    {   // newest above oldest (or overlapping): not stacked in order
        Line ls[] = {L(924, 24), L(900, 24)};
        CHECK(!check(ls, 2, kScreen, field_at(1000)).ok);
        Line ls2[] = {L(900, 24), L(910, 24)};
        CHECK(!check(ls2, 2, kScreen, field_at(1000)).ok);
        Line ls3[] = {L(900, 24), L(924 - 3, 24)};  // a few pixels of overlap: within the slack (rounding, line spacing)
        CHECK(check(ls3, 2, kScreen, field_at(1000)).ok);
    }
    {   // below the top of the field (a log scrolled up: newer lines drawn under it before the game culls them): clipped
        // at the field's top, nothing of it over the field
        Line ls[] = {L(990, 24, 0x80000001u)};
        CHECK(check(ls, 1, kScreen, field_at(1000)).ok);
        CHECK(ls[0].clickable && ls[0].shown.y == 990 && ls[0].shown.h == 10);
        Line ls2[] = {L(900, 24, 0x80000001u), L(1004, 24, 0x80000002u)};
        CHECK(check(ls2, 2, kScreen, field_at(1000)).ok);
        CHECK(ls2[0].clickable && !ls2[1].clickable);
    }
    {   // outside the field's horizontal span
        Line ls[] = {L(900, 24, 0, 700)};
        CHECK(!check(ls, 1, kScreen, field_at(1000)).ok);
        Line ls2[] = {L(900, 24, 0, 0)};
        CHECK(!check(ls2, 1, kScreen, field_at(1000)).ok);
        Line ls3[] = {L(900, 24, 0, 30)};  // slightly left of the field: within the slack
        CHECK(check(ls3, 1, kScreen, field_at(1000)).ok);
    }
    {   // a text line much taller or much shorter than the field: not this chat's lines (another space, another node)
        Line ls[] = {L(100, 200)};
        CHECK(!check(ls, 1, kScreen, field_at(1000)).ok);
        Line ls2[] = {L(900, 3)};
        CHECK(!check(ls2, 1, kScreen, field_at(1000)).ok);
    }
    {   // an unusable field
        Line ls[] = {L(900, 24)};
        CHECK(!check(ls, 1, kScreen, Field{true, Rect{40, 1000, 0, 36}}).ok);
    }
    {   // a wrong node/layout can be finite, stacked, field-height and aligned, but impossibly wide. Clipping must not
        // turn it into a screen-wide click target on every frame (including Social without a focused field).
        for (int frame = 0; frame < 3; ++frame) {
            Line hud[] = {L(900, 24, 0x80000001u, 40, 50000)};
            CHECK(!check(hud, 1, kScreen, field_at(1000)).ok);
            Line social[] = {L(100, 24, 0x80000001u, 40, 50000)};
            CHECK(!check(social, 1, kScreen, Field{}).ok);
        }
    }
    {   // an uninitialized/wrong Social node height must not become a full-height strip merely because it is the
        // shortest (only) line, and hence passes the relative-height check without a focused field.
        Line ls[] = {L(100, 1.0e30f, 0x80000001u)};
        CHECK(check(ls, 1, kScreen, Field{}).ok);
        CHECK(!ls[0].clickable);
    }
    {   // the field's horizontal span is a cheap bound too: a partially visible line must not take clicks to its right
        Line ls[] = {L(900, 24, 0x80000001u, 40, 700)};
        CHECK(check(ls, 1, kScreen, field_at(1000)).ok);
        CHECK(ls[0].clickable && ls[0].shown.x + ls[0].shown.w == 640);
        CHECK(!contains(ls[0].shown, 650, 910));
    }
}

// Fake nodes: node -> its rectangle in UI units (ppu 2 below: pixels are twice the units).
struct Nodes {
    std::map<uintptr_t, Rect> rects;
    bool operator()(uintptr_t node, float raw[4]) const {
        const auto it = rects.find(node);
        if (it == rects.end()) return false;
        raw[0] = it->second.x, raw[1] = it->second.y, raw[2] = it->second.w, raw[3] = it->second.h;
        return true;
    }
};

static void test_frame_end() {
    const Metrics m{0, 0, 1920, 1080, 2};
    Nodes nodes;
    Collector c;
    // HUD: four lines (units: 12 tall, from y 450), two of them Kiln lines; the field at y 500 units (1000 px)
    for (int i = 0; i < 4; ++i) nodes.rects[0x100 + i] = Rect{20, 450.0f + 12 * i - 48, 250, 12};
    c.add(Seen{0x100, 0, kHud, false});
    c.add(Seen{0x101, 0x80000001u, kHud, true});
    c.add(Seen{0x102, 0, kHud, false});
    c.add(Seen{0x103, 0x80000002u, kHud, true});
    const Field hud_field{true, Rect{40, 1000, 600, 36}};
    {   // chat open (field focused): the two Kiln lines, in pixels
        const FrameResult r = frame_end(c, nodes, m, hud_field, Field{}, true, true);
        CHECK(r.hud.ok && r.social.ok);
        CHECK(r.surfaces == 1u && r.count == 2);
        CHECK(r.lines[0].id == 0x80000001u && r.lines[0].surface == kHud);
        CHECK(r.lines[0].r.x == 40 && r.lines[0].r.y == (450 - 36) * 2 && r.lines[0].r.w == 500 && r.lines[0].r.h == 24);
        CHECK(r.lines[1].id == 0x80000002u);
    }
    {   // chat closed: the game still draws the young lines (fading), nothing takes the mouse, nothing is checked
        size_t reads = 0;
        const auto counted = [&](uintptr_t node, float raw[4]) { ++reads; return nodes(node, raw); };
        const FrameResult r = frame_end(c, counted, m, Field{}, Field{}, true, true);
        CHECK(r.hud.ok && r.surfaces == 0 && r.count == 0 && reads == 0);
        Nodes broken = nodes;
        broken.rects[0x101] = Rect{20, NAN, 250, 12};
        CHECK(frame_end(c, broken, m, Field{}, Field{}, true, true).hud.ok);
    }
    {   // HUD clicks off (the player's switch, or a fault earlier): nothing
        const FrameResult r = frame_end(c, nodes, m, hud_field, Field{}, false, true);
        CHECK(r.surfaces == 0 && r.count == 0);
    }
    {   // a refused frame takes nothing, and the next good frame publishes again (frame_end keeps no state)
        Nodes broken = nodes;
        broken.rects[0x102] = Rect{20, 450.0f - 36, 250, 12};  // overlaps the line before it: not stacked
        const FrameResult bad = frame_end(c, broken, m, hud_field, Field{}, true, true);
        CHECK(!bad.hud.ok && bad.count == 0 && bad.surfaces == 1u);  // the chat is still open: no lines this frame
        const FrameResult good = frame_end(c, nodes, m, hud_field, Field{}, true, true);
        CHECK(good.hud.ok && good.count == 2 && good.surfaces == 1u);
    }
    {   // stable bad geometry is refused on every frame, not normalized by clipping into the same wrong clicks
        Nodes wrong = nodes;
        wrong.rects[0x101].w = 50000;
        for (int frame = 0; frame < 3; ++frame) {
            const FrameResult bad = frame_end(c, wrong, m, hud_field, Field{}, true, true);
            CHECK(!bad.hud.ok && bad.count == 0 && bad.surfaces == 1u);
        }
        CHECK(frame_end(c, nodes, m, hud_field, Field{}, true, true).count == 2);
    }
    {   // nonzero viewport origin, scaled UI units: clip in pixels, not again in UI/DPI units
        Nodes scaled;
        scaled.rects[0x500] = Rect{20, -4, 350, 12};  // pixels {50,12,700,24}, partly above viewport top 20
        Collector one;
        one.add(Seen{0x500, 0x80000001u, kHud, true});
        const Metrics offset{10, 20, 1280, 720, 2};
        const Field field{true, Rect{50, 600, 600, 36}};
        const FrameResult r = frame_end(one, scaled, offset, field, Field{}, true, true);
        CHECK(r.hud.ok && r.count == 1);
        CHECK(r.lines[0].r.x == 50 && r.lines[0].r.y == 20 && r.lines[0].r.w == 600 && r.lines[0].r.h == 16);
        CHECK(!contains(r.lines[0].r, 651, 25) && !contains(r.lines[0].r, 100, 19));
        // Closing/changing world: the next collector contains no old nodes; reopening reads only the new frame's node.
        one.clear();
        size_t reads = 0;
        const auto counted = [&](uintptr_t node, float raw[4]) { ++reads; return scaled(node, raw); };
        CHECK(frame_end(one, counted, offset, Field{}, Field{}, true, true).count == 0 && reads == 0);
        one.add(Seen{0x500, 0x80000002u, kHud, true});
        const FrameResult reopened = frame_end(one, counted, offset, field, Field{}, true, true);
        CHECK(reads == 1 && reopened.count == 1 && reopened.lines[0].id == 0x80000002u);
    }
    {   // a /help burst pushed the older Kiln line above the top of the screen: the frame is fine, that line is not published,
        // the other is, and a line half off the screen is published as far as it shows
        Nodes pushed = nodes;
        pushed.rects[0x100] = Rect{20, -200, 250, 12};
        pushed.rects[0x101] = Rect{20, -188, 250, 24};  // ends 24 units below its top: -188 .. -164 units, off the screen
        pushed.rects[0x102] = Rect{20, -6, 250, 12};    // half off the top: -12 .. 12 pixels
        pushed.rects[0x103] = Rect{20, 450.0f, 250, 12};
        Collector half = c;
        half.lines[2] = Seen{0x102, 0x80000005u, kHud, true};
        const FrameResult r = frame_end(half, pushed, m, hud_field, Field{}, true, true);
        CHECK(r.hud.ok && r.surfaces == 1u && r.count == 2);
        CHECK(r.lines[0].id == 0x80000005u && r.lines[0].r.y == 0 && r.lines[0].r.h == 12);
        CHECK(r.lines[1].id == 0x80000002u && r.lines[1].r.y == 900 && r.lines[1].r.h == 24);
    }
    {   // a node whose rectangle cannot be read (or none): left out as a line without layout, the others stay clickable
        // (a fault reading it turns clicks off in chat_click.cpp)
        Collector bad = c;
        bad.add(Seen{0x999, 0x80000003u, kHud, true});
        const FrameResult r = frame_end(bad, nodes, m, hud_field, Field{}, true, true);
        CHECK(r.hud.ok && r.count == 2 && r.surfaces == 1u);
        Collector null_node;
        null_node.add(Seen{0, 0x80000003u, kHud, true});
        const FrameResult r2 = frame_end(null_node, nodes, m, hud_field, Field{}, true, true);
        CHECK(r2.hud.ok && r2.count == 0);
    }
    {   // the metrics are not usable this frame: nothing published, no violation
        const FrameResult r = frame_end(c, nodes, Metrics{0, 0, 1920, 1080, 0}, hud_field, Field{}, true, true);
        CHECK(r.hud.ok && r.count == 0);
    }
    {   // a new line's first frame (no layout yet): left out, the others stay clickable
        Collector fresh = c;
        nodes.rects[0x104] = Rect{0, 0, 0, 0};
        fresh.add(Seen{0x104, 0x80000004u, kHud, true});
        const FrameResult r = frame_end(fresh, nodes, m, hud_field, Field{}, true, true);
        CHECK(r.hud.ok && r.count == 2);
    }
    {   // the Social tab, scrolled: the game culled the lines out of view before LineRender, so the recorded ones are the
        // visible ones (here the 20th to the 25th line of 64, placed from the top of its panel); Social's field unfocused
        Collector social;
        for (int i = 0; i < 6; ++i) {
            nodes.rects[0x200 + i] = Rect{300, 100.0f + 14 * i, 280, i == 3 ? 28.0f : 14.0f};  // the 4th wraps
            if (i >= 4) nodes.rects[0x200 + i].y += 14;
            social.add(Seen{0x200 + static_cast<uintptr_t>(i), i % 2 ? 0x80000010u + i : 0u, kSocial, i % 2 == 1});
        }
        const FrameResult r = frame_end(social, nodes, m, Field{}, Field{}, true, true);
        CHECK(r.social.ok && r.surfaces == 2u && r.count == 3);
        CHECK(r.lines[1].id == 0x80000013u && r.lines[1].r.h == 56);  // the wrapped line: its whole height
        CHECK(r.lines[2].r.y == (100 + 14 * 5 + 14) * 2);
        // the same lines with the Social tab's field focused below them: still fine; above them: nothing of them shows
        // above the field, so nothing is clickable (not a refusal); a field whose height is no text line's: refused
        CHECK(frame_end(social, nodes, m, Field{}, Field{true, Rect{600, 420, 560, 30}}, true, true).social.ok);
        const FrameResult under = frame_end(social, nodes, m, Field{}, Field{true, Rect{600, 150, 560, 30}}, true, true);
        CHECK(under.social.ok && under.count == 0 && under.surfaces == 2u);
        const Field odd{true, Rect{600, 420, 560, 300}};
        const FrameResult bad = frame_end(social, nodes, m, Field{}, odd, true, true);
        CHECK(!bad.social.ok && bad.count == 0 && bad.surfaces == 2u);
        // both chats in one frame are checked apart: a refused Social does not take the HUD's lines
        Collector both = c;
        for (size_t i = 0; i < social.count; ++i) both.add(social.lines[i]);
        const FrameResult r2 = frame_end(both, nodes, m, hud_field, odd, true, true);
        CHECK(r2.hud.ok && !r2.social.ok && r2.surfaces == 3u && r2.count == 2);
        CHECK(r2.lines[0].surface == kHud && r2.lines[1].surface == kHud);
    }
    {   // at most kMaxPublished lines
        Collector many;
        for (size_t i = 0; i < 40; ++i) {
            nodes.rects[0x300 + i] = Rect{20, 10.0f + 12 * i, 250, 12};
            many.add(Seen{0x300 + i, 0x80000100u + static_cast<uint32_t>(i), kSocial, true});
        }
        const FrameResult r = frame_end(many, nodes, m, Field{}, Field{}, true, true);
        CHECK(r.social.ok && r.count == kMaxPublished);
    }
}

static void test_refusal_log() {
    RefusalLog log;
    bool final = false;
    const char* a = "a";
    const char* b = "b";
    CHECK(log.take(kHud, a, &final) && !final);
    CHECK(!log.take(kHud, a, &final));      // the same reason again: not logged
    CHECK(log.take(kSocial, a, &final));    // the other chat counts apart
    CHECK(log.take(kHud, b, &final) && !final);
    CHECK(log.take(kHud, a, &final) && !final);
    CHECK(log.take(kHud, b, &final) && final);  // the fourth for the HUD chat: the last one
    CHECK(!log.take(kHud, a, &final));
}

int main() {
    test_layout();
    test_observe();
    test_collector_and_pixels();
    test_check();
    test_frame_end();
    test_refusal_log();
    std::printf("chat_click_test: %d checks passed\n", g_checks);
    return 0;
}
