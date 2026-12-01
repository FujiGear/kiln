// SPDX-License-Identifier: MIT
// The real attach() and its fallback worker, cut from dinput8.cpp by test-attach-host.sh. Never loads a DLL.
#include <cstdio>
#include <cstdint>
using DWORD = unsigned long;
using HANDLE = intptr_t;
#define WINAPI
constexpr HANDLE INVALID_HANDLE_VALUE = -1;
constexpr uint32_t KILN_BOOT_LOG_UNKNOWN = ~0u, KILN_PLAY_ONCE_NONE = 0, KILN_PLAY_ONCE_VANILLA = 1;
struct KilnBootInfo { unsigned size; void* proxy_module; uint64_t addon_log_size; } g_info;
void* g_self = nullptr;
HANDLE g_log = INVALID_HANDLE_VALUE;
using Worker = DWORD (*)(void*);
Worker pending = nullptr;
bool gate = false, loader_lock = false, thread_ok = true;
unsigned chains = 0, unsafe_loads = 0, threads = 0, checks = 0, failures = 0;
void trace(const wchar_t*, ...) {}
void plog(const wchar_t*, ...) {}
bool crash_reporter() { return false; }
bool disabled() { return false; }
bool init_game_paths() { return true; }
void open_log() { g_log = 1; }
uint32_t play_once() { return KILN_PLAY_ONCE_NONE; }
uint64_t addon_log_size() { return 0; }
bool install_gate() { return gate; }
void CloseHandle(HANDLE) {}
DWORD GetLastError() { return 8; }
HANDLE CreateThread(void*, size_t, Worker worker, void*, DWORD, DWORD*) {
    ++threads;
    if (!thread_ok) return 0;
    pending = worker;
    return 2;
}
void prepare_chain(bool mods, bool profile) {
    ++chains;
    if (loader_lock || !mods || !profile) ++unsafe_loads;
}
#include "attach_host.inc"
void check(bool ok, const char* text) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", text); }
}
void reset(bool installed, bool can_thread = true) {
    gate = installed; thread_ok = can_thread;
    pending = nullptr; chains = unsafe_loads = threads = 0;
    g_log = INVALID_HANDLE_VALUE;
}
int main() {
    reset(false);
    loader_lock = true;
    attach();
    check(chains == 0 && unsafe_loads == 0, "failed entry gate never loads the chain inside DllMain");
    check(threads == 1 && pending != nullptr, "failed entry gate schedules exactly one fallback worker");
    loader_lock = false;
    if (pending) pending(nullptr);
    check(chains == 1 && unsafe_loads == 0, "fallback loads once after the loader lock is released");
    reset(true);
    loader_lock = true;
    attach();
    loader_lock = false;
    check(chains == 0 && threads == 0, "normal entry gate still leaves the build decision to the core");
    reset(false, false);
    loader_lock = true;
    attach();
    loader_lock = false;
    check(chains == 0 && unsafe_loads == 0, "worker creation failure never falls back to loading under the loader lock");
    std::printf("proxy attach: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
