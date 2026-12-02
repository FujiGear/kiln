// SPDX-License-Identifier: MIT
// gate: binder localRender (kiln.ui's own drawing and the game client's window, UI, render and upscaler memory it
// hooks or reads: the client-owned kind localRender, schema/registry/localRender.json (outlines, the overlay, Kiln's
// menu lines; nothing of it reaches another player); DESIGN 8.1 G15)
// kiln.ui's chat colours (GitHub #44 phase 5, owner OK 12-02; out/chat-design/DESIGN.md section 6; sigdb
// client.d/chatui-colors.json). Pure and header-only: no Windows, no game memory of its own (reads and writes go through
// chat_rich::Mem). chat_colors.cpp holds the hooks, the locks and the files.
//
// 1. Ten more named colours. The game's markup knows 16 tag aliases (chatui/MarkupTags); a tag it does not know ends the
//    text there. keen::FbUiCharacterStyles has more coloured styles (kExtensions, looked up by name in kiln.types). The
//    text system registered every style of the keen::FbUiBundle resource's flat style list at UI start under the FNV-1a
//    of its identifier (chatui/UiStylesRegister -> RegisterStyles -> RegisterCharacterStyle), and an alias resolves by
//    the same key (the alias path is the style's identifier: namedStyles/warning/warning). So an extension tag resolves
//    through the game's own lookup once the parser's alias miss answers its identifier:
//     - chatui/MarkupTagMiss: the bare tag `<redText>` missed; rax holds the empty view the miss just loaded, rbx 0. Kiln
//       sets rax/rbx to the identifier's view; the parser goes on exactly as for a found alias (a style token).
//     - chatui/MarkupCloseMiss: the closing tag `</redText>` missed; Kiln sends it to the search's found branch
//       (chatui/MarkupCloseFound: a close token). Kiln's own rich lines close extension spans with </style>, the
//       parser's generic close, and need only the first; a player's name in an extension colour needs both (the game's
//       name format closes with the alias).
//    extend() adds an extension only after checking, on this build's bundle, that its markup resolves styles that way:
//    every builtin alias's path is an identifier of the flat list (and the builtin's own identifier, where the reflection
//    has one, is that path); the extension's identifier is the one entry of the flat list that names its field
//    ("namedStyles/redText/..." for namedStyles.redText), and that entry, when its font is active, has a font (else the
//    game does not register it). A style the text system did not register would leave the closing tag to pop another
//    style.
// 2. Name colours. A server tells its Kiln clients which speakers' names to colour (kiln:chatlines message 5: account
//    hash -> colour). LineRender formats a player's typed line as `<alias>name:</alias> text` with the alias
//    chatNameSelf or chatNameOther as a string view in its frame (chatui/NameStyleReturn, lr.name_style); for a speaker
//    with a colour Kiln puts in the view the build's alias whose style colour is nearest (name_style()), extensions only
//    while both markup hooks are in. Exact RGB is not reachable in the game's markup.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "chat_rich_hooks.h"
#include "chat_rich_markup.h"
#include "chat_rich_wire.h"

namespace kui::chat_colors {

namespace cr = chat_rich;

// The styles of keen::FbUiCharacterStyles that set a colour and have no tag alias (DESIGN 6), by field name: looked up in
// the running build's reflection; a build without one of them simply has one fewer. The tag Kiln emits is the name.
inline constexpr std::string_view kExtensions[] = {
    "redText",          "orangeText",         "greenText",          "hyperlink",            "emoteChatMessage",
    "playerDeathMessage", "playerPingMessage", "sessionInfoMessage", "voiceoverInfoMessage", "secondaryText",
};

// kiln:chatlines message 5 NameColors (S->C), Kiln's own protocol: u16 count (<= kMaxNames), then count x {u64 account
// hash, u32 colour}; colour exact 0x01RRGGBB or palette 0x02000000 | 0..15 (never 0: a speaker without a colour is not
// listed); accounts non-zero and unique; up to 3 zero bytes of the game transport's frame padding. Little-endian.
inline constexpr size_t kMaxNames = 256;
inline constexpr size_t kNameEntryBytes = 12;
inline constexpr size_t kMaxNamesBytes = 2 + kMaxNames * kNameEntryBytes + cr::kMaxPaddingBytes;

using NameMap = std::unordered_map<uint64_t, uint32_t>;  // account hash -> 0xRRGGBB

enum class NamesError : uint32_t { none = 0, short_body, too_many, bad_account, duplicate, bad_colour, trailing };

inline const char* names_error_name(NamesError e) {
    switch (e) {
        case NamesError::none: return "none";
        case NamesError::short_body: return "short_body";
        case NamesError::too_many: return "too_many";
        case NamesError::bad_account: return "bad_account";
        case NamesError::duplicate: return "duplicate";
        case NamesError::bad_colour: return "bad_colour";
        case NamesError::trailing: return "trailing";
    }
    return "unknown";
}

// The whole table or nothing: `out` is cleared first and stays empty on a refusal.
inline NamesError decode_names(const uint8_t* p, size_t n, NameMap* out) {
    out->clear();
    auto le = [&](size_t at, size_t bytes) {
        uint64_t v = 0;
        for (size_t i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[at + i]) << (8 * i);
        return v;
    };
    if (!p || n < 2) return NamesError::short_body;
    const size_t count = static_cast<size_t>(le(0, 2));
    if (count > kMaxNames) return NamesError::too_many;
    const size_t need = 2 + count * kNameEntryBytes;
    if (n < need) return NamesError::short_body;
    if (n - need > cr::kMaxPaddingBytes) return NamesError::trailing;
    for (size_t i = need; i < n; ++i)
        if (p[i] != 0) return NamesError::trailing;
    NameMap m;
    m.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t at = 2 + i * kNameEntryBytes;
        const uint64_t account = le(at, 8);
        const uint32_t colour = static_cast<uint32_t>(le(at + 8, 4));
        uint32_t rgb = 0;
        if (account == 0) return NamesError::bad_account;
        if (!cr::colour_rgb(colour, &rgb)) return NamesError::bad_colour;
        if (!m.emplace(account, rgb).second) return NamesError::duplicate;
    }
    *out = std::move(m);
    return NamesError::none;
}

// ---- the bundle (the worker that reads the style colours, chat_rich.cpp read_colours) ----

// kiln.types' offsets into the keen::FbUiBundle resource by field path ("namedStyles.redText.identifier"); a fake in tests.
struct Fields {
    virtual bool offset(const std::string& path, uint64_t* at) const = 0;
    virtual ~Fields() = default;
};

struct Bundle {
    const uint8_t* bytes = nullptr;
    size_t len = 0;
    const Fields* fields = nullptr;
};

// The flat style list's layout: its count at count_at (sigdb chatui/bundle.styles_count; the BlobArray's s32 offset is the
// 4 bytes before it), entries `stride` apart (sigdb chatui/style.size, which must be kiln.types' keen::UiCharacterStyle
// size), each one's identifier BlobString at `ident` in it.
struct Sheet {
    uint64_t count_at = 0, stride = 0, ident = 0;
};

inline bool u32_at(const Bundle& b, uint64_t at, uint32_t* out) {
    if (!b.bytes || at > b.len || b.len - at < 4) return false;
    std::memcpy(out, b.bytes + at, 4);
    return true;
}

// A BlobString at `at` (s32 offset from its own address, u32 byte count): 1..kMaxPathBytes printable ASCII bytes inside the
// resource.
inline bool blob_string(const Bundle& b, uint64_t at, std::string_view* out) {
    uint32_t rel = 0, n = 0;
    if (!u32_at(b, at, &rel) || !u32_at(b, at + 4, &n) || n == 0 || n > cr::kMaxPathBytes) return false;
    const int64_t start = static_cast<int64_t>(at) + static_cast<int32_t>(rel);
    if (start < 0 || static_cast<uint64_t>(start) > b.len || b.len - static_cast<uint64_t>(start) < n) return false;
    const auto* s = reinterpret_cast<const char*>(b.bytes + start);
    for (uint32_t i = 0; i < n; ++i)
        if (s[i] < '!' || s[i] > '~') return false;
    *out = std::string_view(s, n);
    return true;
}

// Every identifier of the flat list -> its entry's offset (an unreadable one is left out); false: the list does not fit.
using Listed = std::unordered_multimap<std::string_view, uint64_t>;  // keep duplicates: registration must be unambiguous
inline bool sheet_ids(const Bundle& b, const Sheet& s, Listed* out) {
    constexpr uint64_t kMaxStyles = 4096;  // not a game value: a sanity bound on a list of styles
    uint32_t rel = 0, count = 0;
    if (s.count_at < 4 || s.stride == 0 || s.ident + 8 > s.stride || !u32_at(b, s.count_at - 4, &rel) ||
        !u32_at(b, s.count_at, &count) || count == 0 || count > kMaxStyles)
        return false;
    const int64_t first = static_cast<int64_t>(s.count_at - 4) + static_cast<int32_t>(rel);
    if (first < 0 || static_cast<uint64_t>(first) > b.len || (b.len - static_cast<uint64_t>(first)) / s.stride < count)
        return false;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t entry = static_cast<uint64_t>(first) + i * s.stride;
        std::string_view id;
        if (blob_string(b, entry + s.ident, &id)) out->emplace(id, entry);
    }
    return true;
}

struct Alias {
    std::string name;  // the tag Kiln emits (an extension's field name)
    std::string path;  // the style's identifier: what the parser goes on with
};
using Aliases = std::vector<Alias>;

inline const Alias* find(const Aliases& a, std::string_view name) {
    for (const auto& x : a)
        if (x.name == name) return &x;
    return nullptr;
}

// The field a style path names ("namedStyles/redText/redText" -> "namedStyles.redText"), empty when it has no '/'.
inline std::string path_field(std::string_view path) {
    const size_t last = path.rfind('/');
    if (last == std::string_view::npos) return {};
    std::string f(path.substr(0, last));
    for (char& c : f)
        if (c == '/') c = '.';
    return f;
}

// Adds the extension styles the build's markup can resolve (above) to `v` and their aliases to `out`; sets
// v.extensions when any. Their colours are read afterwards like the builtins'. Returns how many; `why` says why none.
inline size_t extend(cr::Vocabulary& v, const Bundle& b, const Sheet& s, Aliases* out, std::string* why) {
    out->clear();
    why->clear();
    if (!b.bytes || !b.fields) return *why = "no bundle", 0;
    Listed listed;
    if (!sheet_ids(b, s, &listed)) return *why = "the bundle's style list is not readable as this build's sigdb says", 0;
    // the builtins: every alias path is a registered identifier; the reflection's identifier, where readable, is it
    std::string container;
    size_t checked = 0;
    for (const cr::Style& st : v.styles) {
        if (st.extension || st.path.empty()) continue;
        if (listed.count(st.path) != 1) return *why = "a builtin style is not unique in the bundle's style list (" + st.tag + ")", 0;
        uint64_t at = 0;
        std::string_view id;
        if (b.fields->offset(st.field + ".identifier", &at) && blob_string(b, at, &id) && id != st.path)
            return *why = "a builtin style's identifier is not its alias path (" + st.tag + ")", 0;
        const size_t dot = st.field.rfind('.');
        const std::string parent = dot == std::string::npos ? std::string() : st.field.substr(0, dot);
        if (parent.empty() || (!container.empty() && parent != container))
            return *why = "the builtin styles are not in one container", 0;
        container = parent;
        ++checked;
    }
    if (!checked) return *why = "no builtin style to check the markup's lookup against", 0;
    for (std::string_view name : kExtensions) {
        bool taken = false;
        for (const cr::Style& st : v.styles) taken |= st.tag == name;
        if (taken || name == v.bold_tag || name == v.italic_tag || !cr::tag_name_ok(name)) continue;
        const std::string field = container + "." + std::string(name);
        uint64_t base = 0, active = 0, font = 0;
        if (!b.fields->offset(field, &base) || !b.fields->offset(field + ".activeProperties.font", &active) ||
            !b.fields->offset(field + ".font", &font) || active < base || font < base || active - base >= s.stride ||
            font - base + 16 > s.stride)
            continue;
        // the one registered identifier that names this field
        std::string_view id;
        uint64_t entry = 0;
        size_t found = 0;
        for (const auto& [lid, at] : listed)
            if (path_field(lid) == field) id = lid, entry = at, ++found;
        if (found != 1 || !cr::path_ok(id)) continue;
        uint64_t rid_at = 0;
        std::string_view rid;
        if (b.fields->offset(field + ".identifier", &rid_at) && blob_string(b, rid_at, &rid) && rid != id) continue;
        // RegisterCharacterStyle refuses a style whose font is active and not set: the registered entry's own bytes
        const uint64_t a = entry + (active - base), f = entry + (font - base);
        if (a >= b.len || f > b.len || b.len - f < 16) continue;
        if (b.bytes[a]) {
            bool set = false;
            for (size_t i = 0; i < 16; ++i) set |= b.bytes[f + i] != 0;
            if (!set) continue;
        }
        if (!cr::add_extension(v, name, id)) continue;
        out->push_back(Alias{std::string(name), std::string(id)});
    }
    v.extensions = !out->empty();
    if (out->empty()) *why = "none of the extra styles is registered on this build";
    return out->size();
}

// ---- the three hooks ----

inline constexpr size_t kMaxNameBytes = cr::kMaxTagBytes;

struct Layout {
    int32_t tag_name = 0;          // rbp + tag_name: the bare tag's name view (sigdb chatui/markup.tag_name, a signed byte)
    int32_t close_name = 0;        // rbp + close_name: the closing tag's name view (chatui/markup.close_name)
    uintptr_t close_found = 0;     // chatui/MarkupCloseFound
    int32_t name_style = 0;        // rbp + name_style: the speaker name's alias view (chatui/lr.name_style)
    uint32_t account = 0;          // line + account: the speaker's account hash (chatui/line.account)
    uintptr_t alias_self = 0, alias_other = 0;  // chatui/NameStyleSelf / NameStyleOther: the two aliases LineRender picks
};

inline bool layout_markup(int64_t tag_name, int64_t close_name, uintptr_t found, Layout* l) {
    if (tag_name < 0 || tag_name > 255 || close_name < 0 || close_name > 255 || !found) return false;
    l->tag_name = cr::signed_byte(tag_name);
    l->close_name = cr::signed_byte(close_name);
    l->close_found = found;
    return true;
}

// lr.name_style_len must be the view's second field (name_style + 8); line.account inside a line.
inline bool layout_names(int64_t name_style, int64_t name_style_len, int64_t account, uintptr_t self, uintptr_t other,
                         Layout* l) {
    if (name_style < 0 || name_style > 255 || name_style_len < 0 || name_style_len > 255) return false;
    if (cr::signed_byte(name_style_len) != cr::signed_byte(name_style) + 8) return false;
    if (account <= 0 || account + 8 > cr::kFieldLimit || !self || !other || self == other) return false;
    l->name_style = cr::signed_byte(name_style);
    l->account = static_cast<uint32_t>(account);
    l->alias_self = self;
    l->alias_other = other;
    return true;
}

enum class Act { pass, done, frame, fault };

// The name view at `at` (the parser's {pointer, length}): a name to look up, or pass (empty, too long), or fault.
inline Act read_name(const cr::Mem& m, uintptr_t at, char (&buf)[kMaxNameBytes], std::string_view* out) {
    cr::View v;
    if (!m.read(at, &v, sizeof v)) return Act::fault;
    if (v.len == 0 || v.len > kMaxNameBytes) return Act::pass;
    if (!m.read(static_cast<uintptr_t>(v.ptr), buf, static_cast<size_t>(v.len))) return Act::fault;
    *out = std::string_view(buf, static_cast<size_t>(v.len));
    return Act::done;
}

inline uintptr_t at(uintptr_t base, int32_t off) { return base + static_cast<uintptr_t>(static_cast<intptr_t>(off)); }

// chatui/MarkupTagMiss: an extension's name -> its identifier's view in rax/rbx. Registers only.
inline Act open_miss(const cr::Mem& m, const Layout& l, const Aliases& a, uintptr_t rbp, uintptr_t* rax, uintptr_t* rbx) {
    if (*rbx != 0) return Act::frame;
    if (a.empty()) return Act::pass;
    char buf[kMaxNameBytes];
    std::string_view name;
    if (const Act r = read_name(m, at(rbp, l.tag_name), buf, &name); r != Act::done) return r;
    const Alias* x = find(a, name);
    if (!x) return Act::pass;
    *rax = reinterpret_cast<uintptr_t>(x->path.data());
    *rbx = x->path.size();
    return Act::done;
}

// chatui/MarkupCloseMiss: an extension's closing tag continues at the found branch. Registers only.
inline Act close_miss(const cr::Mem& m, const Layout& l, const Aliases& a, uintptr_t rbp, uintptr_t* rip) {
    if (a.empty()) return Act::pass;
    char buf[kMaxNameBytes];
    std::string_view name;
    if (const Act r = read_name(m, at(rbp, l.close_name), buf, &name); r != Act::done) return r;
    if (!find(a, name)) return Act::pass;
    *rip = l.close_found;
    return Act::done;
}

// The style a speaker's name is drawn in for `rgb`: v.styles' index, or -1 (the game's own name style stays). The
// nearest colour as for rich spans (no bold fallback); extension styles only with `extensions` (both markup hooks in).
inline int name_style(const cr::Vocabulary& v, uint32_t rgb, bool extensions) {
    return cr::nearest(v, rgb, v.extensions && extensions);
}

// chatui/NameStyleReturn (rbx the line): the speaker's colour as the build's nearest alias in the name's alias view.
// Frame: the view is not one of the build's two name aliases at its full length (nothing written).
inline Act name_swap(const cr::Mem& m, const Layout& l, uintptr_t rbp, uintptr_t line, const NameMap& names,
                     const cr::Vocabulary& v, bool extensions) {
    if (names.empty()) return Act::pass;
    uint64_t account = 0;
    if (!m.read(line + l.account, &account, sizeof account)) return Act::fault;
    if (account == 0) return Act::pass;
    const auto it = names.find(account);
    if (it == names.end()) return Act::pass;
    const int s = name_style(v, it->second, extensions);
    if (s < 0) return Act::pass;
    const uintptr_t view_at = at(rbp, l.name_style);
    cr::View was;
    if (!m.read(view_at, &was, sizeof was)) return Act::fault;
    if (was.ptr != l.alias_self && was.ptr != l.alias_other) return Act::frame;
    char text[kMaxNameBytes + 1];
    if (was.len == 0 || was.len > kMaxNameBytes) return Act::frame;
    if (!m.read(static_cast<uintptr_t>(was.ptr), text, static_cast<size_t>(was.len) + 1)) return Act::fault;
    if (text[was.len] != 0 || std::memchr(text, 0, static_cast<size_t>(was.len))) return Act::frame;
    const std::string& tag = v.styles[static_cast<size_t>(s)].tag;
    const cr::View now{reinterpret_cast<uint64_t>(tag.data()), tag.size()};
    if (!m.write(view_at, &now, sizeof now)) return Act::fault;
    return Act::done;
}

// The Caps flag (kiln:chatlines message 1; KILN_UI_CHAT_FEATURE_NAMECOLOR): the client draws name colours.
inline constexpr uint32_t kFeatureNameColour = 1u << 4;
constexpr uint32_t features(bool rich, bool names) { return rich && names ? kFeatureNameColour : 0u; }

}  // namespace kui::chat_colors
