// SPDX-License-Identifier: MIT
// kiln:chatlines RichLine as kiln.ui decodes it (chat_rich_wire.h): the shared vector with every field, every cap,
// strict UTF-8, depth and node counts, padding and trailing bytes, every truncation, random corruption (no crash).
#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "../chat_rich_wire.h"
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

static Error dec(const std::vector<uint8_t>& b, RichLine* out = nullptr) {
    RichLine tmp;
    return decode(b.data(), b.size(), out ? out : &tmp);
}

// a one-node line around `text` with the given flags / colour / hover / action and `actions` run actions
static std::vector<uint8_t> one(std::string_view text, uint8_t flags = 0, uint32_t colour = 0, std::string_view hover = "",
                                uint8_t action = kNoAction, int actions = 0) {
    W w;
    w.u32(0x80000002u).u8(0).str("mod");
    w.node(0, text, flags, colour, hover, action, 0);
    w.u8(static_cast<uint8_t>(actions));
    for (int i = 0; i < actions; ++i) w.action(0, "/x", 0);
    return w.b;
}

int main() {
    // ---- the shared vector ----
    const auto v = chat_rich_test::every_field();
    // its bytes, fixed: lane chat-rich-server's encoder must write exactly these (out/chat-rich-native report)
    const std::string want =
        "01000080"  "02" "096b696c6e2e63686174"
        "00" "0857656c636f6d6520" "01" "0088ff01" "0a526f6f7420686f766572" "00" "05"
        "01" "0a49726f6e2053776f7264" "06" "06000002" "07416e206974656d" "ff" "00"
        "05" "0b696e666f5f636972636c65" "00" "00000000" "00" "ff" "00"
        "04" "0d6b696c6e2e636f6d6d616e6473" "08" "00000000" "00" "01" "00"
        "03" "03416461" "00" "0b000002" "084120706c61796572" "02" "00"
        "00" "0a203c7761726e3e205c20" "00" "0c000002" "00" "ff" "01"
        "02" "04576f6c66" "00" "00aa0001" "00" "03" "00"
        "06"
        "00" "092f7470203120322033" "0000"
        "01" "062f686f6d6520" "0000"
        "02" "0531203220330000"
        "03" "1868747470733a2f2f66726f73746465762e696f2f6b696c6e" "0000"
        "04" "0854656c65706f7274" "5802"
        "05" "08636f6d6d616e6473" "0000";
    if (chat_rich_test::hex(v) != want) {
        std::fprintf(stderr, "vector: %s\nwant:   %s\n", chat_rich_test::hex(v).c_str(), want.c_str());
        CHECK(false);
    }
    RichLine line;
    CHECK(dec(v, &line) == Error::none);
    CHECK(line.id == 0x80000001u && line.category == Category::reply && line.owner == "kiln.chat");
    CHECK(line.nodes.size() == 7 && line.actions.size() == 6);
    CHECK(line.nodes[0].text == "Welcome " && line.nodes[0].flags == kBold && line.nodes[0].colour == 0x01FF8800u &&
          line.nodes[0].hover == "Root hover" && line.nodes[0].action == 0 && line.nodes[0].children == 5 &&
          line.nodes[0].depth == 1);
    CHECK(line.nodes[1].kind == Kind::item && line.nodes[1].flags == (kItalic | kUnderline) && line.nodes[1].parent == 0 &&
          line.nodes[1].depth == 2 && line.nodes[1].action == kNoAction);
    CHECK(line.nodes[2].kind == Kind::img && line.nodes[2].text == "info_circle");
    CHECK(line.nodes[3].kind == Kind::key && line.nodes[3].flags == kStrike && line.nodes[3].action == 1);
    CHECK(line.nodes[4].kind == Kind::player && line.nodes[4].colour == 0x0200000Bu);
    CHECK(line.nodes[5].text == " <warn> \\ " && line.nodes[5].children == 1);
    CHECK(line.nodes[6].kind == Kind::entity && line.nodes[6].parent == 5 && line.nodes[6].depth == 3 &&
          line.nodes[6].action == 3);
    CHECK(line.actions[0].kind == ActionKind::run && line.actions[0].value == "/tp 1 2 3");
    CHECK(line.actions[4].kind == ActionKind::callback && line.actions[4].ttl == 600);
    CHECK(line.actions[5].kind == ActionKind::internal && line.actions[5].value == "commands");
    CHECK(flatten(line) == "Welcome Iron Swordkiln.commandsAda <warn> \\ Wolf");

    // ---- padding and trailing bytes ----
    for (int pad = 1; pad <= 3; ++pad) {
        auto p = v;
        p.insert(p.end(), static_cast<size_t>(pad), 0);
        CHECK(dec(p) == Error::none);
    }
    {
        auto p = v;
        p.insert(p.end(), 4, 0);
        CHECK(dec(p) == Error::trailing);
        p = v;
        p.push_back(1);
        CHECK(dec(p) == Error::trailing);
        p = v;
        p.push_back(0);
        p.push_back(7);
        CHECK(dec(p) == Error::trailing);
    }
    // ---- lane chat-rich-server's vector (merge-chat-rich cross-check) ----
    // The bytes Kiln.Chat's encoder writes (managed/tests/Kiln.Api.Tests/ChatLinesProtocolTests.cs VectorHex, also
    // out/chat-rich-server/scripts/vector.py): this decoder must read the line that encoder meant, with 0-3 zero bytes of
    // frame padding and nothing else after it.
    {
        const std::string hex =
            "01000080" "02" "046b696c6e"
            "00" "0141" "0f" "06000002" "0168" "00" "05"
            "01" "0149" "00" "56341201" "00" "01" "00"
            "03" "0150" "00" "00000000" "00" "02" "00"
            "04" "016b" "00" "00000000" "00" "03" "00"
            "05" "0465646974" "00" "00000000" "00" "04" "00"
            "00" "015a" "00" "00000000" "00" "05" "00"
            "06"
            "00" "022f72" "0000"
            "01" "0173" "0000"
            "02" "0163" "0000"
            "03" "0c68747470733a2f2f782e696f" "0000"
            "04" "00" "5802"
            "05" "0662726f777365" "0000";
        std::vector<uint8_t> b;
        for (size_t i = 0; i + 1 < hex.size(); i += 2) b.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
        for (int pad = 0; pad <= 3; ++pad) {
            auto p = b;
            p.insert(p.end(), static_cast<size_t>(pad), 0);
            RichLine s;
            CHECK(dec(p, &s) == Error::none);
            CHECK(s.id == 0x80000001u && s.category == Category::reply && s.owner == "kiln");
            CHECK(s.nodes.size() == 6 && s.actions.size() == 6);
            const Node& r = s.nodes[0];
            CHECK(r.kind == Kind::text && r.text == "A" && r.flags == (kBold | kItalic | kUnderline | kStrike) &&
                  r.colour == 0x02000006u && r.hover == "h" && r.action == 0 && r.children == 5 && r.depth == 1);
            struct Want { Kind kind; const char* text; uint32_t colour; uint8_t action; };
            const Want kids[] = {{Kind::item, "I", 0x01123456u, 1}, {Kind::player, "P", 0, 2}, {Kind::key, "k", 0, 3},
                                 {Kind::img, "edit", 0, 4}, {Kind::text, "Z", 0, 5}};
            for (size_t k = 0; k < 5; ++k) {
                const Node& n = s.nodes[k + 1];
                CHECK(n.kind == kids[k].kind && n.text == kids[k].text && n.flags == 0 && n.colour == kids[k].colour &&
                      n.hover.empty() && n.action == kids[k].action && n.children == 0 && n.parent == 0 && n.depth == 2);
            }
            const Action acts[] = {{ActionKind::run, "/r", 0},  {ActionKind::suggest, "s", 0},
                                   {ActionKind::copy, "c", 0},  {ActionKind::url, "https://x.io", 0},
                                   {ActionKind::callback, "", 600}, {ActionKind::internal, "browse", 0}};
            for (size_t k = 0; k < 6; ++k)
                CHECK(s.actions[k].kind == acts[k].kind && s.actions[k].value == acts[k].value && s.actions[k].ttl == acts[k].ttl);
            CHECK(flatten(s) == "AIPkZ");
        }
        auto p = b;
        p.insert(p.end(), 4, 0);
        CHECK(dec(p) == Error::trailing);
        p = b;
        p.push_back(1);
        CHECK(dec(p) == Error::trailing);
        p = b;
        p.push_back(0);
        p.push_back(7);
        CHECK(dec(p) == Error::trailing);
        CHECK(dec(std::vector<uint8_t>(b.begin(), b.end() - 1)) == Error::truncated);
    }

    // ---- every truncation is refused, nothing crashes ----
    for (size_t n = 0; n < v.size(); ++n) {
        RichLine out;
        out.id = 7;
        CHECK(decode(v.data(), n, &out) != Error::none);
        CHECK(out.id == 0 && out.nodes.empty());  // left cleared
    }
    // ---- random corruption: decoded or refused, never a crash (ASan/UBSan) ----
    {
        std::mt19937 rng(44);
        for (int i = 0; i < 20000; ++i) {
            auto p = v;
            const int flips = 1 + static_cast<int>(rng() % 4);
            for (int k = 0; k < flips; ++k) p[rng() % p.size()] = static_cast<uint8_t>(rng());
            RichLine out;
            const Error e = decode(p.data(), p.size(), &out);
            if (e == Error::none) {
                CHECK(!out.nodes.empty() && out.nodes.size() <= kMaxNodes && (out.id & kIdBit));
                for (const auto& n : out.nodes) CHECK(strict_text(n.text) && strict_text(n.hover) && n.depth <= kMaxDepth);
            }
        }
    }

    // ---- header rules ----
    {
        auto p = v;
        p[3] = 0x00;  // id 0x00000001: no Kiln bit
        CHECK(dec(p) == Error::bad_id);
        p = v;
        p[4] = 5;  // category
        CHECK(dec(p) == Error::bad_category);
        CHECK(dec(one("x")) == Error::none);
        W w;
        w.u32(0x80000003u).u8(0).str(std::string(65, 'm'));
        w.node(0, "x", 0, 0, "", kNoAction, 0).u8(0);
        CHECK(dec(w.b) == Error::bad_string);  // owner over 64 bytes
        W ok;
        ok.u32(0x80000003u).u8(0).str(std::string(64, 'm'));
        ok.node(0, "x", 0, 0, "", kNoAction, 0).u8(0);
        CHECK(dec(ok.b) == Error::none);
    }
    // Canonical varuint lengths/counts only, as NetWriter writes them. An overflowing count must not wrap to zero.
    {
        auto p = one("x");
        p[5] |= 0x80;  // owner length 3 written as 0x83 0x00
        p.insert(p.begin() + 6, 0);
        CHECK(dec(p) == Error::bad_varint);
        p = one("x");
        p.insert(p.end() - 2, 0x80);  // child count 0 written as 0x80 0x00
        CHECK(dec(p) == Error::bad_varint);
        p = one("x");
        p.erase(p.end() - 2);  // child count 2^64, not zero
        p.insert(p.end() - 1, 9, 0x80);
        p.insert(p.end() - 1, 0x02);
        CHECK(dec(p) == Error::bad_varint);
    }
    // ---- component rules ----
    CHECK(dec(one(std::string(1024, 'a'))) == Error::none);
    CHECK(dec(one(std::string(1025, 'a'))) == Error::bad_string);
    CHECK(dec(one("x", 0x20)) == Error::bad_flags);
    CHECK(dec(one("x", kBold | kItalic | kUnderline | kStrike)) == Error::none);
    CHECK(dec(one("x", 0, 0x03000000u)) == Error::bad_colour);
    CHECK(dec(one("x", 0, 0x02000010u)) == Error::bad_colour);   // palette index 16
    CHECK(dec(one("x", 0, 0x0200000Fu)) == Error::none);
    CHECK(dec(one("x", 0, 0x00123456u)) == Error::bad_colour);   // no tag but not 0
    CHECK(dec(one("x", 0, 0, std::string(512, 'h'))) == Error::none);
    CHECK(dec(one("x", 0, 0, std::string(513, 'h'))) == Error::bad_string);
    CHECK(dec(one("x", 0, 0, "", 0, 1)) == Error::none);
    CHECK(dec(one("x", 0, 0, "", 1, 1)) == Error::bad_action);   // action index >= count
    {
        W w;  // unknown kind
        w.u32(0x80000003u).u8(0).str("m").node(6, "x", 0, 0, "", kNoAction, 0).u8(0);
        CHECK(dec(w.b) == Error::bad_kind);
    }
    {
        // hover as a node index (flags 0x10): accepted while in range (the server writes strings; WIRE-DECISIONS (a))
        W w;
        w.u32(0x80000003u).u8(0).str("m");
        w.u8(0).str("x").u8(kHoverIndex).u32(0).u16(1).u8(kNoAction).var(1);
        w.node(0, "hover", 0, 0, "", kNoAction, 0).u8(0);
        RichLine out;
        CHECK(dec(w.b, &out) == Error::none && out.nodes[0].hover_node == 1 && out.nodes[0].hover.empty());
        W bad;
        bad.u32(0x80000003u).u8(0).str("m");
        bad.u8(0).str("x").u8(kHoverIndex).u32(0).u16(2).u8(kNoAction).var(1);
        bad.node(0, "hover", 0, 0, "", kNoAction, 0).u8(0);
        CHECK(dec(bad.b) == Error::bad_hover);
        W long_hover;
        long_hover.u32(0x80000003u).u8(0).str("m");
        long_hover.u8(0).str(std::string(513, 'x')).u8(kHoverIndex).u32(0).u16(0).u8(kNoAction).var(0).u8(0);
        CHECK(dec(long_hover.b) == Error::bad_hover);  // index form cannot bypass the hover text cap
    }
    // ---- action rules ----
    auto with_action = [](uint8_t kind, size_t len) {
        W w;
        w.u32(0x80000004u).u8(0).str("m").node(0, "x", 0, 0, "", 0, 0).u8(1).action(kind, std::string(len, 'v'), 0);
        return w.b;
    };
    CHECK(dec(with_action(0, 256)) == Error::none && dec(with_action(0, 257)) == Error::bad_action);
    CHECK(dec(with_action(1, 1024)) == Error::none && dec(with_action(1, 1025)) == Error::bad_action);
    CHECK(dec(with_action(2, 4096)) == Error::none && dec(with_action(2, 4097)) == Error::bad_action);
    CHECK(dec(with_action(3, 2048)) == Error::none && dec(with_action(3, 2049)) == Error::bad_action);
    CHECK(dec(with_action(6, 1)) == Error::bad_action);
    for (uint8_t kind = 0; kind < 6; ++kind) CHECK(dec(with_action(kind, 0)) == Error::none);
    CHECK(dec(one("x", 0, 0, "", kNoAction, 16)) == Error::none);
    CHECK(dec(one("x", 0, 0, "", kNoAction, 17)) == Error::too_many_actions);

    // ---- strict UTF-8 ----
    CHECK(dec(one("caf\xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x98\x80")) == Error::none);
    for (const char* bad : {"a\nb", "a\tb", "a\x7f", "\xC0\xAF", "\xC1\x81", "\xE0\x80\xAF", "\xED\xA0\x80",
                            "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xC2\x85", "\xC2\x9F", "\x80", "\xE6\x97", "\xFF"})
        CHECK(dec(one(bad)) == Error::bad_string);
    CHECK(dec(one("\xC2\xA0")) == Error::none);  // U+00A0, the first after C1

    // ---- depth, nodes, text ----
    auto chain = [](int depth) {
        W w;
        w.u32(0x80000005u).u8(0).str("m");
        for (int d = 1; d <= depth; ++d) w.node(0, "d", 0, 0, "", kNoAction, d < depth ? 1 : 0);
        w.u8(0);
        return w.b;
    };
    CHECK(dec(chain(8)) == Error::none);
    CHECK(dec(chain(9)) == Error::too_deep);
    auto wide = [](int children) {
        W w;
        w.u32(0x80000006u).u8(0).str("m").node(0, "r", 0, 0, "", kNoAction, static_cast<uint64_t>(children));
        for (int i = 0; i < children; ++i) w.node(0, "c", 0, 0, "", kNoAction, 0);
        w.u8(0);
        return w.b;
    };
    CHECK(dec(wide(255)) == Error::none);   // 256 nodes
    CHECK(dec(wide(256)) == Error::too_many_nodes);
    {
        W w;  // a child count far past the cap is refused before any allocation
        w.u32(0x80000006u).u8(0).str("m").node(0, "r", 0, 0, "", kNoAction, 1ull << 40);
        CHECK(dec(w.b) == Error::too_many_nodes);
    }
    {
        W w;  // 4 x 1024 bytes of text is the cap; one more byte is over
        w.u32(0x80000007u).u8(0).str("m").node(0, std::string(1024, 'a'), 0, 0, "", kNoAction, 3);
        for (int i = 0; i < 3; ++i) w.node(0, std::string(1024, 'b'), 0, 0, "", kNoAction, 0);
        w.u8(0);
        CHECK(dec(w.b) == Error::none);
        W over;
        over.u32(0x80000007u).u8(0).str("m").node(0, std::string(1024, 'a'), 0, 0, "", kNoAction, 4);
        for (int i = 0; i < 3; ++i) over.node(0, std::string(1024, 'b'), 0, 0, "", kNoAction, 0);
        over.node(0, "c", 0, 0, "", kNoAction, 0);
        over.u8(0);
        CHECK(dec(over.b) == Error::too_much_text);
    }
    {
        std::vector<uint8_t> big(kMaxMessageBytes + 1, 0);
        CHECK(dec(big) == Error::too_big);
        W w;  // varint over 64 bits
        w.u32(0x80000008u).u8(0);
        for (int i = 0; i < 10; ++i) w.u8(0x80);
        w.u8(1);
        CHECK(dec(w.b) == Error::bad_varint);
    }
    CHECK(decode(nullptr, 0, &line) == Error::truncated);
    std::printf("chat_rich_wire_test: %d checks passed\nvector %s\n", g_checks, chat_rich_test::hex(v).c_str());
    return 0;
}
