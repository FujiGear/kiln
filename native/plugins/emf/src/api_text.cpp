// SPDX-License-Identifier: MIT
// The EmfApi table, v29 item_name and game_language (EMF 0.6.4; since 0.2.0-dev.32.17): the game's item names and
// language, as EMF's own core gives them.
//
// EMF's contract (sdk/include/emf/emf_api.h v29; EMF src/core/api.cpp api_item_name / api_game_language, item_text.cpp,
// game_text.cpp): item_name = the item's name as the game shows it in the player's language, markup removed, at most
// size-1 bytes cut between characters and a NUL, the whole length returned; 0 (buf "") where there is none (the
// dedicated server, before the game's text is known, an item without a name, an unknown item, no world). Flags 0: for
// EMF's screens, English where they cannot draw the script; EMF_ITEM_NAME_GAME_TEXT: the player's language always.
// game_language = the keen::LanguageId the game shows text in (En_Us when the selected language has no table: the game
// falls back to it), with its code ("en_us"); 0 and "" on the dedicated server or before the game's text is known.
// Any thread but the render thread.
//
// On Kiln: kiln.content's text_language (the game's text pool: selected, effective and fallback languages) and
// item_name (its copy of every item's names in the effective and the fallback language, made on the main thread, read
// from any thread); EMF's cleaning, its English rule and its codes are text_model.h's. EMF's screens are kiln.ui's
// overlay here: whether it draws the language's script is kiln.ui's look_info (glyphs ready for that language).
// Where Kiln's copy for new tables is still being made (a few steps after a language change), item_name answers 0 as
// before the game's text is known. Where this game client has no game text on Kiln (the row content.text_language off,
// or a Kiln core without these functions), both answer 0 and say why once per mod (the status file lists the call).
#include <intrin.h>

#include <cstring>
#include <optional>
#include <string>

#include "emf_internal.h"
#include "text_model.h"

namespace kemf {

namespace {

constexpr size_t kRawName = 1024;       // a name's bytes read at once (EMF's kMaxRawText); a longer one is read whole
constexpr size_t kMaxRawName = 4096;    // kiln.content keeps names up to this long

bool content_has_text() {
    return S.content && S.content->header.size >= offsetof(KilnContentApi, item_name) + sizeof(void*) &&
           S.content->text_language && S.content->item_name;
}

// kiln.content's languages now; false when there are none: *why says why where that is not EMF's own 0 (a dedicated
// server, the game's text not known yet: *why empty).
bool languages(KilnContentTextLanguage* t, std::string* why) {
    why->clear();
    if (!content_has_text()) {
        if (g_side == KILN_SIDE_CLIENT) *why = "this Kiln core has no game text for mods (kiln.content before 0.2.0-dev.32.17)";
        return false;
    }
    std::memset(t, 0, sizeof *t);
    t->size = sizeof *t;
    if (S.content->text_language(t) != KILN_OK) return *why = "kiln.content's text_language failed", false;
    t->effective_key[sizeof t->effective_key - 1] = 0;
    if (t->state == KILN_CAP_AVAILABLE && t->effective) return true;
    if (g_side == KILN_SIDE_CLIENT && t->state == KILN_CAP_UNAVAILABLE) {
        t->detail[sizeof t->detail - 1] = 0;
        *why = std::string("the game's text is not available on Kiln here: ") + (t->detail[0] ? t->detail : "content.text_language is off");
    }
    return false;
}

// An item's name from kiln.content, cleaned as EMF cleans it; nothing when it has none.
std::optional<std::string> kiln_name(uint32_t item, uint32_t flags) {
    char buf[kRawName];
    size_t len = 0;
    KilnResult rc = S.content->item_name(item, flags, buf, sizeof buf, &len);
    if (rc == KILN_OK) return text::clean(std::string_view(buf, len));
    if (rc != KILN_ERR_BUFFER_TOO_SMALL || len > kMaxRawName) return std::nullopt;
    std::string whole(len + 1, '\0');
    rc = S.content->item_name(item, flags, whole.data(), whole.size(), &len);
    if (rc != KILN_OK || len >= whole.size()) return std::nullopt;
    whole.resize(len);
    return text::clean(whole);
}

// kiln.ui's overlay has the glyphs of `language` (a keen::LanguageId) merged.
bool glyphs_ready(uint32_t language) {
    if (!S.ui || S.ui->header.size < offsetof(KilnUiApi, look_info) + sizeof(void*) || !S.ui->look_info) return false;
    KilnUiLookInfo li{};
    li.size = sizeof li;
    return S.ui->look_info(&li) == KILN_OK && li.glyphs == KILN_UI_GLYPHS_READY && li.glyph_language == language;
}

uint32_t api_item_name(EmfWorld* w, uint32_t item, uint32_t flags, char* buf, uint32_t size) {
    if (buf && size) buf[0] = 0;
    Mod* m = caller_mod(_ReturnAddress());
    note_call("item_name");
    if (!w) return 0;  // EMF: a world's item registry; none without a world
    KilnContentTextLanguage t;
    std::string why;
    if (!languages(&t, &why)) {
        if (!why.empty()) unsupported(m, "item_name", why.c_str());
        return 0;
    }
    const std::optional<std::string> shown = kiln_name(item, 0);
    if ((flags & EMF_ITEM_NAME_GAME_TEXT) || !text::screen_wants_english(shown, t.effective_key, glyphs_ready(t.effective)))
        return shown ? text::copy_out(*shown, buf, size) : 0;
    const std::optional<std::string> english = kiln_name(item, KILN_CONTENT_ITEM_NAME_FALLBACK);
    return english ? text::copy_out(*english, buf, size) : 0;
}

uint32_t api_game_language(char* code_out, uint32_t size) {
    if (code_out && size) code_out[0] = 0;
    Mod* m = caller_mod(_ReturnAddress());
    note_call("game_language");
    KilnContentTextLanguage t;
    std::string why;
    if (!languages(&t, &why)) {
        if (!why.empty()) unsupported(m, "game_language", why.c_str());
        return 0;
    }
    t.effective_key[sizeof t.effective_key - 1] = 0;
    text::copy_out(text::emf_code(t.effective_key), code_out, size);
    return t.effective;
}

}  // namespace

void fill_text(EmfApi* t) {
    t->item_name = &api_item_name;
    t->game_language = &api_game_language;
}

}  // namespace kemf
