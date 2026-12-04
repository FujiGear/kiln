// SPDX-License-Identifier: MIT
// kiln_imgui_hooks.h: the calls kiln_imconfig.h's IM_ASSERT, IM_ASSERT_USER_ERROR and IM_DEBUG_BREAK make, handed to the
// hooks kiln.ui installed (imgui_errors.h). Part of the kiln-imgui library (CMakeLists.txt), so whatever links Dear ImGui
// with Kiln's configuration links these too. No windows.h.
#include "kiln_imgui_hooks.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace kiln_imgui {
namespace {
std::atomic<const Hooks*> g_hooks{nullptr};
}

void set_hooks(const Hooks* hooks) { g_hooks.store(hooks, std::memory_order_release); }

void assert_failed(const char* expr, const char* file, int line) {
    const Hooks* h = g_hooks.load(std::memory_order_acquire);
    if (h && h->assert_failed) {
        h->assert_failed(expr, file, line);
        return;
    }
#ifndef NDEBUG
    // nothing installed (a host test): what assert() did
    std::fprintf(stderr, "%s:%d: IM_ASSERT(%s) failed\n", file ? file : "?", line, expr ? expr : "?");
    std::fflush(stderr);
    std::abort();
#else
    (void)expr, (void)file, (void)line;
#endif
}

void error_site(const char* file, int line) {
    const Hooks* h = g_hooks.load(std::memory_order_acquire);
    if (h && h->error_site) h->error_site(file, line);
}

void debug_break(const char* file, int line) {
    const Hooks* h = g_hooks.load(std::memory_order_acquire);
    if (h && h->debug_break) h->debug_break(file, line);
}

}  // namespace kiln_imgui
