// SPDX-License-Identifier: MIT
// kiln.ui.widgets' list calls (scroll list, list row, card, item slot, meter, hint bar) as plain flat stand-ins, so the
// table is whole before lane B2's widgets_list.cpp lands. B2 replaces this file (delete it, add widgets_list.cpp in
// CMakeLists.txt and tests/render_harness/run.sh). They lay out, take input and report like the real ones, simply drawn.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui.h"
#include "widgets.h"
#include "widgets_state.h"

namespace kui {
namespace {

namespace ws = wstate;
namespace geo = wstate::geo;

bool ready() { return in_frame() && ImGui::GetCurrentContext() && ImGui::GetCurrentWindowRead(); }

std::string zs(KilnStr s) { return std::string(s.ptr && s.len ? s.ptr : "", s.ptr ? s.len : 0); }

void image(ImDrawList* d, KilnHandle h, float x0, float y0, float x1, float y1, float alpha) {
    ImTextureRef tex;
    if (!h || !image_texture(h, &tex)) return;
    d->AddImage(tex, ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, static_cast<int>(255 * alpha)));
}

// the stand-in's open lists: each one's child window, this frame (lists_open / lists_end_to, widgets.h)
std::vector<ImGuiWindow*> g_lists;
int g_lists_frame = -1;
void lists_sync() {
    if (g_lists_frame != ImGui::GetFrameCount()) g_lists.clear(), g_lists_frame = ImGui::GetFrameCount();
}

ImU32 imc(uint32_t rgba, float alpha) {
    const float a = static_cast<float>(rgba & 0xffu) * std::clamp(alpha, 0.0f, 1.0f);
    return IM_COL32((rgba >> 24) & 0xffu, (rgba >> 16) & 0xffu, (rgba >> 8) & 0xffu, static_cast<int>(a + 0.5f));
}

}  // namespace

// B2's list_hint_one stand-in: one hint at the cursor, the last-used device's key caps ("+" splits them) or pad glyph
// (the game's, else a drawn cap; PlayStation's face buttons as their shapes), then its words.
uint32_t list_hint_one(const KilnUiHint& h) {
    if (!ready()) return 0;
    const w::Env e = w::env();
    const float s = e.s;
    KilnUiWidgetsInput in{};
    in.size = sizeof in;
    if (input_widgets_input(&in) != KILN_OK) in = ws::snapshot(nullptr, KILN_UI_PAD_GLYPHS_AUTO);
    const bool pad = in.device == KILN_UI_DEVICE_GAMEPAD;
    // the cap(s): keyboard legends split at '+' ("Ctrl+F": two caps), or the pad family's glyph
    std::string keys = h.key.len && h.key.ptr ? std::string(h.key.ptr, h.key.len) : std::string(ws::hint_key(h.action));
    float lw = 0, lh = 0;
    w::measure(e, KILN_TEXT_STYLE_UI_CONTROL, h.label.ptr, h.label.len, 0, &lw, &lh);
    std::vector<std::pair<std::string, float>> caps;
    float glyph_w = 0;
    const float capg = 3 * s;
    if (!pad) {
        size_t at = 0;
        while (!keys.empty() && at <= keys.size()) {
            const size_t plus = keys.find('+', at + (at < keys.size() && keys[at] == '+' ? 1 : 0));
            std::string part = keys.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
            float kw = 0, kh = 0;
            w::measure(e, KILN_TEXT_STYLE_UI_KEYCAP, part.data(), part.size(), 0, &kw, &kh);
            const float cw = std::max(geo::kKeycapMinW * s, kw + 2 * geo::kKeycapPadX * s);
            glyph_w += (caps.empty() ? 0 : capg) + cw;
            caps.emplace_back(std::move(part), cw);
            if (plus == std::string::npos) break;
            at = plus + 1;
        }
    } else {
        glyph_w = geo::kPadGlyph * s;
    }
    const float gap = glyph_w > 0 && h.label.len ? geo::kHintGap * s : 0;
    const float hpx = std::max({pad ? geo::kPadGlyph * s : geo::kKeycapH * s, lh, 1.0f});
    w::Item it;
    const uint32_t flags = h.flags & KILN_UI_W_DISABLED;
    std::string hid = "##hint" + std::to_string(h.action);  // the action and its words: two hints of one action differ
    if (h.label.ptr && h.label.len) hid.append(h.label.ptr, h.label.len);
    if (!w::begin(it, e, KilnStr{hid.data(), hid.size()}, glyph_w + gap + lw, hpx, flags, KilnStr{nullptr, 0}, ImGuiButtonFlags_None, false))
        return 0;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float cy = (it.y0 + it.y1) * 0.5f + it.travel;
    float x = it.x0;
    if (!pad) {
        const float kh = geo::kKeycapH * s, ky0 = cy - kh * 0.5f, ky1 = cy + kh * 0.5f, r = e.t.metrics[KILN_UI_METRIC_KEYCAP_RADIUS] * s;
        for (const auto& [legend, cw] : caps) {
            d->AddRectFilled(ImVec2(x, ky0), ImVec2(x + cw, ky1), imc(w::color(e, KILN_UI_TOKEN_KEYCAP), it.alpha), r);
            d->AddRectFilled(ImVec2(x + r * 0.5f, ky1 - 2 * s), ImVec2(x + cw - r * 0.5f, ky1), imc(w::color(e, KILN_UI_TOKEN_KEYCAP_SHADE), it.alpha));
            w::text(d, e, KILN_TEXT_STYLE_UI_KEYCAP, x + cw * 0.5f, cy - s * 0.5f, legend.data(), legend.size(), w::color(e, KILN_UI_TOKEN_KEYCAP_INK),
                 it.alpha, KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_CENTER_Y);
            x += cw + capg;
        }
        if (!caps.empty()) x -= capg;
    } else {
        char path[96];
        const float gw = geo::kPadGlyph * s;
        const bool drawn = ws::hint_art_path(path, sizeof path, h.action, in.glyphs) &&
                           w::art_at(d, e, path, x, cy - gw * 0.5f, x + gw, cy + gw * 0.5f, 0xffffffffu, it.alpha);
        if (!drawn) {  // the drawn stand-in: a cap with the button's name, PlayStation's face buttons as their shapes
            const float gx = x + gw * 0.5f, r = gw * 0.42f, k = r * 0.45f, th = std::max(1.0f, 2 * s);
            const ImU32 ink = imc(w::color(e, KILN_UI_TOKEN_KEYCAP_INK), it.alpha);
            d->AddCircleFilled(ImVec2(gx, cy), r, imc(w::color(e, KILN_UI_TOKEN_KEYCAP), it.alpha));
            if (in.glyphs == KILN_UI_PAD_GLYPHS_PLAYSTATION && h.action <= KILN_UI_HINT_SEARCH) {
                switch (h.action) {
                    case KILN_UI_HINT_CONFIRM:
                        d->AddLine(ImVec2(gx - k, cy - k), ImVec2(gx + k, cy + k), ink, th);
                        d->AddLine(ImVec2(gx - k, cy + k), ImVec2(gx + k, cy - k), ink, th);
                        break;
                    case KILN_UI_HINT_BACK: d->AddCircle(ImVec2(gx, cy), k, ink, 0, th); break;
                    case KILN_UI_HINT_ALT: d->AddRect(ImVec2(gx - k, cy - k), ImVec2(gx + k, cy + k), ink, 0, 0, th); break;
                    default: d->AddTriangle(ImVec2(gx, cy - k * 1.1f), ImVec2(gx + k, cy + k * 0.8f), ImVec2(gx - k, cy + k * 0.8f), ink, th); break;
                }
            } else {
                const char* word = ws::hint_pad_text(h.action, in.glyphs);
                w::text(d, e, KILN_TEXT_STYLE_UI_KEYCAP, gx, cy, word, std::strlen(word), w::color(e, KILN_UI_TOKEN_KEYCAP_INK), it.alpha,
                     KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_CENTER_Y, std::strlen(word) > 2 ? 11.0f : 0.0f);
            }
        }
        x += gw;
    }
    if (h.label.len)
        w::text(d, e, KILN_TEXT_STYLE_UI_CONTROL, x + gap, cy, h.label.ptr, h.label.len,
             ws::mix(w::color(e, KILN_UI_TOKEN_INK), w::color(e, KILN_UI_TOKEN_GOLD), 0.4f * it.hover), it.alpha, KILN_RENDER_TEXT_CENTER_Y);
    it.focus_shown = false;  // a hint is not a focus stop
    w::end(it, e);
    return it.result;
}


bool KILN_CALL w_list_begin(KilnStr id, uint32_t count, float row_units, KilnUiListState* st) {
    if (!ready() || !st || st->size < sizeof(KilnUiListState)) return false;
    const w::Env e = w::env();
    const float rh = std::max(1.0f, (row_units > 0 ? row_units : e.t.metrics[KILN_UI_METRIC_LIBRARY_ROW]) * e.s);
    const std::string idz = zs(id);
    if (!ImGui::BeginChild(idz.c_str(), ImVec2(0, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_None)) {
        ImGui::EndChild();
        return false;
    }
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    lists_sync();
    g_lists.push_back(win);
    if (st->request & KILN_UI_LIST_REQ_TOP) ImGui::SetScrollY(0);
    if ((st->request & KILN_UI_LIST_REQ_REVEAL) && ws::valid_index(st->selected, count))
        ImGui::SetScrollY(std::clamp(rh * static_cast<float>(st->selected) - win->InnerRect.GetHeight() * 0.5f, 0.0f, std::max(0.0f, rh * count - win->InnerRect.GetHeight())));
    st->request = 0;
    const float view = std::max(1.0f, win->InnerRect.GetHeight()), sy = ImGui::GetScrollY();
    st->count = count;
    st->row_height = rh;
    st->scroll = sy / e.s;
    st->scroll_max = std::max(0.0f, rh * count - view) / e.s;
    if (!count) {
        st->first = st->last = st->first_full = st->last_full = -1;
    } else {
        st->first = std::clamp(static_cast<int32_t>(std::floor(sy / rh)), 0, static_cast<int32_t>(count) - 1);
        st->last = std::clamp(static_cast<int32_t>(std::ceil((sy + view) / rh)) - 1, st->first, static_cast<int32_t>(count) - 1);
        st->first_full = std::min(static_cast<int32_t>(std::ceil(sy / rh)), st->last);
        st->last_full = std::max(static_cast<int32_t>(std::floor((sy + view) / rh)) - 1, st->first_full);
    }
    st->flags = w::on(sy <= 0.5f, KILN_UI_LIST_AT_TOP) | w::on(sy >= ImGui::GetScrollMaxY() - 0.5f, KILN_UI_LIST_AT_BOTTOM) |
                w::on(rh * count <= view, KILN_UI_LIST_FITS);
    if (st->first >= 0) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + rh * static_cast<float>(st->first));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    return true;
}

void KILN_CALL w_list_end(KilnUiListState* st) {
    if (!ready()) return;
    lists_sync();
    if (g_lists.empty() || g_lists.back() != ImGui::GetCurrentWindow()) return;
    g_lists.pop_back();
    ImGui::PopStyleVar();
    if (st && st->size >= sizeof(KilnUiListState) && st->count && st->row_height > 0) {
        ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), st->row_height * static_cast<float>(st->count)));
        ImGui::Dummy(ImVec2(0, 0));
    }
    ImGui::EndChild();
}

// widgets.h's contract for widgets_unwind (B2's widgets_list.cpp implements it for the real lists)
int lists_open() {
    if (!ImGui::GetCurrentContext()) return 0;
    lists_sync();
    return static_cast<int>(g_lists.size());
}
void lists_end_to(int depth) {
    if (!ImGui::GetCurrentContext()) return;
    lists_sync();
    while (static_cast<int>(g_lists.size()) > std::max(depth, 0) && g_lists.back() == ImGui::GetCurrentWindow()) {
        const size_t before = g_lists.size();
        w_list_end(nullptr);
        if (g_lists.size() == before) break;
    }
}

uint32_t KILN_CALL w_list_row(KilnStr id, const KilnUiRow* row, uint32_t flags) {
    if (!ready() || !row || row->size < sizeof(KilnUiRow)) return 0;
    const w::Env e = w::env();
    const float s = e.s;
    const bool small = (row->row_flags & KILN_UI_ROW_SMALL_ICON) != 0;
    const float h = (row->height_units > 0 ? row->height_units : small ? 46.0f : e.t.metrics[KILN_UI_METRIC_LIBRARY_ROW]) * s;
    const float wpx = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    w::Item it;
    if (!w::begin(it, e, id, wpx, h, flags, row->error, ImGuiButtonFlags_None)) return 0;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const bool lit = it.focus_shown;
    const uint32_t ground = lit ? w::color(e, KILN_UI_TOKEN_FOCUS_FILL)
                            : it.selected ? w::color(e, KILN_UI_TOKEN_SELECTED)
                                          : ws::mix(w::color(e, KILN_UI_TOKEN_SELECTED), w::color(e, KILN_UI_TOKEN_HOVER_CONTROL), it.hover);
    w::rect(d, it.x0, it.y0, it.x1, it.y1, ground, it.alpha);
    w::rect(d, it.x0, it.y0, it.x1, it.y1, w::color(e, KILN_UI_TOKEN_EDGE), it.alpha, e.t.metrics[KILN_UI_METRIC_HAIRLINE] * s);
    const uint32_t ink = w::color(e, lit ? KILN_UI_TOKEN_FOCUS_INK : KILN_UI_TOKEN_INK), sub = w::color(e, lit ? KILN_UI_TOKEN_FOCUS_SUB : KILN_UI_TOKEN_SUB);
    const float icon = (small ? 22.0f : e.t.metrics[KILN_UI_METRIC_LIST_ICON]) * s, cy = (it.y0 + it.y1) * 0.5f;
    float x = it.x0 + 13 * s;
    if (row->icon) {
        image(d, row->icon, x, cy - icon * 0.5f, x + icon, cy + icon * 0.5f, it.alpha);
        x += icon + 12 * s;
    }
    const uint32_t title_style = small ? KILN_TEXT_STYLE_UI_CONTROL : KILN_TEXT_STYLE_UI_LIST_NAME;
    if (row->subtitle.len) {
        w::text(d, e, title_style, x, cy - 2 * s, row->title.ptr, row->title.len, ink, it.alpha, 0);
        w::text(d, e, KILN_TEXT_STYLE_UI_SECONDARY, x, cy + 2 * s, row->subtitle.ptr, row->subtitle.len, sub, it.alpha, 0);
    } else {
        w::text(d, e, title_style, x, cy, row->title.ptr, row->title.len, ink, it.alpha, KILN_RENDER_TEXT_CENTER_Y);
    }
    float rx = it.x1 - 13 * s;
    if (row->row_flags & KILN_UI_ROW_CHEVRON) {
        w::text(d, e, KILN_TEXT_STYLE_UI_CONTROL, rx, cy, ">", 1, ink, it.alpha, KILN_RENDER_TEXT_RIGHT | KILN_RENDER_TEXT_CENTER_Y);
        rx -= 24 * s;
    }
    if (row->badge.len) {
        w::text(d, e, KILN_TEXT_STYLE_UI_SECONDARY, rx, cy, row->badge.ptr, row->badge.len, w::color(e, ws::tone_token(row->tone)), it.alpha,
                KILN_RENDER_TEXT_RIGHT | KILN_RENDER_TEXT_CENTER_Y);
        float bw = 0, bh = 0;
        w::measure(e, KILN_TEXT_STYLE_UI_SECONDARY, row->badge.ptr, row->badge.len, 0, &bw, &bh);
        rx -= bw + 16 * s;
    }
    if (row->trailing.len)
        w::text(d, e, KILN_TEXT_STYLE_UI_SECONDARY, rx, cy, row->trailing.ptr, row->trailing.len, sub, it.alpha,
                KILN_RENDER_TEXT_RIGHT | KILN_RENDER_TEXT_CENTER_Y);
    if (it.pressed) w::sound(it, KILN_UI_SOUND_PANE);
    w::end(it, e);
    return it.result;
}

uint32_t KILN_CALL w_card(KilnStr id, const KilnUiCard* card, uint32_t flags) {
    if (!ready() || !card || card->size < sizeof(KilnUiCard)) return 0;
    const w::Env e = w::env();
    const float s = e.s;
    const float wpx = (card->width_units > 0 ? card->width_units : card->width_units < 0 ? ImGui::GetContentRegionAvail().x / s : 215.0f) * s;
    const float hpx = (card->height_units > 0 ? card->height_units : 78.0f) * s;
    w::Item it;
    if (!w::begin(it, e, id, wpx, hpx, flags, card->error, ImGuiButtonFlags_None)) return 0;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const bool lit = it.focus_shown;
    w::rect(d, it.x0, it.y0, it.x1, it.y1, lit ? w::color(e, KILN_UI_TOKEN_FOCUS_FILL)
                                               : ws::mix(w::color(e, KILN_UI_TOKEN_SELECTED), w::color(e, KILN_UI_TOKEN_HOVER_CONTROL), it.hover), it.alpha);
    w::rect(d, it.x0, it.y0, it.x1, it.y1, w::color(e, KILN_UI_TOKEN_EDGE), it.alpha, e.t.metrics[KILN_UI_METRIC_HAIRLINE] * s);
    const float cy = (it.y0 + it.y1) * 0.5f, pic = std::min(58 * s, it.y1 - it.y0 - 8 * s);
    float x = it.x0 + 13 * s;
    if (card->image) {
        image(d, card->image, x, cy - pic * 0.5f, x + pic, cy + pic * 0.5f, it.alpha);
        x += pic + 12 * s;
    }
    const uint32_t ink = w::color(e, lit ? KILN_UI_TOKEN_FOCUS_INK : KILN_UI_TOKEN_INK);
    if (card->caption.len)
        w::text(d, e, KILN_TEXT_STYLE_UI_MARK, x, cy - 6 * s, card->caption.ptr, card->caption.len,
                w::color(e, lit ? KILN_UI_TOKEN_FOCUS_SUB : KILN_UI_TOKEN_SUB), it.alpha, KILN_RENDER_TEXT_CENTER_Y, 12);
    w::text(d, e, KILN_TEXT_STYLE_UI_LIST_NAME, x, card->caption.len ? cy + 9 * s : cy, card->title.ptr, card->title.len, ink, it.alpha,
            KILN_RENDER_TEXT_CENTER_Y, 21);
    w::end(it, e);
    return it.result;
}

uint32_t KILN_CALL w_item_slot(KilnStr id, KilnHandle image_handle, uint32_t rarity, uint32_t flags, KilnStr error) {
    if (!ready()) return 0;
    const w::Env e = w::env();
    const float s = e.s, side = 54 * s;
    w::Item it;
    if (!w::begin(it, e, id, side, side, flags, error, ImGuiButtonFlags_None)) return 0;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const uint32_t tint = rarity ? rarity : w::color(e, KILN_UI_TOKEN_FIELD_EDGE);
    w::rect(d, it.x0, it.y0, it.x1, it.y1, ws::mix(w::color(e, KILN_UI_TOKEN_FIELD), tint | 0xffu, 0.25f), it.alpha);
    w::rect(d, it.x0, it.y0, it.x1, it.y1, tint, it.alpha, e.t.metrics[KILN_UI_METRIC_HAIRLINE] * s);
    image(d, image_handle, it.x0 + 4 * s, it.y0 + 4 * s, it.x1 - 4 * s, it.y1 - 4 * s, it.alpha);
    w::end(it, e);
    return it.result;
}

uint32_t KILN_CALL w_meter(KilnStr id, float fraction, KilnStr label, uint32_t flags, KilnStr error) {
    if (!ready()) return 0;
    const w::Env e = w::env();
    const float s = e.s, tw = 118 * s, th = 10 * s, gap = 14 * s;
    float lw = 0, lh = 0;
    w::measure(e, KILN_TEXT_STYLE_UI_CONTROL, label.ptr, label.len, 0, &lw, &lh);
    w::Item it;
    if (!w::begin(it, e, id, tw + (label.len ? gap + lw : 0) + 18 * s, std::max(th, lh) + 18 * s, flags, error, w::kPassive, false)) return 0;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float cy = (it.y0 + it.y1) * 0.5f, x0 = it.x0 + 9 * s;
    const float f = std::isfinite(fraction) ? std::clamp(fraction, 0.0f, 1.0f) : 0.0f;
    w::rect(d, x0, cy - th * 0.5f, x0 + tw, cy + th * 0.5f, w::color(e, KILN_UI_TOKEN_FIELD), it.alpha);
    w::rect(d, x0, cy - th * 0.5f, x0 + tw * f, cy + th * 0.5f, w::color(e, KILN_UI_TOKEN_SLIDER_FILL), it.alpha);
    w::rect(d, x0, cy - th * 0.5f, x0 + tw, cy + th * 0.5f, w::color(e, KILN_UI_TOKEN_DIVIDER), it.alpha, e.t.metrics[KILN_UI_METRIC_HAIRLINE] * s);
    if (label.len)
        w::text(d, e, KILN_TEXT_STYLE_UI_CONTROL, x0 + tw + gap, cy, label.ptr, label.len, w::color(e, KILN_UI_TOKEN_INK), it.alpha, KILN_RENDER_TEXT_CENTER_Y);
    w::end(it, e);
    return it.result;
}

int32_t KILN_CALL w_hint_bar(const KilnUiHint* hints, uint32_t count) {
    if (!ready() || (count && !hints)) return -1;
    const w::Env e = w::env();
    int32_t clicked = -1;
    for (uint32_t i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0, 26 * e.s);
        if (w::hint_one(hints[i]) & KILN_UI_W_CLICKED) clicked = static_cast<int32_t>(i);
    }
    return clicked;
}

}  // namespace kui
