// SPDX-License-Identifier: MIT
// kiln.ui: masked text fields (KUI_INPUT_PASSWORD, kiln_ui_blocks.h, mod API 0.2.30). Dear ImGui's password mode draws a
// mask and refuses copy and cut, but ImGui keeps copies of a field's text of its own: the active field's state (its
// buffer, the text Escape reverts to, the callback backup and stb_textedit's undo characters, which hold every deleted
// character) and, for a frame after it lost the keyboard, a copy in InputTextDeactivatedState. A masked field leaves none
// of them behind: right after each frame starts (ImGui::NewFrame has dropped an active id whose widget was not drawn),
// every copy that belongs to a masked field that does not have the keyboard is overwritten with zeros and let go, and so
// is a masked field's state once it was not drawn for a frame. The deactivated copy that ImGui hands back to the field in
// its own draw (and then no longer names) is wiped by the drawing slot right after that draw. The caller's own buffer is the caller's (Kiln's managed side
// clears it after a submit, when the window closes and when the field is not drawn for a frame).
#pragma once
#include <cstring>

#include "imgui.h"
#include "imgui_internal.h"

namespace ImStb {
#include "imstb_textedit.h"  // the declarations only (no IMSTB_TEXTEDIT_IMPLEMENTATION): STB_TexteditState's layout
}

namespace kui {

struct PasswordIds {
    static constexpr int Max = 32;
    ImGuiID now[Max] = {};   // masked fields drawn in the frame being built
    int now_count = 0;
    ImGuiID last[Max] = {};  // ... and in the frame before
    int last_count = 0;
    ImGuiID owner = 0;  // the masked field that held the active-field state at the end of its draw this frame
    ImGuiID held = 0;   // the masked field that held it as this frame started (another field drawn before it may take it)
};

inline PasswordIds g_password_ids;

inline bool password_known(ImGuiID id) {
    if (id == 0) return false;
    for (int i = 0; i < g_password_ids.now_count; ++i)
        if (g_password_ids.now[i] == id) return true;
    for (int i = 0; i < g_password_ids.last_count; ++i)
        if (g_password_ids.last[i] == id) return true;
    return false;
}

/// A masked field is drawn this frame (the drawing slot calls it with the field's id).
inline void password_drawn(ImGuiID id) {
    auto& p = g_password_ids;
    for (int i = 0; i < p.now_count; ++i)
        if (p.now[i] == id) return;
    if (p.now_count < PasswordIds::Max) p.now[p.now_count++] = id;
}

/// A field of a known masked id is drawn plain now (a mod's "show password" switch): it is no longer a masked field, so
/// its state is left alone (wiping it would take the keyboard from the field the player is typing in).
inline void password_forget(ImGuiID id) {
    auto& p = g_password_ids;
    for (int* count : {&p.now_count, &p.last_count}) {
        ImGuiID* ids = count == &p.now_count ? p.now : p.last;
        for (int i = 0; i < *count;)
            if (ids[i] == id) ids[i] = ids[--*count];
            else ++i;
    }
    if (p.owner == id) p.owner = 0;
    if (p.held == id) p.held = 0;
}

/// Whether any masked field was drawn lately (the plain path asks nothing else while none was: no cost then).
inline bool password_any() { return g_password_ids.now_count + g_password_ids.last_count > 0; }

template <typename T>
inline void wipe_vector(ImVector<T>& v) {
    if (v.Data && v.Capacity > 0) std::memset(static_cast<void*>(v.Data), 0, sizeof(T) * static_cast<size_t>(v.Capacity));
    v.resize(0);
}

/// Overwrites the active-field state's copies with zeros and lets the state go (the next activation starts afresh).
inline void wipe_input_state(ImGuiInputTextState& st) {
    wipe_vector(st.TextA);
    wipe_vector(st.TextToRevertTo);
    wipe_vector(st.CallbackTextBackup);
    if (st.Stb) std::memset(static_cast<void*>(st.Stb), 0, sizeof(ImStb::STB_TexteditState));
    st.TextLen = 0;
    st.TextSrc = nullptr;
    st.ID = 0;
}

/// Another field took the active-field state over from a masked one: ImGui copied the new text over the old, so what is
/// left past it (and in the parts of the undo store the new field does not use) is the masked field's. Zeros there.
inline void wipe_tail(ImGuiInputTextState& st) {
    if (st.TextA.Data && st.TextA.Capacity > st.TextLen + 1)
        std::memset(st.TextA.Data + st.TextLen + 1, 0, static_cast<size_t>(st.TextA.Capacity - st.TextLen - 1));
    if (st.TextToRevertTo.Data && st.TextToRevertTo.Capacity > st.TextToRevertTo.Size)
        std::memset(st.TextToRevertTo.Data + st.TextToRevertTo.Size, 0, static_cast<size_t>(st.TextToRevertTo.Capacity - st.TextToRevertTo.Size));
    wipe_vector(st.CallbackTextBackup);
    if (st.Stb) {
        auto& u = st.Stb->undostate;
        if (u.undo_char_point >= 0 && u.redo_char_point <= IMSTB_TEXTEDIT_UNDOCHARCOUNT && u.undo_char_point < u.redo_char_point)
            std::memset(u.undo_char + u.undo_char_point, 0, static_cast<size_t>(u.redo_char_point - u.undo_char_point));
    }
}

/// Right after ImGui::NewFrame: no copy of a masked field's text stays in ImGui's state unless that field has the
/// keyboard now and was drawn last frame. Then this frame's list starts.
/// A takeover (another field, plain or masked, now holds the state a masked field held) is seen whichever was drawn
/// first: by the field's own draw (it took the state this frame) and by the state's owner as the last frame started
/// (a field drawn above it, such as a name above a password, took it before the masked one was drawn).
inline void password_sweep() {
    if (!GImGui) return;
    ImGuiContext& g = *GImGui;
    auto& p = g_password_ids;
    ImGuiInputTextState& st = g.InputTextState;
    if ((p.owner != 0 && st.ID != p.owner) || (p.held != 0 && st.ID != p.held)) wipe_tail(st);
    p.owner = 0;
    p.held = 0;
    if (password_known(st.ID)) {
        bool drawn_last = false;
        for (int i = 0; i < p.now_count; ++i) drawn_last |= p.now[i] == st.ID;
        if (g.ActiveId != st.ID || !drawn_last) wipe_input_state(st);
    }
    ImGuiInputTextDeactivatedState& ds = g.InputTextDeactivatedState;
    if (password_known(ds.ID)) {
        wipe_vector(ds.TextA);
        ds.ID = 0;
        ds.ElapseFrame = 0;
    }
    std::memcpy(p.last, p.now, sizeof(p.now));
    p.last_count = p.now_count;
    p.now_count = 0;
    // the state a masked field still holds as this frame starts: the next sweep sees whoever takes it over in this frame
    if (password_known(st.ID)) p.held = st.ID;
}

}  // namespace kui
