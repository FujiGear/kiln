// SPDX-License-Identifier: MIT
// The game markup Kiln builds for a rich line (chat_rich_markup.h): escaping, the build's own tags only and never
// nested, the image whitelist, the 2 KiB cap, palette mapping to the nearest reachable style (and bold when none is close),
// the line's own colour, the vocabulary read from the build's alias table, the phase-5 extension point.
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "../chat_rich_markup.h"
#include "chat_rich_fixture.h"

using namespace kui::chat_rich;
using chat_rich_test::W;

static int g_checks = 0;
#define CHECK(x)                                                                    \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

// The alias table of clients 26430625 / 27054636 / 27063612 as their markup parser has it (static read,
// out/chat-rich-native/static-proofs.txt), and colours as kiln.types would give them (#44's figures; values only matter
// for which is nearest).
static Vocabulary game_vocabulary(bool colours = true) {
    Vocabulary v;
    const char* table[][2] = {
        {"b", "bold"}, {"i", "italic"}, {"h1", "namedStyles/h1/h1"}, {"h2", "namedStyles/h2/h2"}, {"h3", "namedStyles/h3/h3"},
        {"warning", "namedStyles/warning/warning"}, {"mutedItalic", "namedStyles/mutedItalic/mutedItalic"},
        {"location", "namedStyles/location/location"}, {"npc", "namedStyles/npc/npc"},
        {"craftingstation", "namedStyles/craftingstation/craftingstation"}, {"keyitem", "namedStyles/keyitem/keyitem"},
        {"lorename", "namedStyles/lorename/lorename"},
        {"chatNameSelf", "namedStyles/textChatSpeakerNameSelf/textChatSpeakerNameSelf"},
        {"chatNameOther", "namedStyles/textChatSpeakerNameOther/textChatSpeakerNameOther"},
        {"upgradeHighlight", "namedStyles/upgradeHighlight/upgradeHighlight"},
        {"attribute", "namedStyles/impactAttribute/impactAttribute"},
    };
    for (auto& e : table) CHECK(add_tag(v, e[0], e[1]));
    for (const char* img : {"arrow_left_right", "missing", "info_circle", "warning_triangle", "external_link", "edit"})
        CHECK(add_image(v, img));
    if (!colours) return v;
    auto set = [&](const char* tag, uint32_t rgb, bool bold, bool sized = false) {
        for (auto& s : v.styles)
            if (s.tag == tag) s.colour = true, s.rgb = rgb, s.bold = bold, s.sized = sized;
    };
    set("h1", 0xFFFFFF, true, true);
    set("h2", 0xFF0000, true, true);   // a heading in red must never be picked: it changes the size
    set("warning", 0xED494A, true);
    set("mutedItalic", 0x9A9A9A, false);
    set("chatNameSelf", 0xFFD436, true);
    set("chatNameOther", 0x8FC7FF, true);
    set("upgradeHighlight", 0x83E974, true);
    v.colours = true;
    return v;
}

static RichLine decode_ok(const std::vector<uint8_t>& b) {
    RichLine l;
    CHECK(decode(b.data(), b.size(), &l) == Error::none);
    return l;
}

// root + children, each {text, flags, colour, kind}
struct C {
    const char* text;
    uint8_t flags = 0;
    uint32_t colour = 0;
    uint8_t kind = 0;
};
static RichLine line(C root, std::vector<C> kids = {}) {
    W w;
    w.u32(0x80000010u).u8(1).str("test");
    w.node(root.kind, root.text, root.flags, root.colour, "", kNoAction, kids.size());
    for (auto& k : kids) w.node(k.kind, k.text, k.flags, k.colour, "", kNoAction, 0);
    w.u8(0);
    return decode_ok(w.b);
}

static std::string markup(const RichLine& l, const Vocabulary& v, BuildOptions o = {}) {
    Built b;
    CHECK(build(l, v, o, &b));
    return b.markup;
}

static uint32_t pal(uint32_t i) { return (kColourPalette << kColourTagShift) | i; }

int main() {
    const Vocabulary v = game_vocabulary();
    // ---- the vocabulary from the build's table ----
    CHECK(v.bold_tag == "b" && v.italic_tag == "i" && v.styles.size() == 14);
    CHECK(v.styles[3].tag == "warning" && v.styles[3].field == "namedStyles.warning");
    CHECK(v.styles[10].tag == "chatNameSelf" && v.styles[10].field == "namedStyles.textChatSpeakerNameSelf");
    {
        Vocabulary bad;
        CHECK(!add_tag(bad, "a b", "namedStyles/x/x"));        // not a name the builder can emit
        CHECK(!add_tag(bad, "x<y", "namedStyles/x/x"));
        CHECK(!add_tag(bad, "", "namedStyles/x/x"));
        CHECK(!add_tag(bad, "x", "namedStyles//x"));
        CHECK(!add_tag(bad, "x", "/x"));
        CHECK(!add_tag(bad, "x", "underline"));                 // an unknown font variant: left out
        CHECK(!add_tag(bad, std::string(65, 'x'), "namedStyles/x/x"));
        CHECK(!add_image(bad, "evil> <b"));
        CHECK(bad.styles.empty() && bad.images.empty() && bad.bold_tag.empty());
    }

    // ---- escaping: server text never becomes markup ----
    CHECK(markup(line({"a<b\\c>d"}), v) == "a\\<b\\\\c>d");
    CHECK(markup(line({"<warning>x</warning>"}), v) == "\\<warning>x\\</warning>");
    CHECK(markup(line({"<img edit>"}), v) == "\\<img edit>");
    CHECK(markup(line({"caf\xC3\xA9 \xE6\x97\xA5"}), v) == "caf\xC3\xA9 \xE6\x97\xA5");

    // ---- styles: one tag per span, never nested; adjacent spans of one tag merge ----
    CHECK(markup(line({"Hi ", kBold}), v) == "<b>Hi </b>");
    CHECK(markup(line({"Hi ", kItalic}), v) == "<i>Hi </i>");
    CHECK(markup(line({"Hi ", kBold | kItalic}), v) == "<b>Hi </b>");
    CHECK(markup(line({"a", kUnderline | kStrike}), v) == "a");  // no native tag: plain
    CHECK(markup(line({"x ", kBold}, {{"y", 0}, {"z"}}), v) == "<b>x yz</b>");  // children inherit bold, merge
    CHECK(markup(line({"x "}, {{"y", kBold}, {" z"}}), v) == "x <b>y</b> z");

    // ---- palette: nearest reachable style; headings never; white and far colours bold ----
    CHECK(markup(line({"r", 0, pal(12)}), v) == "<warning>r</warning>");          // red
    CHECK(markup(line({"r", 0, pal(4)}), v) == "<warning>r</warning>");           // dark red
    CHECK(markup(line({"g", 0, pal(6)}), v) == "<chatNameSelf>g</chatNameSelf>"); // gold
    CHECK(markup(line({"y", 0, pal(14)}), v) == "<chatNameSelf>y</chatNameSelf>");// yellow
    CHECK(markup(line({"a", 0, pal(11)}), v) == "<chatNameOther>a</chatNameOther>"); // aqua
    CHECK(markup(line({"g", 0, pal(10)}), v) == "<upgradeHighlight>g</upgradeHighlight>"); // green
    CHECK(markup(line({"g", 0, pal(7)}), v) == "<mutedItalic>g</mutedItalic>");   // grey
    CHECK(markup(line({"w", 0, pal(15)}), v) == "<b>w</b>");                      // white: no style close: bold
    CHECK(markup(line({"k", 0, pal(0)}), v) == "<b>k</b>");                       // black
    CHECK(markup(line({"p", 0, pal(13)}), v) == "<b>p</b>");                      // purple: no style near its hue
    CHECK(markup(line({"g", 0, pal(2)}), v) == "<upgradeHighlight>g</upgradeHighlight>"); // dark green
    CHECK(markup(line({"b", 0, pal(9)}), v) == "<chatNameOther>b</chatNameOther>");       // blue
    CHECK(markup(line({"d", 0, pal(8)}), v) == "<b>d</b>");                      // dark grey: far from the grey style
    CHECK(markup(line({"e", 0, 0x01EE4A4Au}), v) == "<warning>e</warning>");      // exact near the warning red
    {
        // no colours read (no kiln.types): coloured spans are bold
        const Vocabulary plain = game_vocabulary(false);
        CHECK(markup(line({"r", 0, pal(12)}), plain) == "<b>r</b>");
        CHECK(markup(line({"r", kItalic}), plain) == "<i>r</i>");
    }

    // ---- the line's own colour ----
    {
        Built b;
        const RichLine l = line({"Hello ", 0, 0x01FF8800u}, {{"you", 0, 0x01FF8800u}, {" red", 0, pal(12)}});
        BuildOptions on;
        on.line_colour = true;
        CHECK(build(l, v, on, &b) && b.line_colour && b.rgb == 0xFF8800);
        CHECK(b.markup == "Hello you<warning> red</warning>");  // the root colour is the text object's
        BuildOptions off;  // line colours off: the root colour maps like any span
        CHECK(build(l, v, off, &b) && b.markup == "<chatNameSelf>Hello you</chatNameSelf><warning> red</warning>");
        const RichLine p = line({"plain"}, {{"red", 0, pal(12)}});
        CHECK(build(p, v, on, &b) && !b.line_colour && b.markup == "plain<warning>red</warning>");
        const RichLine q = line({"pal", 0, pal(6)});
        CHECK(build(q, v, on, &b) && b.line_colour && b.rgb == 0xFFAA00 && b.markup == "pal");
    }

    // ---- images: the build's legacy names only ----
    CHECK(markup(line({"see "}, {{"info_circle", 0, 0, 5}, {" now"}}), v) == "see <img info_circle> now");
    CHECK(markup(line({"x"}, {{"gizmo_rotate_q", 0, 0, 5}}), v) == "x");          // not in the table: left out
    CHECK(markup(line({"x"}, {{"edit>", 0, 0, 5}}), v) == "x");
    {
        BuildOptions o;
        o.images = false;  // chat.ui.images off
        CHECK(markup(line({"x"}, {{"edit", 0, 0, 5}}), v, o) == "x");
    }
    {
        Built b;
        CHECK(!build(line({""}), v, {}, &b));                     // nothing to show: the game's line
        CHECK(!build(line({"x", 0, 0, 5}), v, {}, &b));            // an unknown image alone
    }

    // ---- the cap ----
    {
        W w;
        w.u32(0x80000011u).u8(0).str("m").node(0, std::string(1024, 'a'), 0, 0, "", kNoAction, 1);
        w.node(0, std::string(1023, 'b'), 0, 0, "", kNoAction, 0).u8(0);
        Built b;
        CHECK(build(decode_ok(w.b), v, {}, &b) && b.markup.size() == 2047);
        W x;  // 1024 '<' escape to 2048 bytes, one more byte is over the cap
        x.u32(0x80000011u).u8(0).str("m").node(0, std::string(1024, '<'), 0, 0, "", kNoAction, 1);
        x.node(0, "x", 0, 0, "", kNoAction, 0).u8(0);
        CHECK(!build(decode_ok(x.b), v, {}, &b) && b.markup.empty());
        W y;
        y.u32(0x80000011u).u8(0).str("m").node(0, std::string(1024, '<'), 0, 0, "", kNoAction, 0).u8(0);
        CHECK(build(decode_ok(y.b), v, {}, &b) && b.markup.size() == kMaxMarkupBytes);
        BuildOptions small;
        small.cap = 100;
        CHECK(!build(decode_ok(y.b), v, small, &b));
    }

    // ---- the phase-5 extension point: a style only reachable through Kiln's alias-miss hook ----
    {
        Vocabulary e = game_vocabulary();
        CHECK(add_extension(e, "redText", "namedStyles/redText/redText") && e.styles.back().field == "namedStyles.redText");
        CHECK(!add_extension(e, "x", "bold"));
        e.styles.back().colour = true;
        e.styles.back().rgb = 0xFF5555;
        CHECK(markup(line({"r", 0, pal(12)}), e) == "<warning>r</warning>");  // not reachable yet
        e.extensions = true;
        CHECK(markup(line({"r", 0, pal(12)}), e) == "<redText>r</style>");  // the parser's generic close
        CHECK(e.styles.back().path == "namedStyles/redText/redText");
        CHECK(nearest(e, 0xFF5555, false) != static_cast<int>(e.styles.size() - 1));
    }

    // ---- the shared vector ----
    {
        const RichLine l = decode_ok(chat_rich_test::every_field());
        BuildOptions o;
        o.line_colour = true;
        Built b;
        CHECK(build(l, v, o, &b));
        CHECK(b.markup == "<b>Welcome </b><chatNameSelf>Iron Sword</chatNameSelf><img info_circle><b>Commands</b>"
                          "<chatNameOther>Ada</chatNameOther><warning> \\<warn> \\\\ </warning>"
                          "<upgradeHighlight>Wolf</upgradeHighlight>");
        CHECK(b.line_colour && b.rgb == 0xFF8800);
    }

    // ---- random lines: every tag is the build's, balanced, never nested ----
    {
        std::set<std::string> known{"b", "i", "img"};
        for (const auto& s : v.styles) known.insert(s.tag);
        std::mt19937 rng(7);
        const char* texts[] = {"a", "<", "\\", "x y", "<b>", "</b>", "info_circle", "\xC3\xA9"};
        for (int i = 0; i < 3000; ++i) {
            W w;
            const int kids = static_cast<int>(rng() % 6);
            w.u32(0x80000012u).u8(0).str("m");
            auto colour = [&] {
                switch (rng() % 3) {
                    case 0: return 0u;
                    case 1: return pal(static_cast<uint32_t>(rng() % 16));
                    default: return (kColourExact << kColourTagShift) | (static_cast<uint32_t>(rng()) & kRgbMask);
                }
            };
            w.node(static_cast<uint8_t>(rng() % 6), texts[rng() % 8], static_cast<uint8_t>(rng() % 16), colour(), "", kNoAction,
                   static_cast<uint64_t>(kids));
            for (int k = 0; k < kids; ++k)
                w.node(static_cast<uint8_t>(rng() % 6), texts[rng() % 8], static_cast<uint8_t>(rng() % 16), colour(), "", kNoAction, 0);
            w.u8(0);
            BuildOptions o;
            o.line_colour = rng() % 2;
            Built b;
            if (!build(decode_ok(w.b), v, o, &b)) continue;
            // every unescaped '<' opens or closes a tag of the vocabulary; tags never nest
            std::string open;
            const std::string& m = b.markup;
            for (size_t at = 0; at < m.size(); ++at) {
                if (m[at] == '\\') {
                    CHECK(at + 1 < m.size() && (m[at + 1] == '<' || m[at + 1] == '\\'));  // only Kiln's two escapes
                    ++at;
                    continue;
                }
                if (m[at] != '<') continue;
                const size_t end = m.find('>', at);
                CHECK(end != std::string::npos);
                std::string inner = m.substr(at + 1, end - at - 1);
                const bool closing = !inner.empty() && inner[0] == '/';
                if (closing) inner.erase(0, 1);
                const std::string name = inner.substr(0, inner.find(' '));
                CHECK(known.count(name));
                at = end;
                if (name == "img") continue;
                if (closing) {
                    CHECK(open == name);
                    open.clear();
                } else {
                    CHECK(open.empty());
                    open = name;
                }
            }
            CHECK(open.empty());
        }
    }
    std::printf("chat_rich_markup_test: %d checks passed\n", g_checks);
    return 0;
}
