// SPDX-License-Identifier: MIT
// kiln:chatlines v1, message 2 RichLine (S->C), as the client reads it: GitHub #44 phase 2 (out/chat-design/DESIGN.md
// section 7, out/chat-design/WIRE-DECISIONS.md). Pure and header-only: no game memory, no Windows. kiln.ui's rich chat
// lines (chat_rich.cpp) decode every body here before anything of it reaches the game's text renderer; the managed side
// hands the bytes through unchanged (the message's bytes after its id).
//
//   RichLine  := u32 id (bit 31 set) | u8 category (< 5) | str owner (<= 64 B) | Component root | u8 actions (<= 16) | Action*
//   Component := u8 kind (< 6) | str text (<= 1024 B) | u8 flags | u32 colour | hover | u8 action (0xFF none) |
//                varuint child count | Component*
//   hover     := flags & HoverIndex ? u16 node index (pre-order) : str (<= 512 B, plain, empty = none)
//   Action    := u8 kind (< 6) | str value (per-kind cap) | u16 ttl seconds (always written; 0 unless a callback)
//   str       := varuint byte count | UTF-8 (strict: no overlong, no surrogate, no control character C0, DEL or C1)
// Little-endian. Message caps: 16 KiB, depth 8, 256 nodes, 4 KiB of component text (hover not counted). The whole message
// is refused on any cap, malformed UTF-8 or trailing bytes; up to 3 trailing zero bytes (the game transport's frame
// padding) are accepted.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kui::chat_rich {

// Kiln's own protocol limits (DESIGN 7), not game values.
inline constexpr size_t kMaxMessageBytes = 16 * 1024;
inline constexpr size_t kMaxDepth = 8;
inline constexpr size_t kMaxNodes = 256;
inline constexpr size_t kMaxTextBytes = 4 * 1024;      // all components' text together
inline constexpr size_t kMaxNodeTextBytes = 1024;
inline constexpr size_t kMaxHoverBytes = 512;
inline constexpr size_t kMaxOwnerBytes = 64;
inline constexpr size_t kMaxActions = 16;
inline constexpr size_t kMaxPaddingBytes = 3;
inline constexpr uint32_t kIdBit = 1u << 31;            // every Kiln line id has it (the line's tag2)

enum class Kind : uint8_t { text = 0, item = 1, entity = 2, player = 3, key = 4, img = 5 };
enum class Category : uint8_t { system = 0, mod = 1, reply = 2, player = 3, whisper = 4 };
enum class ActionKind : uint8_t { run = 0, suggest = 1, copy = 2, url = 3, callback = 4, internal = 5 };

// Component flags.
inline constexpr uint8_t kBold = 1u << 0, kItalic = 1u << 1, kUnderline = 1u << 2, kStrike = 1u << 3;
inline constexpr uint8_t kHoverIndex = 1u << 4;
inline constexpr uint8_t kKnownFlags = kBold | kItalic | kUnderline | kStrike | kHoverIndex;
inline constexpr uint8_t kNoAction = 255;

// Component colour: 0 inherit; tag 1 in the top byte = exact 0xRRGGBB in the low 24 bits; tag 2 = palette index (< 16).
inline constexpr uint32_t kColourTagShift = 24;
inline constexpr uint32_t kColourExact = 1, kColourPalette = 2;
inline constexpr uint32_t kPaletteSize = 16;
inline constexpr uint32_t kRgbMask = (1u << kColourTagShift) - 1;

struct Node {
    Kind kind = Kind::text;
    uint8_t flags = 0;
    uint32_t colour = 0;
    std::string text;
    std::string hover;            // plain hover text (no kHoverIndex)
    uint16_t hover_node = 0;      // with kHoverIndex: a node index
    uint8_t action = kNoAction;
    uint16_t parent = 0;          // the root's parent is itself (0)
    uint8_t depth = 1;            // the root is 1
    uint16_t children = 0;
};

struct Action {
    ActionKind kind = ActionKind::run;
    std::string value;
    uint16_t ttl = 0;
};

struct RichLine {
    uint32_t id = 0;
    Category category = Category::system;
    std::string owner;
    std::vector<Node> nodes;      // pre-order: nodes[0] is the root, a node's children follow it
    std::vector<Action> actions;
};

enum class Error : uint8_t {
    none = 0, too_big, truncated, bad_id, bad_category, bad_string, bad_kind, bad_flags, bad_colour, bad_hover,
    bad_action, too_deep, too_many_nodes, too_much_text, too_many_actions, trailing, bad_varint,
};

inline const char* error_name(Error e) {
    switch (e) {
        case Error::none: return "none";
        case Error::too_big: return "message over 16 KiB";
        case Error::truncated: return "truncated";
        case Error::bad_id: return "id without the Kiln bit";
        case Error::bad_category: return "unknown category";
        case Error::bad_string: return "string over its cap or not strict UTF-8";
        case Error::bad_kind: return "unknown component kind";
        case Error::bad_flags: return "unknown component flags";
        case Error::bad_colour: return "unknown colour";
        case Error::bad_hover: return "hover index out of range";
        case Error::bad_action: return "action out of range or over its cap";
        case Error::too_deep: return "deeper than 8";
        case Error::too_many_nodes: return "more than 256 components";
        case Error::too_much_text: return "more than 4 KiB of text";
        case Error::too_many_actions: return "more than 16 actions";
        case Error::trailing: return "trailing bytes";
        case Error::bad_varint: return "bad varint";
    }
    return "?";
}

// Strict UTF-8 for chat: well-formed scalars only, and no control character (C0, DEL, C1) anywhere.
inline bool strict_text(std::string_view s) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const auto c = static_cast<uint8_t>(s[i]);
        if (c < 0x20 || c == 0x7f) return false;
        if (c < 0x80) { ++i; continue; }
        size_t len = 0;
        uint32_t cp = 0;
        if (c >= 0xc2 && c <= 0xdf) len = 2, cp = c & 0x1fu;
        else if (c >= 0xe0 && c <= 0xef) len = 3, cp = c & 0x0fu;
        else if (c >= 0xf0 && c <= 0xf4) len = 4, cp = c & 0x07u;
        else return false;
        if (len > n - i) return false;
        for (size_t k = 1; k < len; ++k) {
            const auto b = static_cast<uint8_t>(s[i + k]);
            if ((b & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (b & 0x3fu);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10ffff)) ||
            (cp >= 0xd800 && cp <= 0xdfff) || (cp >= 0x80 && cp <= 0x9f))
            return false;
        i += len;
    }
    return true;
}

// Same readable fallback as ChatText.KeyFallback: the last dotted segment, ASCII title-cased, with word separators.
inline std::string key_fallback(std::string_view id) {
    const size_t dot = id.rfind('.');
    if (dot != std::string_view::npos) id.remove_prefix(dot + 1);
    std::string out;
    bool word = true;
    for (char c : id) {
        if (c == '_' || c == '-' || c == ' ') {
            if (!out.empty() && out.back() != ' ') out += ' ';
            word = true;
            continue;
        }
        if (word && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        else if (!word && c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        out += c;
        word = false;
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "Key" : out;
}

inline size_t action_cap(ActionKind k) {
    switch (k) {
        case ActionKind::run: return 256;
        case ActionKind::suggest: return 1024;
        case ActionKind::copy: return 4096;
        case ActionKind::url: return 2048;
        case ActionKind::callback: return 256;
        case ActionKind::internal: return 256;
    }
    return 0;
}

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    size_t left() const { return n_ - at_; }
    const uint8_t* here() const { return p_ + at_; }
    bool u8(uint8_t* v) {
        if (left() < 1) return false;
        *v = p_[at_++];
        return true;
    }
    bool u16(uint16_t* v) {
        if (left() < 2) return false;
        *v = static_cast<uint16_t>(p_[at_] | (p_[at_ + 1] << 8));
        at_ += 2;
        return true;
    }
    bool u32(uint32_t* v) {
        if (left() < 4) return false;
        *v = static_cast<uint32_t>(p_[at_]) | (static_cast<uint32_t>(p_[at_ + 1]) << 8) |
             (static_cast<uint32_t>(p_[at_ + 2]) << 16) | (static_cast<uint32_t>(p_[at_ + 3]) << 24);
        at_ += 4;
        return true;
    }
    // Unsigned LEB128 (NetWriter.VarUInt); false: truncated or longer than 64 bits (*bad set).
    bool varuint(uint64_t* v, bool* bad) {
        uint64_t out = 0;
        for (unsigned shift = 0; shift < 64; shift += 7) {
            uint8_t b = 0;
            if (!u8(&b)) return false;
            // NetWriter emits canonical LEB128. Refuse overlong forms and bits beyond uint64_t before shifting.
            if ((shift == 63 && (b & 0x7e)) || (shift && b == 0)) {
                *bad = true;
                return false;
            }
            out |= static_cast<uint64_t>(b & 0x7f) << shift;
            if (!(b & 0x80)) {
                *v = out;
                return true;
            }
        }
        *bad = true;
        return false;
    }
    bool skip(size_t k) {
        if (left() < k) return false;
        at_ += k;
        return true;
    }

private:
    const uint8_t* p_;
    size_t n_;
    size_t at_ = 0;
};

namespace detail {

inline Error str(Reader& r, size_t cap, std::string* out) {
    uint64_t n = 0;
    bool bad = false;
    if (!r.varuint(&n, &bad)) return bad ? Error::bad_varint : Error::truncated;
    if (n > cap) return Error::bad_string;
    if (n > r.left()) return Error::truncated;
    out->assign(r.here(), r.here() + n);  // Kiln's own message bytes (no game memory)
    r.skip(static_cast<size_t>(n));
    return strict_text(*out) ? Error::none : Error::bad_string;
}

inline bool colour_ok(uint32_t c) {
    if (c == 0) return true;
    const uint32_t tag = c >> kColourTagShift;
    if (tag == kColourExact) return true;
    if (tag == kColourPalette) return (c & kRgbMask) < kPaletteSize;
    return false;
}

struct State {
    RichLine* line;
    size_t text = 0;
};

inline Error component(Reader& r, State& st, uint16_t parent, uint8_t depth) {
    if (depth > kMaxDepth) return Error::too_deep;
    if (st.line->nodes.size() >= kMaxNodes) return Error::too_many_nodes;
    const size_t index = st.line->nodes.size();
    st.line->nodes.emplace_back();
    Node n;
    uint8_t kind = 0;
    if (!r.u8(&kind)) return Error::truncated;
    if (kind > static_cast<uint8_t>(Kind::img)) return Error::bad_kind;
    n.kind = static_cast<Kind>(kind);
    if (Error e = str(r, kMaxNodeTextBytes, &n.text); e != Error::none) return e;
    st.text += n.text.size();
    if (st.text > kMaxTextBytes) return Error::too_much_text;
    if (!r.u8(&n.flags)) return Error::truncated;
    if (n.flags & ~kKnownFlags) return Error::bad_flags;
    if (!r.u32(&n.colour)) return Error::truncated;
    if (!colour_ok(n.colour)) return Error::bad_colour;
    if (n.flags & kHoverIndex) {
        if (!r.u16(&n.hover_node)) return Error::truncated;
    } else if (Error e = str(r, kMaxHoverBytes, &n.hover); e != Error::none) {
        return e;
    }
    if (!r.u8(&n.action)) return Error::truncated;
    uint64_t count = 0;
    bool bad = false;
    if (!r.varuint(&count, &bad)) return bad ? Error::bad_varint : Error::truncated;
    if (count > kMaxNodes) return Error::too_many_nodes;
    n.parent = static_cast<uint16_t>(parent);
    n.depth = depth;
    n.children = static_cast<uint16_t>(count);
    st.line->nodes[index] = std::move(n);
    for (uint64_t i = 0; i < count; ++i)
        if (Error e = component(r, st, static_cast<uint16_t>(index), static_cast<uint8_t>(depth + 1)); e != Error::none)
            return e;
    return Error::none;
}

}  // namespace detail

// One RichLine body (the bytes after the channel's message id). On any error *out is left cleared.
inline Error decode(const uint8_t* data, size_t len, RichLine* out) {
    *out = RichLine{};
    if (!data && len) return Error::truncated;
    if (len > kMaxMessageBytes) return Error::too_big;
    Reader r(data, len);
    RichLine line;
    auto fail = [&](Error e) {
        *out = RichLine{};
        return e;
    };
    if (!r.u32(&line.id)) return fail(Error::truncated);
    if (!(line.id & kIdBit)) return fail(Error::bad_id);
    uint8_t category = 0;
    if (!r.u8(&category)) return fail(Error::truncated);
    if (category > static_cast<uint8_t>(Category::whisper)) return fail(Error::bad_category);
    line.category = static_cast<Category>(category);
    if (Error e = detail::str(r, kMaxOwnerBytes, &line.owner); e != Error::none) return fail(e);
    detail::State st{&line};
    if (Error e = detail::component(r, st, 0, 1); e != Error::none) return fail(e);
    uint8_t actions = 0;
    if (!r.u8(&actions)) return fail(Error::truncated);
    if (actions > kMaxActions) return fail(Error::too_many_actions);
    for (uint8_t i = 0; i < actions; ++i) {
        Action a;
        uint8_t kind = 0;
        if (!r.u8(&kind)) return fail(Error::truncated);
        if (kind > static_cast<uint8_t>(ActionKind::internal)) return fail(Error::bad_action);
        a.kind = static_cast<ActionKind>(kind);
        if (Error e = detail::str(r, action_cap(a.kind), &a.value); e != Error::none)
            return fail(e == Error::bad_string ? Error::bad_action : e);
        if (!r.u16(&a.ttl)) return fail(Error::truncated);
        line.actions.push_back(std::move(a));
    }
    if (r.left() > kMaxPaddingBytes) return fail(Error::trailing);
    for (const uint8_t* p = r.here(); p != r.here() + r.left(); ++p)
        if (*p != 0) return fail(Error::trailing);
    for (const Node& n : line.nodes) {
        if (n.action != kNoAction && n.action >= line.actions.size()) return fail(Error::bad_action);
        if (n.flags & kHoverIndex) {
            if (n.hover_node >= line.nodes.size()) return fail(Error::bad_hover);
            // An index denotes the referenced subtree's plain text, not a way around the string hover's byte cap.
            size_t bytes = 0;
            const uint8_t depth = line.nodes[n.hover_node].depth;
            for (size_t i = n.hover_node; i < line.nodes.size(); ++i) {
                const Node& h = line.nodes[i];
                if (i != n.hover_node && h.depth <= depth) break;
                if (h.kind == Kind::key) bytes += key_fallback(h.text).size() + 2;  // [readable binding name]
                else if (h.kind != Kind::img) bytes += h.text.size();
                if (bytes > kMaxHoverBytes) return fail(Error::bad_hover);
            }
        }
    }
    *out = std::move(line);
    return Error::none;
}

// The text a component tree reads as (no styles): the plain fallback's content before the server's 1024-byte cut.
inline std::string flatten(const RichLine& line) {
    std::string s;
    for (const Node& n : line.nodes) {
        if (n.kind == Kind::key) s += '[' + key_fallback(n.text) + ']';
        else if (n.kind != Kind::img) s += n.text;
    }
    return s;
}

}  // namespace kui::chat_rich
