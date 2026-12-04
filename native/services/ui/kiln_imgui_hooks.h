// SPDX-License-Identifier: MIT
// What a failed check inside Kiln's Dear ImGui calls (0.2.0-dev.32.17, lane imgui-assert). kiln_imconfig.h (Kiln's
// IMGUI_USER_CONFIG) points IM_ASSERT, IM_ASSERT_USER_ERROR and IM_DEBUG_BREAK here; imgui_hooks.cpp (part of the
// kiln-imgui library) hands each call to the hooks kiln.ui installed (imgui_errors.h install), and does the default
// below while none is installed:
//   assert_failed  a failed IM_ASSERT: nothing in a release build (NDEBUG, as assert() did), a message on stderr and
//                  abort() otherwise (a host test that installed nothing, as assert() did);
//   error_site     where the IM_ASSERT_USER_ERROR that calls ImGui::ErrorLog next is (its file and line): nothing;
//   debug_break    IM_DEBUG_BREAK (ImGui's debug tools' "break here"): nothing, never a breakpoint (one with no debugger
//                  attached ends the game).
// No windows.h, no ImGui header: imgui.h includes this through kiln_imconfig.h before anything else.
#pragma once

namespace kiln_imgui {

struct Hooks {
    void (*assert_failed)(const char* expr, const char* file, int line);
    void (*error_site)(const char* file, int line);
    void (*debug_break)(const char* file, int line);
};

// The hooks from now on (any thread; nullptr: the defaults above). `hooks` must outlive every ImGui call.
void set_hooks(const Hooks* hooks);

void assert_failed(const char* expr, const char* file, int line);
void error_site(const char* file, int line);
void debug_break(const char* file, int line);

}  // namespace kiln_imgui
