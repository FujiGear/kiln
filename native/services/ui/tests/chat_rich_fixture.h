// SPDX-License-Identifier: MIT
// Test-only writer of kiln:chatlines RichLine bodies (chat_rich_wire.h's format, as Kiln.Network's NetWriter writes it:
// little-endian, varuint-counted UTF-8 strings), and the shared test vector: one RichLine with every field set, whose
// bytes lane chat-rich-server's encoder must produce too (out/chat-design/WIRE-DECISIONS.md).
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace chat_rich_test {

struct W {
    std::vector<uint8_t> b;
    W& u8(uint8_t v) { b.push_back(v); return *this; }
    W& u16(uint16_t v) { u8(static_cast<uint8_t>(v)); return u8(static_cast<uint8_t>(v >> 8)); }
    W& u32(uint32_t v) { u16(static_cast<uint16_t>(v)); return u16(static_cast<uint16_t>(v >> 16)); }
    W& var(uint64_t v) {
        while (v >= 0x80) { u8(static_cast<uint8_t>(v | 0x80)); v >>= 7; }
        return u8(static_cast<uint8_t>(v));
    }
    W& str(std::string_view s) {
        var(s.size());
        b.insert(b.end(), s.begin(), s.end());
        return *this;
    }
    // A component: kind, text, flags, colour, hover (string), action, child count (children follow, written by the caller).
    W& node(uint8_t kind, std::string_view text, uint8_t flags, uint32_t colour, std::string_view hover, uint8_t action,
            uint64_t children) {
        return u8(kind).str(text).u8(flags).u32(colour).str(hover).u8(action).var(children);
    }
    W& action(uint8_t kind, std::string_view value, uint16_t ttl) { return u8(kind).str(value).u16(ttl); }
};

// The shared vector. Root "Welcome " (bold, exact #FF8800, hover, run action), children: an item name (italic,
// underline, palette gold, hover), an image (info_circle), a key binding (strike, inherit colour, suggest action), a
// player name (palette aqua, copy action) and a text with one child of its own (palette red; the child: green, url
// action); six actions, one of every kind (callback with ttl 600).
inline std::vector<uint8_t> every_field() {
    W w;
    w.u32(0x80000001u).u8(2).str("kiln.chat");
    w.node(0, "Welcome ", 0x01, 0x01FF8800u, "Root hover", 0, 5);
    w.node(1, "Iron Sword", 0x02 | 0x04, 0x02000006u, "An item", 0xFF, 0);
    w.node(5, "info_circle", 0, 0, "", 0xFF, 0);
    w.node(4, "kiln.commands", 0x08, 0, "", 1, 0);
    w.node(3, "Ada", 0, 0x0200000Bu, "A player", 2, 0);
    w.node(0, " <warn> \\ ", 0, 0x0200000Cu, "", 0xFF, 1);
    w.node(2, "Wolf", 0, 0x0100AA00u, "", 3, 0);
    w.u8(6);
    w.action(0, "/tp 1 2 3", 0);
    w.action(1, "/home ", 0);
    w.action(2, "1 2 3", 0);
    w.action(3, "https://frostdev.io/kiln", 0);
    w.action(4, "Teleport", 600);
    w.action(5, "commands", 0);
    return w.b;
}

inline std::string hex(const std::vector<uint8_t>& b) {
    std::string s;
    char t[3];
    for (uint8_t c : b) {
        std::snprintf(t, sizeof t, "%02x", c);
        s += t;
    }
    return s;
}

}  // namespace chat_rich_test
