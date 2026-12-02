// SPDX-License-Identifier: MIT
// What kiln.ui's two rich-line mid hooks do inside the game's chat line renderer (GitHub #44 phase 2; sigdb
// client.d/chatui-rich.json; out/chat-design/DESIGN.md 4.1). Pure over a memory interface: chat_rich.cpp passes guarded
// reads and writes of game memory (SEH), the host tests a fake frame. No game value is written here: every offset and bit
// comes from the build (Layout, filled from sigdb at install).
//
// LineRender(ui, line, age, ...) escapes the line's name and text with LineEscape(&result, &str), each result
// {u8 error; ...; GameText}, then builds its text object with NativeTextLine(&object, &text, style, mode) and draws it.
//  - At LineTextEscapeReturn (right after the text's escape): rbx is the line, rax the escape's result (LineEscape returns
//    its out pointer), rbp LineRender's frame. A Kiln line (tag1 0, tag2 with the Kiln bit, in the cache) gets Kiln's
//    markup as the result's text, error 0. Every other line: nothing is touched.
//  - At LineTextReturn (right after the main NativeTextLine): rax is the text object (NativeTextLine returns it), at
//    rbp + lr.textobj. The same LineRender call's Kiln line with a root colour gets that colour on the object, as the
//    game's main menu footer colours its line: colour word (alpha kept: LineRender fades through the node), the
//    colour flag in the flags word, the colour bit.
// The escape hook leaves the line in a Handoff (UI thread) for the second; the second acts only on the same frame and
// line (rbp, rbx), once.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "chat_rich_wire.h"

namespace kui::chat_rich {

struct Mem {
    virtual bool read(uintptr_t at, void* out, size_t n) const = 0;
    virtual bool write(uintptr_t at, const void* in, size_t n) const = 0;
    virtual ~Mem() = default;
};

// Sanity bounds for captured layout values (a capture gone wrong), not the values themselves.
inline constexpr int64_t kFieldLimit = 4096;   // an offset inside the line or the text object
inline constexpr int64_t kFrameLimit = 65536;  // a slot of LineRender's frame
inline constexpr int64_t kResultLimit = 64;    // the GameText inside LineEscape's result

struct Layout {
    uint32_t tag1 = 0, tag2 = 0;        // the line: chatui/line.tag1, line.tag2
    int32_t text_result = 0;            // rbp + text_result: the text escape's result (chatui/lr.text_result, a signed byte)
    uint32_t result_text = 0;           // its GameText (lr.text_result_text - lr.text_result)
    int32_t textobj = 0;                // rbp + textobj: the main text object (chatui/lr.textobj)
    uint32_t color = 0, flags = 0, bits = 0;  // in the object (ui/footer.text_color / text_flags / text_bits - footer.text)
    uint16_t color_flag = 0;            // chatui/textobj.color_flag
    uint8_t color_bit = 0;              // chatui/textobj.color_bit
};

inline int32_t signed_byte(int64_t v) { return static_cast<int8_t>(static_cast<uint8_t>(v)); }

// chat.ui.rich's layout from its captures; false: a capture is out of any sane range (the feature stays off).
inline bool layout_rich(int64_t tag1, int64_t tag2, int64_t text_result, int64_t text_result_text, Layout* l) {
    if (tag1 <= 0 || tag1 + 4 > kFieldLimit || tag2 <= 0 || tag2 + 4 > kFieldLimit || tag1 == tag2) return false;
    if (text_result < 0 || text_result > 255 || text_result_text < 0 || text_result_text > 255) return false;
    const int32_t r = signed_byte(text_result), t = signed_byte(text_result_text);
    if (t - r <= 0 || t - r + 24 > kResultLimit) return false;
    l->tag1 = static_cast<uint32_t>(tag1);
    l->tag2 = static_cast<uint32_t>(tag2);
    l->text_result = r;
    l->result_text = static_cast<uint32_t>(t - r);
    return true;
}

// chat.ui.linecolor's layout; false: out of range (line colours stay off).
inline bool layout_colour(int64_t textobj, int64_t text, int64_t color, int64_t flags, int64_t bits, int64_t color_flag,
                          int64_t color_bit, Layout* l) {
    if (textobj <= 0 || textobj >= kFrameLimit) return false;
    const int64_t c = color - text, f = flags - text, b = bits - text;
    if (c < 0 || c + 4 > kFieldLimit || f < 0 || f + 2 > kFieldLimit || b < 0 || b + 1 > kFieldLimit) return false;
    if (color_flag <= 0 || color_flag > 65535 || color_bit <= 0 || color_bit > 255) return false;
    l->textobj = static_cast<int32_t>(textobj);
    l->color = static_cast<uint32_t>(c);
    l->flags = static_cast<uint32_t>(f);
    l->bits = static_cast<uint32_t>(b);
    l->color_flag = static_cast<uint16_t>(color_flag);
    l->color_bit = static_cast<uint8_t>(color_bit);
    return true;
}

// The game's string view for a UI text: UTF-8 bytes, their count, their hash (text_hash).
struct GameText {
    const char* data;
    uint64_t length;
    uint64_t hash;
};

enum class Seen { other, kiln, fault };

// At LineTextEscapeReturn: is `line` (rbx) a Kiln line? tag1 0 (no loca tag: the game draws the text alone) and tag2 a
// Kiln id.
inline Seen line_ids(const Mem& m, const Layout& l, uintptr_t line, uint32_t* tag2) {
    uint32_t t1 = 0, t2 = 0;
    if (!m.read(line + l.tag1, &t1, sizeof t1) || !m.read(line + l.tag2, &t2, sizeof t2)) return Seen::fault;
    *tag2 = t2;
    return t1 == 0 && (t2 & kIdBit) ? Seen::kiln : Seen::other;
}

enum class Put { done, frame, fault };

// The text escape's result (rax) gets `text` (it must live until the game drew the line: Pins). `frame`: rax is not
// where the build says LineRender keeps that result (nothing written; the caller turns rich lines off).
inline Put substitute(const Mem& m, const Layout& l, uintptr_t rbp, uintptr_t rax, const char* text, size_t len,
                      uint64_t hash) {
    if (rax != rbp + static_cast<uintptr_t>(static_cast<intptr_t>(l.text_result))) return Put::frame;
    const GameText t{text, len, hash};
    const uint8_t ok = 0;
    if (!m.write(rax + l.result_text, &t, sizeof t) || !m.write(rax, &ok, sizeof ok)) return Put::fault;
    return Put::done;
}

// keen::Color (A B G R from the high byte down; look_palette.h from_keen) with `rgb` and the alpha of `was`.
inline uint32_t keen_colour(uint32_t was, uint32_t rgb) {
    const uint32_t r = rgb >> 16 & 255u, g = rgb >> 8 & 255u, b = rgb & 255u;
    return (was >> 24 << 24) | (b << 16) | (g << 8) | r;
}

// The text object (rax, at rbp + textobj) gets `rgb` as its colour.
inline Put colour(const Mem& m, const Layout& l, uintptr_t rbp, uintptr_t rax, uint32_t rgb) {
    const uintptr_t obj = rbp + static_cast<uintptr_t>(static_cast<intptr_t>(l.textobj));
    if (rax != obj) return Put::frame;
    uint32_t c = 0;
    uint16_t f = 0;
    uint8_t b = 0;
    if (!m.read(obj + l.color, &c, sizeof c) || !m.read(obj + l.flags, &f, sizeof f) || !m.read(obj + l.bits, &b, sizeof b))
        return Put::fault;
    c = keen_colour(c, rgb);
    f = static_cast<uint16_t>(f | l.color_flag);
    b = static_cast<uint8_t>(b | l.color_bit);
    if (!m.write(obj + l.color, &c, sizeof c) || !m.write(obj + l.flags, &f, sizeof f) || !m.write(obj + l.bits, &b, sizeof b))
        return Put::fault;
    return Put::done;
}

// UI thread: what the escape hook saw, for the colour hook of the same LineRender call.
struct Handoff {
    bool valid = false;
    uintptr_t rbp = 0, line = 0;
    bool colour = false;
    uint32_t rgb = 0;
};

// The colour hook's check: the same frame and line as the escape hook's, once.
inline bool take(Handoff& h, uintptr_t rbp, uintptr_t line, uint32_t* rgb) {
    const bool mine = h.valid && h.rbp == rbp && h.line == line && h.colour;
    if (mine) *rgb = h.rgb;
    h = Handoff{};
    return mine;
}

// A {pointer, length} string view of the build's tables (the tag parser compares the first 16 bytes of an entry).
struct View {
    uint64_t ptr = 0, len = 0;
};

// Reads `count` entries of `stride` bytes at `table`, each a view at +0 and, when `second` is not 0, one at +second;
// fn(first, second) for each entry whose views are short printable ASCII strings inside [lo, hi) (the exe's image; an
// absent second view is empty). Returns the entries read.
template <class Fn>
size_t read_table(const Mem& m, uintptr_t table, uint64_t count, uint64_t stride, uint64_t second, uintptr_t lo,
                  uintptr_t hi, Fn&& fn) {
    constexpr uint64_t kMaxEntries = 64, kMaxString = 128, kMaxStride = 256;
    if (!table || count == 0 || count > kMaxEntries || stride < sizeof(View) || stride > kMaxStride ||
        (second && (second < sizeof(View) || stride < second + sizeof(View))))
        return 0;
    size_t n = 0;
    for (uint64_t i = 0; i < count; ++i) {
        View a, b;
        if (!m.read(table + i * stride, &a, sizeof a)) return n;
        if (second && !m.read(table + i * stride + second, &b, sizeof b)) return n;
        char sa[kMaxString], sb[kMaxString];
        auto text = [&](const View& v, char* out) {
            if (v.len == 0 || v.len > kMaxString || v.ptr < lo || v.ptr > hi || v.len > hi - v.ptr) return false;
            if (!m.read(static_cast<uintptr_t>(v.ptr), out, static_cast<size_t>(v.len))) return false;
            for (uint64_t k = 0; k < v.len; ++k)
                if (out[k] < '!' || out[k] > '~') return false;
            return true;
        };
        if (!text(a, sa) || (second && !text(b, sb))) continue;
        fn(std::string_view(sa, static_cast<size_t>(a.len)),
           second ? std::string_view(sb, static_cast<size_t>(b.len)) : std::string_view{});
        ++n;
    }
    return n;
}

}  // namespace kui::chat_rich
