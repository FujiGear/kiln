// SPDX-License-Identifier: MIT
// Exercise chat_offline.cpp's actual send wrapper without Windows or a game. The suite extracts that function into
// chat_offline_on_send.inc; only its process state, memory reader and logger are faked here.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "chat_offline.h"

namespace {
namespace chat_offline = kui::chat_offline;
chat_offline::Offline g_offline;
chat_offline::Sites g_sites;
std::atomic<uint32_t> g_taken{0}, g_refused{0};
unsigned g_warnings = 0;
bool read_byte(uintptr_t, uint8_t*) { return false; }
bool read_line(uintptr_t, std::string* out) { *out = "hello"; return true; }
const chat_offline::Hooks kHooks{&read_byte, &read_line};
void logf(int level, const char*, ...) {
    if (level == KILN_LOG_WARN) ++g_warnings;
}
#include "chat_offline_on_send.inc"
}

int main() {
    g_offline.enable(true);
    g_offline.ready(true);
    g_offline.gate(true, 0, true, 1000);
    KilnRegisters r{};
    for (size_t i = 0; i < chat_offline::kMaxQueued; ++i) on_send(r);
    constexpr unsigned refused = 12;  // overflow must remain visible after the eighth warning, too
    for (unsigned i = 0; i < refused; ++i) on_send(r);
    if (g_warnings != refused) {
        std::fprintf(stderr, "chat_offline_log_test: FAIL: %u overflow lines, only %u warnings\n", refused, g_warnings);
        return 1;
    }
    std::printf("chat_offline_log_test: all %u overflow lines logged\n", refused);
    return 0;
}
