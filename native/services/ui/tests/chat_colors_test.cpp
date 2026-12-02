// SPDX-License-Identifier: MIT
// kiln.ui's chat colours (GitHub #44 phase 5, chat_colors.h): the ten extra named colours and players' name colours.
//  - the name colour table (kiln:chatlines message 5): every cap and refusal, padding;
//  - the extension styles: found in a fake keen::FbUiBundle resource only when the build's markup resolves them the way it
//    resolves its own aliases (identifier = alias path, listed in the bundle's flat style list, a font when one is
//    active), never over a builtin alias, and none at all when the builtins break the rule;
//  - the three hooks over a fake frame laid out as clients 26430625-27063612 lay it out (sigdb values): the bare tag's
//    miss answered with the extension's path view (rax/rbx), the closing tag's miss sent to the found branch (rip), a
//    speaker's name alias swapped for the nearest style of their colour; every other tag, name and line left alone, and
//    a frame not as the build says or a fault reported, nothing written;
//  - the name colour's style pick (extensions only while both markup hooks are in), the Caps flag, the layout checks.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../chat_colors.h"
#include "chat_rich_fixture.h"

using namespace kui;
using namespace kui::chat_colors;
namespace cr = kui::chat_rich;

static int g_checks = 0;
#define CHECK(x)                                                                    \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

// ---- the name colour table ----
static std::vector<uint8_t> names_body(std::vector<std::pair<uint64_t, uint32_t>> e, size_t pad = 0, uint8_t pad_byte = 0) {
    chat_rich_test::W w;
    w.u16(static_cast<uint16_t>(e.size()));
    for (auto& [a, c] : e) w.u32(static_cast<uint32_t>(a)).u32(static_cast<uint32_t>(a >> 32)).u32(c);
    for (size_t i = 0; i < pad; ++i) w.u8(pad_byte);
    return w.b;
}

static void test_names() {
    NameMap m;
    auto ok = names_body({{0x1122334455667788ull, 0x01FF8800u}, {42, 0x0200000Cu}});
    CHECK(decode_names(ok.data(), ok.size(), &m) == NamesError::none);
    CHECK(m.size() == 2 && m.at(0x1122334455667788ull) == 0xFF8800u && m.at(42) == 0xFF5555u);
    // empty table: no names coloured
    auto empty = names_body({});
    CHECK(decode_names(empty.data(), empty.size(), &m) == NamesError::none && m.empty());
    // padding: up to three zero bytes of the game transport's frame
    auto pad3 = names_body({{7, 0x01000001u}}, 3);
    CHECK(decode_names(pad3.data(), pad3.size(), &m) == NamesError::none && m.size() == 1);
    auto pad4 = names_body({{7, 0x01000001u}}, 4);
    CHECK(decode_names(pad4.data(), pad4.size(), &m) == NamesError::trailing);
    auto junk = names_body({{7, 0x01000001u}}, 1, 9);
    CHECK(decode_names(junk.data(), junk.size(), &m) == NamesError::trailing);
    // refusals (the old table stays with the caller: decode_names leaves `m` empty on a refusal)
    auto inherit = names_body({{7, 0}});
    CHECK(decode_names(inherit.data(), inherit.size(), &m) == NamesError::bad_colour && m.empty());
    auto palette16 = names_body({{7, 0x02000010u}});
    CHECK(decode_names(palette16.data(), palette16.size(), &m) == NamesError::bad_colour);
    auto tag3 = names_body({{7, 0x03000001u}});
    CHECK(decode_names(tag3.data(), tag3.size(), &m) == NamesError::bad_colour);
    auto zero = names_body({{0, 0x01000001u}});
    CHECK(decode_names(zero.data(), zero.size(), &m) == NamesError::bad_account);
    auto dup = names_body({{7, 0x01000001u}, {7, 0x01000002u}});
    CHECK(decode_names(dup.data(), dup.size(), &m) == NamesError::duplicate);
    auto cut = names_body({{7, 0x01000001u}});
    cut.pop_back();
    CHECK(decode_names(cut.data(), cut.size(), &m) == NamesError::short_body);
    CHECK(decode_names(cut.data(), 1, &m) == NamesError::short_body);
    std::vector<std::pair<uint64_t, uint32_t>> many;
    for (uint64_t i = 1; i <= kMaxNames; ++i) many.emplace_back(i, 0x01000001u);
    auto full = names_body(many);
    CHECK(full.size() <= kMaxNamesBytes && decode_names(full.data(), full.size(), &m) == NamesError::none && m.size() == kMaxNames);
    many.emplace_back(kMaxNames + 1, 0x01000001u);
    auto over = names_body(many);
    CHECK(decode_names(over.data(), over.size(), &m) == NamesError::too_many);
    CHECK(std::string(names_error_name(NamesError::duplicate)) == "duplicate");
    // the shared vector: Kiln.Chat's ChatNameColors.Write of (0x1122334455667788, #FF8800), (42, palette red), sorted
    // (managed/tests/Kiln.Api.Tests/ChatNameColorsTests.cs Vector)
    const char* hex = "02002a000000000000000c00000288776655443322110088ff01";
    std::vector<uint8_t> v;
    for (size_t i = 0; hex[i]; i += 2) v.push_back(static_cast<uint8_t>(std::stoul(std::string(hex + i, 2), nullptr, 16)));
    CHECK(decode_names(v.data(), v.size(), &m) == NamesError::none);
    CHECK(m.size() == 2 && m.at(42) == 0xFF5555u && m.at(0x1122334455667788ull) == 0xFF8800u);
}

// ---- the bundle ----
// A fake keen::FbUiBundle resource: the flat style list at 0 (s32 offset, u32 count at 4), the "namedStyles" container's
// styles 88 bytes each (identifier BlobString at 0, activeProperties at 8, font reference at 16), and kiln.types' offsets.
struct FakeBundle final : Fields {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x8000);
    std::map<std::string, uint64_t> at;
    size_t strings = 0x6000;
    static constexpr uint64_t kStride = 88, kList = 0x100, kContainer = 0x2000;
    std::vector<std::string> fields;  // container field order
    std::map<std::string, uint64_t> entries;  // a style's entry in the flat list
    uint32_t listed = 0;
    bool offset(const std::string& path, uint64_t* out) const override {
        auto it = at.find(path);
        if (it == at.end()) return false;
        *out = it->second;
        return true;
    }
    void blob(uint64_t field, std::string_view s) {
        const int32_t rel = static_cast<int32_t>(strings - field);
        const uint32_t n = static_cast<uint32_t>(s.size());
        std::memcpy(bytes.data() + field, &rel, 4);
        std::memcpy(bytes.data() + field + 4, &n, 4);
        std::memcpy(bytes.data() + strings, s.data(), s.size());
        strings += s.size() + 1;
    }
    // a style of the container (its identifier, a colour) and, unless `unlisted`, its copy in the flat list
    void style(const std::string& name, const std::string& identifier, bool unlisted = false, bool font_active = false,
               bool font = false) {
        const uint64_t f = kContainer + fields.size() * kStride;
        fields.push_back(name);
        const std::string p = "namedStyles." + name;
        at[p] = f;
        at[p + ".identifier"] = f;
        at[p + ".activeProperties.font"] = f + 8;
        at[p + ".font"] = f + 16;
        blob(f, identifier);
        bytes[f + 8] = font_active ? 1 : 0;
        if (font) bytes[f + 16] = 0x5A;
        if (unlisted) return;
        const uint64_t e = kList + listed * kStride;  // the registered copy: the same style record
        entries[name] = e;
        blob(e, identifier);
        bytes[e + 8] = bytes[f + 8];
        bytes[e + 16] = bytes[f + 16];
        ++listed;
        const int32_t rel = static_cast<int32_t>(kList);
        std::memcpy(bytes.data(), &rel, 4);
        std::memcpy(bytes.data() + 4, &listed, 4);
    }
    Bundle view() const { return Bundle{bytes.data(), bytes.size(), this}; }
};

static cr::Vocabulary builtins() {
    cr::Vocabulary v;
    CHECK(cr::add_tag(v, "b", "bold"));
    CHECK(cr::add_tag(v, "warning", "namedStyles/warning/warning"));
    CHECK(cr::add_tag(v, "chatNameSelf", "namedStyles/textChatSpeakerNameSelf/textChatSpeakerNameSelf"));
    CHECK(cr::add_tag(v, "chatNameOther", "namedStyles/textChatSpeakerNameOther/textChatSpeakerNameOther"));
    return v;
}

static FakeBundle game_bundle() {
    FakeBundle b;
    b.style("warning", "namedStyles/warning/warning");
    b.style("textChatSpeakerNameSelf", "namedStyles/textChatSpeakerNameSelf/textChatSpeakerNameSelf");
    b.style("textChatSpeakerNameOther", "namedStyles/textChatSpeakerNameOther/textChatSpeakerNameOther");
    for (auto name : kExtensions) b.style(std::string(name), "namedStyles/" + std::string(name) + "/" + std::string(name));
    return b;
}

static const Sheet kSheet{4, FakeBundle::kStride, 0};

static void test_extend() {
    {
        FakeBundle b = game_bundle();
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions));
        CHECK(v.extensions && a.size() == std::size(kExtensions));
        CHECK(a[0].name == "redText" && a[0].path == "namedStyles/redText/redText");
        const cr::Style& red = v.styles[v.styles.size() - std::size(kExtensions)];
        CHECK(red.tag == "redText" && red.field == "namedStyles.redText" && red.extension);
        CHECK(find(a, "hyperlink") && find(a, "hyperlink")->path == "namedStyles/hyperlink/hyperlink");
        CHECK(!find(a, "warning") && !find(a, "redtext") && !find(a, ""));
    }
    {   // a build without some of the styles: only those it has
        FakeBundle b;
        b.style("warning", "namedStyles/warning/warning");
        b.style("textChatSpeakerNameSelf", "namedStyles/textChatSpeakerNameSelf/textChatSpeakerNameSelf");
        b.style("textChatSpeakerNameOther", "namedStyles/textChatSpeakerNameOther/textChatSpeakerNameOther");
        b.style("redText", "namedStyles/redText/redText");
        b.style("greenText", "namedStyles/greenText/greenText", /*unlisted=*/true);            // not registered: refused
        b.style("orangeText", "namedStyles/orangeText/orangeText", false, /*font_active=*/true); // a font active, none set
        b.style("hyperlink", "namedStyles/hyperlink/hyperlink", false, true, /*font=*/true);  // a font set: fine
        b.style("secondaryText", "namedStyles/other/secondaryText");                           // another field's path
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == 2);
        CHECK(a.size() == 2 && a[0].name == "redText" && a[1].name == "hyperlink");
    }
    {   // a builtin whose identifier is not its alias path: the rule does not hold on this build, nothing is added
        FakeBundle b = game_bundle();
        b.blob(b.at["namedStyles.warning.identifier"], "warning");
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == 0 && a.empty() && !v.extensions && !why.empty());
    }
    {   // a builtin missing from the flat list: not the list the markup resolves through
        FakeBundle b;
        b.style("warning", "namedStyles/warning/warning", /*unlisted=*/true);
        b.style("redText", "namedStyles/redText/redText");
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == 0 && a.empty());
    }
    {   // no builtin to check against: nothing
        FakeBundle b = game_bundle();
        cr::Vocabulary v;
        CHECK(cr::add_tag(v, "b", "bold"));
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == 0);
    }
    {   // the flat list does not fit the resource, or its layout is unknown: nothing
        FakeBundle b = game_bundle();
        const uint32_t huge = 0x7FFFFFFF;
        std::memcpy(b.bytes.data() + 4, &huge, 4);
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == 0);
        FakeBundle c = game_bundle();
        cr::Vocabulary w = builtins();
        CHECK(extend(w, c.view(), Sheet{2, FakeBundle::kStride, 0}, &a, &why) == 0);  // count_at < 4
        CHECK(extend(w, c.view(), Sheet{4, 0, 0}, &a, &why) == 0);
    }
    {   // an extension never replaces a builtin alias of the same name, and a name the parser cannot take is left out
        FakeBundle b = game_bundle();
        cr::Vocabulary v = builtins();
        CHECK(cr::add_tag(v, "redText", "namedStyles/warning/warning"));  // a build whose own alias is called redText
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions) - 1 && !find(a, "redText"));
    }
    {   // the registered entry's BlobString points out of the resource: not registered as far as Kiln can tell, refused
        FakeBundle b = game_bundle();
        const uint64_t e = b.entries["redText"];
        const int32_t far = 0x7FFF0000;
        std::memcpy(b.bytes.data() + e, &far, 4);
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions) - 1 && !find(a, "redText"));
        std::string_view s;
        CHECK(!blob_string(b.view(), e, &s));
        CHECK(!blob_string(b.view(), b.bytes.size() - 4, &s));
    }
    {   // the reflection's own identifier: unreadable is fine (the registered list decides), another path is refused
        FakeBundle b = game_bundle();
        const int32_t far = 0x7FFF0000;
        std::memcpy(b.bytes.data() + b.at["namedStyles.redText.identifier"], &far, 4);
        b.blob(b.at["namedStyles.greenText.identifier"], "namedStyles/greenText/other");
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions) - 1 && find(a, "redText") && !find(a, "greenText"));
    }
    {   // identical identifiers in two list entries are still ambiguous (including a refused duplicate's font)
        FakeBundle b = game_bundle();
        b.style("unused", "namedStyles/redText/redText", false, true, false);
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions) - 1 && !find(a, "redText"));
    }
    {   // two registered entries naming one field: ambiguous, refused
        FakeBundle b = game_bundle();
        b.style("unused", "namedStyles/hyperlink/second");
        cr::Vocabulary v = builtins();
        Aliases a;
        std::string why;
        CHECK(extend(v, b.view(), kSheet, &a, &why) == std::size(kExtensions) - 1 && !find(a, "hyperlink"));
    }
}

// ---- the hooks ----
struct FakeMem final : cr::Mem {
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

struct Frame {
    alignas(16) uint8_t bytes[0x400]{};
    uintptr_t rbp() const { return reinterpret_cast<uintptr_t>(bytes) + 0x200; }
    uint8_t* at(intptr_t off) { return bytes + 0x200 + off; }
    void view(intptr_t off, const char* p, uint64_t n) {
        const uint64_t ptr = reinterpret_cast<uint64_t>(p);
        std::memcpy(at(off), &ptr, 8);
        std::memcpy(at(off + 8), &n, 8);
    }
    cr::View read(intptr_t off) {
        cr::View v;
        std::memcpy(&v, at(off), sizeof v);
        return v;
    }
};

static void test_layout() {
    Layout l;
    // the captures of the three clients: markup.tag_name 0xb0, markup.close_name 0xe8, lr.name_style 0x80 / _len 0x88,
    // line.account 0x178
    CHECK(layout_markup(0xb0, 0xe8, 0x11f0e5e, &l) && l.tag_name == -0x50 && l.close_name == -0x18 && l.close_found == 0x11f0e5e);
    CHECK(!layout_markup(0xb0, 0xe8, 0, &l));
    CHECK(!layout_markup(0x1b0, 0xe8, 1, &l));
    CHECK(!layout_markup(0xb0, -1, 1, &l));
    CHECK(layout_names(0x80, 0x88, 0x178, 0x1000, 0x2000, &l) && l.name_style == -0x80 && l.account == 0x178);
    CHECK(!layout_names(0x80, 0x90, 0x178, 0x1000, 0x2000, &l));   // the length is not right after the pointer
    CHECK(!layout_names(0x80, 0x88, 0, 0x1000, 0x2000, &l));
    CHECK(!layout_names(0x80, 0x88, 0x178, 0, 0x2000, &l));
    CHECK(!layout_names(0x80, 0x88, 0x178, 0x1000, 0x1000, &l));
}

static void test_open_close() {
    Layout l;
    CHECK(layout_markup(0xb0, 0xe8, 0x11f0e5e, &l));
    Aliases a{{"redText", "namedStyles/redText/redText"}, {"hyperlink", "namedStyles/hyperlink/hyperlink"}};
    Frame f;
    FakeMem m;
    m.add(f.bytes, sizeof f.bytes);
    static const char kRed[] = "redText", kWarn[] = "warningX", kLong[] =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    m.add(kRed, sizeof kRed);
    m.add(kWarn, sizeof kWarn);
    m.add(kLong, sizeof kLong);
    static const char kEmpty[] = "";
    // a known extension: the path view goes to rax/rbx
    f.view(-0x50, kRed, 7);
    uintptr_t rax = reinterpret_cast<uintptr_t>(kEmpty), rbx = 0;
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::done);
    CHECK(rbx == a[0].path.size() && rax == reinterpret_cast<uintptr_t>(a[0].path.data()) && m.writes == 0);
    // a name of the parser's text (not NUL-terminated: "redTextX" cut to 7 bytes would be redText; "warningX" cut is not ours)
    f.view(-0x50, kWarn, 7);
    rax = reinterpret_cast<uintptr_t>(kEmpty), rbx = 0;
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::pass && rbx == 0 && rax == reinterpret_cast<uintptr_t>(kEmpty));
    // too long to be a tag, empty: the game's own miss
    f.view(-0x50, kLong, sizeof kLong - 1);
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::pass && rbx == 0);
    f.view(-0x50, kRed, 0);
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::pass && rbx == 0);
    // rbx not 0: the frame is not the miss the build says
    f.view(-0x50, kRed, 7);
    rbx = 5;
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::frame && rbx == 5);
    // the name's bytes unreadable, the frame unreadable
    rbx = 0;
    static const char kGone[8] = "redText";  // not registered with the fake memory
    f.view(-0x50, kGone, 7);
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::fault && rbx == 0);
    m.fault = true;
    CHECK(open_miss(m, l, a, f.rbp(), &rax, &rbx) == Act::fault && rbx == 0);
    m.fault = false;
    // no aliases (extensions not read yet): every miss stays the game's
    CHECK(open_miss(m, l, Aliases{}, f.rbp(), &rax, &rbx) == Act::pass);

    // the closing tag: rip goes to the found branch for an extension, nothing else
    f.view(-0x18, kRed, 7);
    uintptr_t rip = 0x1234;
    CHECK(close_miss(m, l, a, f.rbp(), &rip) == Act::done && rip == 0x11f0e5e);
    f.view(-0x18, kWarn, 8);
    rip = 0x1234;
    CHECK(close_miss(m, l, a, f.rbp(), &rip) == Act::pass && rip == 0x1234);
    m.fault = true;
    CHECK(close_miss(m, l, a, f.rbp(), &rip) == Act::fault && rip == 0x1234);
    m.fault = false;
    CHECK(m.writes == 0);  // the parser hooks never write game memory: registers only
}

static cr::Vocabulary coloured(bool with_extensions) {
    cr::Vocabulary v = builtins();
    auto set = [&](const char* tag, uint32_t rgb, bool sized = false) {
        for (auto& s : v.styles)
            if (s.tag == tag) s.colour = true, s.rgb = rgb, s.sized = sized;
    };
    set("warning", 0xED494A);
    set("chatNameSelf", 0xFFD436);
    set("chatNameOther", 0x8FC7FF);
    v.colours = true;
    if (with_extensions) {
        CHECK(cr::add_extension(v, "orangeText", "namedStyles/orangeText/orangeText"));
        v.styles.back().colour = true, v.styles.back().rgb = 0xFF9A3C;
        CHECK(cr::add_extension(v, "greenText", "namedStyles/greenText/greenText"));
        v.styles.back().colour = true, v.styles.back().rgb = 0x5BD45B;
        v.extensions = true;
    }
    return v;
}

static void test_pick() {
    const cr::Vocabulary v = coloured(true);
    auto tag = [&](uint32_t rgb, bool ext) {
        const int i = name_style(v, rgb, ext);
        return i < 0 ? std::string() : v.styles[static_cast<size_t>(i)].tag;
    };
    CHECK(tag(0xFF0000, true) == "warning");
    CHECK(tag(0xFF8800, true) == "orangeText");       // an extension when both markup hooks are in
    CHECK(tag(0xFF8800, false) != "orangeText");      // never without them (its closing tag would not parse)
    CHECK(tag(0x00FF00, true) == "greenText");
    CHECK(tag(0x00FF00, false).empty());              // no builtin green here: the game's own name style stays
    CHECK(tag(0xAA00AA, true).empty());               // purple: nothing close, no bold fallback for names
    const cr::Vocabulary none = builtins();           // colours not read: nothing
    CHECK(name_style(none, 0xFF0000, true) < 0);
}

static void test_names_hook() {
    Layout l;
    static const char kSelf[] = "chatNameSelf", kOther[] = "chatNameOther", kElse[] = "chatNameOtherX";
    CHECK(layout_names(0x80, 0x88, 0x178, reinterpret_cast<uintptr_t>(kSelf), reinterpret_cast<uintptr_t>(kOther), &l));
    const cr::Vocabulary v = coloured(true);
    NameMap names{{0xA1, 0xFF8800u}, {0xB2, 0x0000AAu}, {0xC3, 0xFF0000u}};
    Frame f;
    alignas(16) uint8_t line[0x188]{};
    FakeMem m;
    m.add(f.bytes, sizeof f.bytes);
    m.add(line, sizeof line);
    m.add(kSelf, sizeof kSelf);
    m.add(kOther, sizeof kOther);
    m.add(kElse, sizeof kElse);
    auto speaker = [&](uint64_t account) { std::memcpy(line + 0x178, &account, 8); };
    auto ln = reinterpret_cast<uintptr_t>(line);
    // a coloured speaker: the alias view becomes the nearest style's tag
    f.view(-0x80, kOther, 13);
    speaker(0xA1);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::done);
    cr::View got = f.read(-0x80);
    CHECK(std::string(reinterpret_cast<const char*>(got.ptr), got.len) == "orangeText");
    // the player's own line too (chatNameSelf), with only builtins when the markup hooks are not in
    f.view(-0x80, kSelf, 12);
    speaker(0xC3);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, false) == Act::done);
    got = f.read(-0x80);
    CHECK(std::string(reinterpret_cast<const char*>(got.ptr), got.len) == "warning");
    // a speaker without a colour, account 0, or a colour with no style close enough: the game's alias stays
    const int writes = m.writes;
    f.view(-0x80, kOther, 13);
    speaker(0xD4);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::pass);
    speaker(0);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::pass);
    speaker(0xB2);  // dark blue: nothing within the hue span but chatNameOther's light blue? 0x0000AA is 240 deg, 0x8FC7FF 210
    const Act blue = name_swap(m, l, f.rbp(), ln, names, v, true);
    CHECK(blue == Act::done || blue == Act::pass);
    f.view(-0x80, kOther, 13);
    // the view is not one of the build's two name aliases, or its length is not that string's: frame, nothing written
    const int before = m.writes;
    speaker(0xA1);
    f.view(-0x80, kElse, 14);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::frame);
    f.view(-0x80, kOther, 12);
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::frame);
    f.view(-0x80, kOther, 13);
    m.fault = true;
    CHECK(name_swap(m, l, f.rbp(), ln, names, v, true) == Act::fault);
    m.fault = false;
    CHECK(m.writes == before);
    (void)writes;
    // no names at all: nothing read
    CHECK(name_swap(m, l, f.rbp(), ln, NameMap{}, v, true) == Act::pass);
}

static void test_features() {
    CHECK(kFeatureNameColour == 16u);
    CHECK(features(true, true) == kFeatureNameColour);
    CHECK(features(true, false) == 0 && features(false, true) == 0);
}

int main() {
    test_names();
    test_extend();
    test_layout();
    test_open_close();
    test_pick();
    test_names_hook();
    test_features();
    std::printf("chat_colors_test: %d checks passed\n", g_checks);
    return 0;
}
