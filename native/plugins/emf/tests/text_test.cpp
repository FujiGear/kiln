// SPDX-License-Identifier: MIT
// Host test of kiln-emf's v29 item_name and game_language (api_text.cpp, text_model.h) with fake kiln.content and
// kiln.ui: EMF's cleaning, its English rule for its screens (kiln.ui's overlay here), its codes, and the 0 answers
// where there is no game text (a dedicated server, before it is known, an older Kiln core). No game, no Wine.
#include <cstdarg>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "emf_internal.h"
#include "text_model.h"

static int failures = 0, checks = 0;
#define CHECK(x)                                                \
    do {                                                        \
        ++checks;                                               \
        if (!(x)) {                                             \
            ++failures;                                         \
            std::printf("FAIL %d: %s\n", __LINE__, #x);         \
        }                                                       \
    } while (0)

namespace kemf {
const KilnApi* g_api;
KilnOwner g_owner = 1;
uint32_t g_side = KILN_SIDE_CLIENT;
Services S;
Paths P;
thread_local Context t_ctx;
static Mod mod_a;
Mod* caller_mod(const void*) { return &mod_a; }
Mod* mod_of_address(const void*) { return &mod_a; }
std::map<std::string, std::string> unsupported_why;  // function -> the reason it gave last
void unsupported(const Mod*, const char* fn, const char* why) { unsupported_why[fn ? fn : ""] = why ? why : ""; }
void note_call(const char*) {}
}  // namespace kemf
using namespace kemf;

// ---- fakes ----
struct Lang {
    uint32_t state = KILN_CAP_AVAILABLE, selected = 3, effective = 3, fallback = 1;
    const char* key = "de-de";
    const char* detail = "";
} lang;
// item id -> {name in the effective language, name in the fallback language}; a missing one: KILN_ERR_NOT_FOUND
static std::map<uint32_t, std::pair<std::string, std::string>> items;
static bool copy_ready = true;  // kiln.content's copy for the current tables is made
static KilnContentApi content{};
static KilnUiApi ui{};
static uint8_t glyphs = KILN_UI_GLYPHS_LATIN, glyph_language = 0;
static int content_calls = 0;

static void setup() {
    content.header.size = sizeof content;
    content.text_language = [](KilnContentTextLanguage* out) -> KilnResult {
        ++content_calls;
        if (!out || out->size < sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
        out->state = lang.state;
        out->reason = lang.state == KILN_CAP_AVAILABLE ? KILN_CAP_REASON_NONE : KILN_CAP_REASON_SYMBOL_MISSING;
        const bool on = lang.state == KILN_CAP_AVAILABLE;
        out->selected = on ? lang.selected : 0;
        out->effective = on ? lang.effective : 0;
        out->fallback = on ? lang.fallback : 0;
        std::snprintf(out->effective_key, sizeof out->effective_key, "%s", on ? lang.key : "");
        std::snprintf(out->detail, sizeof out->detail, "%s", lang.detail);
        return KILN_OK;
    };
    content.item_name = [](uint32_t item, uint32_t flags, char* buf, size_t cap, size_t* len) -> KilnResult {
        ++content_calls;
        if (flags & ~1u) return KILN_ERR_INVALID_ARGUMENT;
        if (lang.state != KILN_CAP_AVAILABLE || !copy_ready) return KILN_ERR_UNAVAILABLE;
        auto it = items.find(item);
        if (it == items.end()) return KILN_ERR_NOT_FOUND;
        const std::string& s = (flags & KILN_CONTENT_ITEM_NAME_FALLBACK) ? it->second.second : it->second.first;
        if (s.empty()) return KILN_ERR_NOT_FOUND;
        if (len) *len = s.size();
        if (buf && cap) {
            const size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
            std::memcpy(buf, s.data(), n);
            buf[n] = 0;
        }
        return buf && cap > s.size() ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
    };
    S.content = &content;
    ui.header.size = sizeof ui;
    ui.look_info = [](KilnUiLookInfo* out) -> KilnResult {
        if (!out || out->size != sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
        out->glyphs = glyphs;
        out->glyph_language = glyph_language;
        return KILN_OK;
    };
    S.ui = &ui;
}

static void test_model() {
    using namespace kemf::text;
    CHECK(clean("  <b>Iron</b> Sword ") == std::optional<std::string>("Iron Sword"));
    CHECK(clean("5 <u+00d7> Wood") == std::optional<std::string>("5 \xC3\x97 Wood"));
    CHECK(clean("a <unclosed") == std::optional<std::string>("a <unclosed"));
    CHECK(!clean("<b></b>  ") && !clean("") && !clean("bad \xC3"));
    const std::string longer(300, 'a');
    CHECK(clean(longer)->size() == 255);
    const std::string wide = std::string(254, 'a') + "\xC3\xA9";  // a 2-byte character across the 255th byte
    CHECK(clean(wide)->size() == 254);
    char b[5];
    CHECK(copy_out("ab\xC3\xA9z", b, sizeof b) == 5 && std::string(b) == "ab\xC3\xA9");
    CHECK(copy_out("ab\xC3\xA9z", b, 4) == 5 && std::string(b) == "ab");  // never inside a character
    CHECK(copy_out("ab", nullptr, 0) == 2);
    CHECK(needs_extra_font("\xE9\x89\x84") && needs_extra_font("Ab\xE3\x81\x82") && needs_extra_font("\xED\x95\x9C"));
    CHECK(needs_extra_font("\xE0\xB8\x81") && needs_extra_font("\xD0\x96"));  // Thai; Cyrillic (kiln.ui's overlay)
    CHECK(!needs_extra_font("Iron Sword") && !needs_extra_font("\xC3\xA9p\xC3\xA9\x65"));
    CHECK(language_needs_extra_font("ja-jp") && language_needs_extra_font("zh-tw") && language_needs_extra_font("th-th") &&
          !language_needs_extra_font("de-de") && !language_needs_extra_font("ru-ru"));
    CHECK(screen_wants_english(std::string("\xE9\x89\x84"), "ja-jp", false) && !screen_wants_english(std::string("\xE9\x89\x84"), "ja-jp", true));
    CHECK(!screen_wants_english(std::string("Ok"), "ja-jp", false) && screen_wants_english(std::nullopt, "ja-jp", false) &&
          !screen_wants_english(std::nullopt, "de-de", false));
    CHECK(emf_code("es-419") == "es_419" && emf_code("en-us") == "en_us" && emf_code("") == "");
}

static void test_api(EmfApi& t) {
    auto* w = reinterpret_cast<EmfWorld*>(0x1000);
    char buf[64];
    auto dirty = [&] { std::memset(buf, 'x', sizeof buf); };
    items = {{10, {"<b>Eisen</b>schwert", "Iron Sword"}},
             {11, {"\xE9\x89\x84\xE3\x81\xAE\xE5\x89\xA3", "Iron Blade"}},  // a Japanese name
             {12, {"", "Only English"}},
             {13, {std::string(2000, 'z'), "Long"}}};

    // German: cleaned, the whole length returned, cut between characters for a small buffer
    dirty();
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 12 && std::string(buf) == "Eisenschwert");
    dirty();
    CHECK(t.item_name(w, 10, EMF_ITEM_NAME_GAME_TEXT, buf, 6) == 12 && std::string(buf) == "Eisen");
    CHECK(t.item_name(w, 10, 0, nullptr, 0) == 12);
    dirty();
    CHECK(t.item_name(w, 99, 0, buf, sizeof buf) == 0 && buf[0] == 0);  // unknown item
    dirty();
    CHECK(t.item_name(w, 12, 0, buf, sizeof buf) == 0 && buf[0] == 0);  // no name in the language shown, not an EMF case
    dirty();
    CHECK(t.item_name(nullptr, 10, 0, buf, sizeof buf) == 0 && buf[0] == 0);  // no world
    CHECK(t.item_name(w, 13, 0, buf, sizeof buf) == 255 && std::string(buf).size() == 63);  // read whole, cleaned to 255
    dirty();
    CHECK(t.game_language(buf, sizeof buf) == 3 && std::string(buf) == "de_de");
    CHECK(t.game_language(buf, 3) == 3 && std::string(buf) == "de");
    CHECK(t.game_language(nullptr, 0) == 3);

    // Japanese: EMF's screens take English until kiln.ui's overlay has the Japanese glyphs; the game's text never does
    lang = Lang{KILN_CAP_AVAILABLE, 11, 11, 1, "ja-jp", ""};
    dirty();
    CHECK(t.item_name(w, 11, 0, buf, sizeof buf) == 10 && std::string(buf) == "Iron Blade");
    dirty();
    CHECK(t.item_name(w, 11, EMF_ITEM_NAME_GAME_TEXT, buf, sizeof buf) == 9 && std::string(buf) == "\xE9\x89\x84\xE3\x81\xAE\xE5\x89\xA3");
    dirty();
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 12 && std::string(buf) == "Eisenschwert");  // a name it can draw as it is
    dirty();
    CHECK(t.item_name(w, 12, 0, buf, sizeof buf) == 12 && std::string(buf) == "Only English");  // EMF's rule by language
    glyphs = KILN_UI_GLYPHS_READY;
    glyph_language = 20;  // Chinese glyphs: not Japanese's
    dirty();
    CHECK(t.item_name(w, 11, 0, buf, sizeof buf) == 10 && std::string(buf) == "Iron Blade");
    glyph_language = 11;
    dirty();
    CHECK(t.item_name(w, 11, 0, buf, sizeof buf) == 9 && std::string(buf) == "\xE9\x89\x84\xE3\x81\xAE\xE5\x89\xA3");
    dirty();
    CHECK(t.game_language(buf, sizeof buf) == 11 && std::string(buf) == "ja_jp");
    // a selected language without a table: the game shows its fallback, and so does game_language
    lang = Lang{KILN_CAP_AVAILABLE, 7, 1, 1, "en-us", ""};
    dirty();
    CHECK(t.game_language(buf, sizeof buf) == 1 && std::string(buf) == "en_us");
    // Kiln's copy for new tables is being made: 0, as before the game's text is known
    copy_ready = false;
    dirty();
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 0 && buf[0] == 0);
    copy_ready = true;
    CHECK(unsupported_why.empty());

    // before the game looked a text up: 0, no complaint
    lang = Lang{KILN_CAP_PENDING, 0, 0, 0, "", "the game has not looked a text up yet"};
    dirty();
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 0 && buf[0] == 0);
    dirty();
    CHECK(t.game_language(buf, sizeof buf) == 0 && buf[0] == 0 && unsupported_why.empty());
    // a game client whose build did not resolve the pool's layout: 0, and why
    lang = Lang{KILN_CAP_UNAVAILABLE, 0, 0, 0, "", "content.loca_tables is not resolved on this build"};
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 0 && t.game_language(buf, sizeof buf) == 0);
    CHECK(unsupported_why["item_name"].find("content.loca_tables is not resolved") != std::string::npos &&
          unsupported_why.count("game_language") == 1);
    // a dedicated server: EMF's own 0, no complaint
    unsupported_why.clear();
    g_side = KILN_SIDE_SERVER;
    lang = Lang{KILN_CAP_UNAVAILABLE, 0, 0, 0, "", "a dedicated server has no game text"};
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 0 && t.game_language(buf, sizeof buf) == 0 && unsupported_why.empty());
    // a Kiln core whose kiln.content has no text functions: 0 (a client says why), nothing called
    g_side = KILN_SIDE_CLIENT;
    lang = Lang{};
    content.header.size = offsetof(KilnContentApi, text_language);
    const int calls = content_calls;
    dirty();
    CHECK(t.item_name(w, 10, 0, buf, sizeof buf) == 0 && buf[0] == 0 && t.game_language(nullptr, 0) == 0);
    CHECK(content_calls == calls && unsupported_why.count("item_name") == 1 && unsupported_why.count("game_language") == 1);
}

int main() {
    setup();
    test_model();
    EmfApi t{};
    fill_text(&t);
    CHECK(t.item_name && t.game_language);
    if (t.item_name && t.game_language) test_api(t);
    std::printf("text_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
