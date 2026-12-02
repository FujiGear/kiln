// SPDX-License-Identifier: MIT
// A fake end-to-end of kiln.ui's rich chat lines (chat_rich_hooks.h with the cache and markup headers, in the order
// chat_rich.cpp runs them): the captured RichLine (the shared vector) arrives, the game's line renderer reaches its two
// hook sites for that line in a fake frame laid out as clients 26430625-27063612 lay it out (sigdb values), and Kiln's
// markup lands in the text escape's result, the line's colour on the text object. Every other line, a frame that is not
// as the build says, and a fault leave the game's memory untouched. The build's tables are read from fake string views.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../chat_rich_cache.h"
#include "../chat_rich_hooks.h"
#include "chat_rich_fixture.h"

using namespace kui::chat_rich;

static int g_checks = 0;
#define CHECK(x)                                                                    \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

// Host memory standing in for the game's: only registered ranges are readable/writable; `fault` fails every access.
struct FakeMem final : Mem {
    struct Range { uintptr_t lo, hi; };
    std::vector<Range> ranges;
    bool fault = false;
    mutable int writes = 0;
    void add(const void* p, size_t n) { ranges.push_back({reinterpret_cast<uintptr_t>(p), reinterpret_cast<uintptr_t>(p) + n}); }
    bool ok(uintptr_t at, size_t n) const {
        if (fault) return false;
        for (const auto& r : ranges)
            if (at >= r.lo && n <= r.hi - at && at + n <= r.hi) return true;
        return false;
    }
    bool read(uintptr_t at, void* out, size_t n) const override {
        if (!ok(at, n)) return false;
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    }
    bool write(uintptr_t at, const void* in, size_t n) const override {
        if (!ok(at, n)) return false;
        std::memcpy(reinterpret_cast<void*>(at), in, n);
        ++writes;
        return true;
    }
};

// LineRender's frame: rbp sits inside it; the text escape's result at rbp - 0x50, the text object at rbp + 0x1c0.
struct Frame {
    alignas(16) uint8_t bytes[0x800]{};
    uintptr_t rbp() const { return reinterpret_cast<uintptr_t>(bytes) + 0x200; }
    uint8_t* at(intptr_t off) { return bytes + 0x200 + off; }
};
// A chat line (0x188 bytes): tag1 at 0x160, tag2 at 0x164.
struct Line {
    alignas(16) uint8_t bytes[0x188]{};
    uintptr_t addr() const { return reinterpret_cast<uintptr_t>(bytes); }
    void tags(uint32_t t1, uint32_t t2) {
        std::memcpy(bytes + 0x160, &t1, 4);
        std::memcpy(bytes + 0x164, &t2, 4);
    }
};

// What LineEscape and NativeTextLine leave there before Kiln's hooks run.
static void game_wrote(Frame& f) {
    static const char kEscaped[] = "plain fallback";
    f.at(-0x50)[0] = 0;                                           // error byte
    const GameText t{kEscaped, sizeof kEscaped - 1, text_hash(kEscaped, sizeof kEscaped - 1)};
    std::memcpy(f.at(-0x48), &t, sizeof t);                       // the escaped text
    uint8_t* obj = f.at(0x1c0);
    std::memset(obj, 0, 0x150);
    const uint32_t white = 0xFFFFFFFFu;                           // NativeTextLine: colour 0xffffffff, flags 0, bits 0
    std::memcpy(obj + 0xb0, &white, 4);
}

static Layout build_layout() {
    Layout l;
    // the captures on every measured build (static-proofs.txt): line.tag1 0x160, tag2 0x164, lr.text_result 0xb0 (-0x50),
    // lr.text_result_text 0xb8 (-0x48); lr.textobj 0x1c0, footer.text 0x10, text_color 0xc0, text_flags 0xa0, text_bits 0xe4,
    // textobj.color_flag 0x40, color_bit 1
    CHECK(layout_rich(0x160, 0x164, 0xb0, 0xb8, &l));
    CHECK(l.text_result == -0x50 && l.result_text == 8);
    CHECK(layout_colour(0x1c0, 0x10, 0xc0, 0xa0, 0xe4, 0x40, 1, &l));
    CHECK(l.color == 0xb0 && l.flags == 0x90 && l.bits == 0xd4);
    return l;
}

int main() {
    const Layout L = build_layout();
    // ---- layout sanity: a capture gone wrong keeps the feature off ----
    {
        Layout x;
        CHECK(!layout_rich(0, 0x164, 0xb0, 0xb8, &x) && !layout_rich(0x160, 0x160, 0xb0, 0xb8, &x));
        CHECK(!layout_rich(0x160, 0x164, 0xb8, 0xb0, &x));   // the GameText before the error byte
        CHECK(!layout_rich(0x160, 0x164, 0xb0, 0xf0, &x));   // past the result
        CHECK(!layout_rich(0x160, 0x164, 300, 0xb8, &x) && !layout_rich(0x160, 5000, 0xb0, 0xb8, &x));
        CHECK(!layout_colour(0x1c0, 0x10, 0x8, 0xa0, 0xe4, 0x40, 1, &x));  // the colour before the object
        CHECK(!layout_colour(0x1c0, 0x10, 0xc0, 0xa0, 0xe4, 0, 1, &x) && !layout_colour(0, 0x10, 0xc0, 0xa0, 0xe4, 0x40, 1, &x));
    }

    // ---- the build's tables, as views into the exe's image ----
    std::vector<std::string> strings = {"b", "bold", "i", "italic", "warning", "namedStyles/warning/warning", "chatNameOther",
                                        "namedStyles/textChatSpeakerNameOther/textChatSpeakerNameOther", "bad\x01", "x",
                                        "info_circle", "info_circle", "edit", "edit"};
    std::string image(4096, '\0');
    std::vector<size_t> at;
    size_t used = 0;
    for (const auto& s : strings) {
        at.push_back(used);
        std::memcpy(image.data() + used, s.data(), s.size());
        used += s.size() + 1;
    }
    const uintptr_t lo = reinterpret_cast<uintptr_t>(image.data()), hi = lo + image.size();
    std::vector<View> tags;  // {name, path} entries, 0x20 apart
    for (int i : {0, 2, 4, 6, 8}) {
        tags.push_back(View{lo + at[i], strings[i].size()});
        tags.push_back(View{lo + at[i + 1], strings[i + 1].size()});
    }
    tags.push_back(View{0x1000, 3});  // a view outside the image
    tags.push_back(View{lo + at[4], 7});
    std::vector<View> images = {View{lo + at[10], 11}, View{lo + at[11], 11}, View{lo + at[12], 4}, View{lo + at[13], 4}};
    FakeMem tm;
    tm.add(image.data(), image.size());
    tm.add(tags.data(), tags.size() * sizeof(View));
    tm.add(images.data(), images.size() * sizeof(View));
    Vocabulary v;
    size_t added = 0;
    CHECK(read_table(tm, reinterpret_cast<uintptr_t>(tags.data()), 6, 0x20, 0x10, lo, hi,
                     [&](std::string_view n, std::string_view p) { added += add_tag(v, n, p) ? 1 : 0; }) == 4);
    CHECK(added == 4 && v.bold_tag == "b" && v.italic_tag == "i" && v.styles.size() == 2);
    CHECK(v.styles[1].tag == "chatNameOther" && v.styles[1].field == "namedStyles.textChatSpeakerNameOther");
    CHECK(read_table(tm, reinterpret_cast<uintptr_t>(images.data()), 2, 0x20, 0,
                     lo, hi, [&](std::string_view legacy, std::string_view second) {
                         CHECK(second.empty());
                         add_image(v, legacy);
                     }) == 2);
    CHECK(v.images.size() == 2 && v.images[0] == "info_circle" && v.images[1] == "edit");
    CHECK(read_table(tm, reinterpret_cast<uintptr_t>(tags.data()), 65, 0x20, 0x10, lo, hi, [](auto, auto) {}) == 0);
    CHECK(read_table(tm, reinterpret_cast<uintptr_t>(tags.data()), 4, 0x10, 0x10, lo, hi, [](auto, auto) {}) == 0);
    CHECK(read_table(tm, 0, 4, 0x20, 0x10, lo, hi, [](auto, auto) {}) == 0);
    for (auto& s : v.styles) s.colour = true;
    v.styles[0].rgb = 0xED494A;
    v.styles[1].rgb = 0x8FC7FF;
    v.colours = true;

    // ---- the captured RichLine arrives (chat_lines op 1) ----
    Cache cache;
    Pins pins;
    const auto body = chat_rich_test::every_field();
    auto e = std::make_shared<Entry>();
    CHECK(decode(body.data(), body.size(), &e->line) == Error::none);
    cache.put(3, e, 1000);
    BuildOptions opts;
    opts.line_colour = true;

    Frame f;
    Line kiln, vanilla, loca, unknown;
    kiln.tags(0, 0x80000001u);
    vanilla.tags(0, 0);
    loca.tags(0x2fec0cdf, 0x80000001u);  // a game notice with a loca tag: tag2 is its argument, not Kiln's
    unknown.tags(0, 0x80000077u);
    FakeMem m;
    m.add(f.bytes, sizeof f.bytes);
    for (Line* l : {&kiln, &vanilla, &loca, &unknown}) m.add(l->bytes, sizeof l->bytes);
    Handoff h;

    // the two hooks as chat_rich.cpp runs them for one LineRender call
    auto render = [&](Line& line, uintptr_t escape_rax, uintptr_t text_rax, Put* sub, Put* col) {
        game_wrote(f);
        *sub = *col = Put::frame;
        h = Handoff{};
        uint32_t id = 0;
        const Seen s = line_ids(m, L, line.addr(), &id);
        if (s == Seen::kiln) {
            auto found = cache.find(id, 2000);
            if (found) {
                prepare(*found, v, opts);
                pins.hold(found);
                h = Handoff{true, f.rbp(), line.addr(), found->line_colour, found->rgb};
                if (found->ok)
                    *sub = substitute(m, L, f.rbp(), escape_rax, found->markup.data(), found->markup.size(), found->hash);
            }
        }
        uint32_t rgb = 0;
        if (take(h, f.rbp(), line.addr(), &rgb)) *col = colour(m, L, f.rbp(), text_rax, rgb);
        return s;
    };
    const uintptr_t esc = f.rbp() - 0x50, obj = f.rbp() + 0x1c0;

    // a Kiln line: markup and colour
    Put sub, col;
    CHECK(render(kiln, esc, obj, &sub, &col) == Seen::kiln && sub == Put::done && col == Put::done);
    GameText got{};
    std::memcpy(&got, f.at(-0x48), sizeof got);
    // this vocabulary has only warning and chatNameOther: gold and green are bold (no style near their hue)
    const std::string want = "<b>Welcome Iron Sword</b><img info_circle><b>kiln.commands</b><chatNameOther>Ada</chatNameOther>"
                             "<warning> \\<warn> \\\\ </warning><b>Wolf</b>";
    CHECK(f.at(-0x50)[0] == 0);
    CHECK(std::string(got.data, got.length) == want && got.hash == text_hash(want.data(), want.size()));
    CHECK(got.data == e->markup.data());  // the cache entry's own bytes, kept alive by the pins
    uint32_t c = 0;
    uint16_t fl = 0;
    std::memcpy(&c, f.at(0x1c0 + 0xb0), 4);
    std::memcpy(&fl, f.at(0x1c0 + 0x90), 2);
    CHECK(c == 0xFF0088FFu);                 // #FF8800 as keen::Color (A B G R), alpha kept
    CHECK(fl == 0x40 && f.at(0x1c0 + 0xd4)[0] == 1);
    CHECK(!h.valid);                         // taken once
    {
        // the colour keeps the alpha NativeTextLine left
        uint8_t obj2[0x150]{};
        const uint32_t half = 0x7F123456u;
        std::memcpy(obj2 + 0xb0, &half, 4);
        CHECK(keen_colour(half, 0xABCDEF) == 0x7FEFCDABu);
    }

    // every other line: not one byte written
    for (Line* l : {&vanilla, &loca, &unknown}) {
        game_wrote(f);
        const std::vector<uint8_t> before(f.bytes, f.bytes + sizeof f.bytes);
        const int writes = m.writes;
        render(*l, esc, obj, &sub, &col);
        CHECK(std::memcmp(before.data(), f.bytes, sizeof f.bytes) == 0 && m.writes == writes);
    }
    CHECK(render(vanilla, esc, obj, &sub, &col) == Seen::other && render(loca, esc, obj, &sub, &col) == Seen::other);

    // a frame not as the build says: nothing written, the caller turns the piece off
    {
        game_wrote(f);
        const int writes = m.writes;
        render(kiln, esc + 8, obj, &sub, &col);
        CHECK(sub == Put::frame && col == Put::done);
        render(kiln, esc, obj + 16, &sub, &col);
        CHECK(sub == Put::done && col == Put::frame);
        CHECK(m.writes == writes + 3 + 2);  // only the parts that matched wrote (colour 3, text 2)
    }
    // the colour hook of another LineRender call (another frame or line) takes nothing
    {
        h = Handoff{true, f.rbp(), kiln.addr(), true, 0x112233};
        uint32_t rgb = 0;
        CHECK(!take(h, f.rbp() + 0x100, kiln.addr(), &rgb) && !h.valid);
        h = Handoff{true, f.rbp(), kiln.addr(), true, 0x112233};
        CHECK(!take(h, f.rbp(), vanilla.addr(), &rgb));
        h = Handoff{true, f.rbp(), kiln.addr(), false, 0};
        CHECK(!take(h, f.rbp(), kiln.addr(), &rgb));   // no root colour: nothing to set
    }
    // a fault reading or writing: reported, never a crash
    {
        m.fault = true;
        uint32_t id = 0;
        CHECK(line_ids(m, L, kiln.addr(), &id) == Seen::fault);
        CHECK(substitute(m, L, f.rbp(), esc, "x", 1, 0) == Put::fault);
        CHECK(colour(m, L, f.rbp(), obj, 0) == Put::fault);
        m.fault = false;
        CHECK(line_ids(m, L, 0x10, &id) == Seen::fault);  // unregistered memory
    }
    // a line that arrived on another link, or after a reset, is not drawn rich
    {
        cache.reset(4);
        game_wrote(f);
        render(kiln, esc, obj, &sub, &col);
        GameText g2{};
        std::memcpy(&g2, f.at(-0x48), sizeof g2);
        CHECK(std::string(g2.data, g2.length) == "plain fallback");
        CHECK(pins.held() == 3);  // the entry the earlier frames used is still pinned (three renders held it)
        for (size_t i = 0; i < kPinFrames; ++i) pins.frame();
        CHECK(pins.held() == 0);
    }
    std::printf("chat_rich_hooks_test: %d checks passed\n", g_checks);
    return 0;
}
