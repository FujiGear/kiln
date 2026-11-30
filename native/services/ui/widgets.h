// SPDX-License-Identifier: MIT
// kiln.ui.widgets' internals (the ABI: native/core/abi/services/kiln_ui_widgets.h). widgets_core.cpp builds the table and
// draws the controls (button ... panel); widgets_list.cpp (lane B2) draws the lists (scroll list, row, card, item slot,
// meter, hint bar) with the same toolkit (kui::w below). The pure rules are in widgets_state.h.
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_ui_theme.h"
#include "services/kiln_ui_widgets.h"
#include "widgets_state.h"

struct ImDrawList;
struct ImRect;
struct ImVec2;

namespace kui {

const KilnUiWidgetsApi* widgets_table();

// The input facts (input()) and the glyph setting (set_glyphs()) are input.cpp's (ui.h: input_widgets_input,
// input_set_glyphs).

// A scroll region moved now (a list that scrolls by itself, not by its ImGui window's scroll; region: its ImGui id): the
// slider wheel rule waits 200 ms after it. Windows' own scrolling is seen without this. Render thread.
void widgets_note_scroll(uint32_t region);

// The offline harness's plate-13 states: the next widget drawn as if hovered, pressed or focused, and (open) a drop-down
// with its list in place, without input or sounds. Render thread; reset after that widget.
enum class Specimen : int { None = 0, Hover, Pressed, Focused };
void widgets_specimen(Specimen s, bool open = false);

// ---- the toolkit the widgets draw with (widgets_core.cpp) ----
namespace w {

// A result or flag bit when `c` holds.
inline uint32_t on(bool c, uint32_t bit) { return c ? bit : 0u; }

// The tokens and the scale of this widget call.
struct Env {
    KilnUiTokens t;
    float s;            // pixels per UI unit
    float text_scale;   // the player's text scale (type sizes are units x text_scale x s)
    float alpha;        // the window's alpha (ImGui's style alpha, the player's opacity)
};
Env env();
float px(const Env& e, float units);
uint32_t color(const Env& e, int token);

// A widget's item: its id, its rectangle (control only; the error message goes under it), what input did to it, its
// animation and look. begin() places it (at the cursor, or place()'s rectangle) and runs ImGui's button behaviour on
// it; end() draws the shared decorations (focus outline, error edge and message, pressed line) and records the state.
struct Item {
    uint32_t id = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the control, screen pixels
    uint32_t flags = 0;
    bool visible = false;   // false: clipped or skipped (nothing to draw; the result is 0)
    bool hovered = false, held = false, pressed = false;
    bool focused = false;   // keyboard / pad focus (ImGui's nav id)
    bool focus_shown = false;  // ... with the focus outline visible (keyboard / pad in use, or a specimen)
    bool specimen = false;  // a harness specimen: no sounds
    bool open = false;      // a specimen drawn open (a drop-down's list in place)
    float hover = 0, press = 0;  // eased
    float alpha = 1;
    bool disabled = false, error = false, selected = false;
    float travel = 0;       // the press travel, pixels (draw the content this much lower)
    uint32_t result = 0;
    const char* error_text = nullptr;
    size_t error_len = 0;
    wstate::Anim* anim = nullptr;  // its animation (kept by id; a scratch one for passive items)
    int vtx0 = 0;           // the window list's vertex count at begin: end() applies the state's filter to what came after
};
// begin's modes besides ImGuiButtonFlags (>= 0: laid out, added with its id, ImGui's button behaviour run on it)
inline constexpr int kPassive = -1;      // laid out and added without an id: no input, no navigation (hover only)
inline constexpr int kCallerLays = -2;   // nothing laid out or added: the caller submits the ImGui item (a text field)
inline constexpr int kNoBehaviour = -3;  // laid out and added with its id (navigation, hover): the caller handles input
// begin: id (ImGui id rules), the control's size in pixels (the layout keeps the error message's line under it), flags
// (KILN_UI_W_*), a mode (ImGuiButtonFlags, or kPassive / kCallerLays / kNoBehaviour), nav (false: not a keyboard / pad
// stop). False: clipped or skipped (call nothing else; kCallerLays is false only for a skipped window).
bool begin(Item& it, const Env& e, KilnStr id, float w, float h, uint32_t flags, KilnStr error, int button_flags = 0,
           bool nav = true);
void end(Item& it, const Env& e);
// The rectangle place() set for the next widget (consumed), else false.
bool take_place(float* x0, float* y0, float* x1, float* y1);

// Drawing on the current window's list; every colour is multiplied by `alpha`.
void rect(ImDrawList* d, float x0, float y0, float x1, float y1, uint32_t rgba, float alpha, float thick = 0);
void text(ImDrawList* d, const Env& e, uint32_t style, float x, float y, const char* s, size_t n, uint32_t rgba, float alpha,
          uint32_t flags = 0, float size_units = 0);
void measure(const Env& e, uint32_t style, const char* s, size_t n, float size_units, float* w, float* h);
// The game's art (KILN_UI_ART_*, or a configuration path) drawn in nine pieces over a rectangle: cut (fractions, left
// top right bottom; null: the art's own), edges (pixels; null: the source's at the scale), tint (0xRRGGBBAA, times
// alpha). False: the art is not there (draw the flat fallback).
bool art(ImDrawList* d, const Env& e, uint32_t id, float x0, float y0, float x1, float y1, uint32_t tint, float alpha,
         const float* cut = nullptr, const float* edges = nullptr, uint32_t nine_flags = 0);
bool art_at(ImDrawList* d, const Env& e, const char* path, float x0, float y0, float x1, float y1, uint32_t tint, float alpha,
            uint32_t nine_flags = KILN_UI_NINE_STRETCH);
bool art_ready(uint32_t id);
// The focus outline (FOCUS_WIDTH in GOLD, FOCUS_OFFSET out) around a rectangle.
void focus_outline(ImDrawList* d, const Env& e, float x0, float y0, float x1, float y1, float alpha);
// The hover glow behind a widget (the plate's soft gold radial).
void hover_glow(ImDrawList* d, const Env& e, float x0, float y0, float x1, float y1, float amount, float alpha);
// The tone glyphs of badges and rows (a diamond, a ring, a triangle, a cross), centred at (cx, cy), `size` pixels.
void tone_glyph(ImDrawList* d, uint32_t tone, float cx, float cy, float size, uint32_t rgba, float alpha);
// A kiln.theme sound, unless the item is a harness specimen.
void sound(const Item& it, uint32_t sound);
// One hint (the last-used device's key cap or pad glyph, then its words) at the cursor: the hint bar's piece.
uint32_t hint_one(const KilnUiHint& h);

}  // namespace w

// ---- lane B2's calls (widgets_list.cpp; flat stand-ins in widgets_list_flat.cpp until it lands) ----
bool KILN_CALL w_list_begin(KilnStr id, uint32_t count, float row_units, KilnUiListState* state);
void KILN_CALL w_list_end(KilnUiListState* state);
uint32_t KILN_CALL w_list_row(KilnStr id, const KilnUiRow* row, uint32_t flags);
uint32_t KILN_CALL w_card(KilnStr id, const KilnUiCard* card, uint32_t flags);
uint32_t KILN_CALL w_item_slot(KilnStr id, KilnHandle image, uint32_t rarity_rgba, uint32_t flags, KilnStr error);
uint32_t KILN_CALL w_meter(KilnStr id, float fraction, KilnStr label, uint32_t flags, KilnStr error);
int32_t KILN_CALL w_hint_bar(const KilnUiHint* hints, uint32_t count);
// One hint at the cursor as the hint bar draws it (w::hint_one, so hint() forwards here): B2's widgets_list.cpp.
uint32_t list_hint_one(const KilnUiHint& h);

}  // namespace kui
