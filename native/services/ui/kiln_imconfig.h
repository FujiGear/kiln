// SPDX-License-Identifier: MIT
// Kiln's Dear ImGui configuration (IMGUI_USER_CONFIG="kiln_imconfig.h", native/services/ui/CMakeLists.txt: every file of
// the kiln-imgui library and every file that includes imgui.h with it). The private Vulkan memory hook preflights uploads.
//
// A failed check inside ImGui never stops the game and never shows a box over it (0.2.0-dev.32.17, lane imgui-assert):
//   IM_ASSERT(expr)                    a broken rule of ImGui's own (a programming error): kiln_imgui::assert_failed with
//                                      the expression, file and line; kiln.ui logs it once and the frame goes on
//                                      (imgui_errors.h). Up to 0.2.0-dev.32.16 it was assert(), which the release build
//                                      (NDEBUG) compiled out: nothing at all.
//   IM_ASSERT_USER_ERROR(expr, msg)    a recoverable misuse (a mod's SetCursorPos with no item after it, a Begin with no
//   (and _RET, _RETV)                  End): ImGui's own macros, with the site noted first (kiln_imgui::error_site) so the
//                                      error callback kiln.ui gives ImGui (imgui_errors.h configure) knows the file and
//                                      line. ImGui::ErrorLog then logs it through that callback; its tooltip ("MESSAGE
//                                      FROM DEAR IMGUI", the box players saw up to 0.2.0-dev.32.16) shows only with the
//                                      mod authors' setting kiln.json "ui": {"imguiErrors": "show"} or "break".
//   IM_DEBUG_BREAK()                   ImGui's debug tools' "break here": kiln_imgui::debug_break, a breakpoint only with a
//                                      debugger attached.
// The hooks are kiln_imgui_hooks.h; without them (a host test) IM_ASSERT asserts as before.
#pragma once
#include "kiln_imgui_hooks.h"
#include "imgui_vulkan_memory.h"

#define IM_ASSERT(_EXPR) \
    do { \
        if (!(_EXPR)) ::kiln_imgui::assert_failed(#_EXPR, __FILE__, __LINE__); \
    } while (0)

#define IM_ASSERT_USER_ERROR(_EXPR, _MSG) \
    do { \
        if (!(_EXPR)) { \
            ::kiln_imgui::error_site(__FILE__, __LINE__); \
            if (ImGui::ErrorLog(_MSG)) { IM_ASSERT((_EXPR) && _MSG); } \
        } \
    } while (0)
#define IM_ASSERT_USER_ERROR_RET(_EXPR, _MSG) \
    do { \
        if (!(_EXPR)) { \
            ::kiln_imgui::error_site(__FILE__, __LINE__); \
            if (ImGui::ErrorLog(_MSG)) { IM_ASSERT((_EXPR) && _MSG); } \
            return; \
        } \
    } while (0)
#define IM_ASSERT_USER_ERROR_RETV(_EXPR, _RETV, _MSG) \
    do { \
        if (!(_EXPR)) { \
            ::kiln_imgui::error_site(__FILE__, __LINE__); \
            if (ImGui::ErrorLog(_MSG)) { IM_ASSERT((_EXPR) && _MSG); } \
            return _RETV; \
        } \
    } while (0)

#define IM_DEBUG_BREAK() ::kiln_imgui::debug_break(__FILE__, __LINE__)
